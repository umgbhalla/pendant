"""Shared bank map, snapshot format and pyOCD attach for the desk pendant."""

from contextlib import contextmanager
from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from time import monotonic, sleep

DUMPS = Path(__file__).resolve().parents[2] / "dumps" / "swd"
DEVICE_ID = "CEEC651DF709FDA6"
DPIDR = 0x6BA02477
PYOCD_VERSION = "0.47.0"
PACK = ("NordicSemiconductor", "nRF_DeviceFamilyPack", "8.44.1")
TARGET = "nrf5340_xxaa"
APP, NET = 0, 1


@dataclass(frozen=True)
class Region:
    name: str
    ap: int
    address: int
    size: int

    def record(self, data: bytes) -> dict:
        return {
            "name": self.name,
            "ap": self.ap,
            "address": self.address,
            "size": self.size,
            "sha256": sha256(data).hexdigest(),
        }


REGIONS = (
    Region("app-flash.bin", APP, 0x00000000, 0x100000),
    Region("net-flash.bin", NET, 0x01000000, 0x40000),
    Region("app-uicr.bin", APP, 0x00FF8000, 0x1000),
    Region("net-uicr.bin", NET, 0x01FF8000, 0x1000),
    Region("app-ficr.bin", APP, 0x00FF0000, 0x1000),
    Region("net-ficr.bin", NET, 0x01FF0000, 0x1000),
)
FLASH_REGIONS = {region.ap: region for region in REGIONS[:2]}


def device_id(ficr: bytes) -> str:
    low, high = struct.unpack_from("<II", ficr, 0x204)
    return f"{high:08X}{low:08X}"


def check_snapshot_identity(files: dict[str, bytes]) -> None:
    if device_id(files["app-ficr.bin"]) != DEVICE_ID:
        raise ValueError(f"APP FICR does not identify pendant {DEVICE_ID}")
    app_uicr = files["app-uicr.bin"]
    if any(struct.unpack_from("<I", app_uicr, offset)[0] != 0x50FA50FA
           for offset in (0, 0x1C)):
        raise ValueError("APP UICR debug tokens differ from the saved open configuration")


def load_snapshot(directory: Path) -> dict[str, bytes]:
    manifest = json.loads((directory / "manifest.json").read_text())
    if (manifest.get("format") != 1 or manifest.get("device_id") != DEVICE_ID
            or manifest.get("dpidr") != DPIDR):
        raise ValueError("unsupported snapshot format or device identity")
    records = manifest.get("regions")
    if not isinstance(records, list) or len(records) != len(REGIONS):
        raise ValueError("snapshot must contain all six regions")
    files = {}
    for region, record in zip(REGIONS, records):
        data = (directory / region.name).read_bytes()
        if len(data) != region.size or record != region.record(data):
            raise ValueError(f"size, address or SHA-256 mismatch: {region.name}")
        files[region.name] = data
    check_snapshot_identity(files)
    return files


def local_pack() -> Path:
    import pyocd
    from cmsis_pack_manager import Cache, CmsisPackRef

    if pyocd.__version__ != PYOCD_VERSION:
        raise ValueError(f"expected pyOCD {PYOCD_VERSION}, found {pyocd.__version__}")
    path = Path(Cache(True, True).data_path) / CmsisPackRef(*PACK).get_pack_name()
    if not path.is_file():
        raise FileNotFoundError(f"install {'.'.join(PACK)} with pyocd pack install {TARGET}")
    return path


def read_region(cores, region: Region) -> bytes:
    core = cores[region.ap]
    data = bytearray()
    for offset in range(0, region.size, 0x4000):
        length = min(0x4000, region.size - offset)
        block = core.read_memory_block8(region.address + offset, length)
        if len(block) != length:
            raise IOError(f"short read of {region.name} at +0x{offset:x}")
        data.extend(block)
    return bytes(data)


def capture(cores) -> dict[str, bytes]:
    return {region.name: read_region(cores, region) for region in REGIONS}


def wait_until(predicate, description: str, timeout: float = 2.0) -> None:
    deadline = monotonic() + timeout
    while not predicate():
        if monotonic() >= deadline:
            raise TimeoutError(description)
        sleep(0.001)


class RawMemoryOnly:
    def will_init_target(self, target, init_sequence) -> None:
        init_sequence.remove_task("unlock_device")
        init_sequence.remove_task("create_flash")


@contextmanager
def halted_pendant(probe_id: str, *, resume: bool):
    """Attach without reset or pack debug sequences, then halt both AHB cores."""
    from pyocd.core.helpers import ConnectHelper
    from pyocd.core.session import Session
    from pyocd.core.target import Target
    from pyocd.probe.cmsis_dap_probe import CMSISDAPProbe

    pack = local_pack()
    probes = ConnectHelper.get_all_connected_probes(blocking=False, unique_id=probe_id)
    matches = [probe for probe in probes
               if probe.unique_id == probe_id and isinstance(probe, CMSISDAPProbe)]
    if len(matches) != 1:
        raise ValueError("expected one CMSIS-DAP probe with that exact serial")

    with TemporaryDirectory(prefix="pendant-pyocd-") as project:
        with Session(
            matches[0], project_dir=project, no_config=True, pack=str(pack),
            target_override=TARGET, frequency=125000, dap_protocol="swd",
            auto_open=False, connect_mode="attach", auto_unlock=False, resume_on_disconnect=False,
            **{"pack.debug_sequences.enable": False, "cache.enable_memory": False},
        ) as session:
            session.delegate = RawMemoryOnly()
            session.open()
            target = session.target
            if target.dp.dpidr.idr != DPIDR:
                raise ValueError(f"unexpected SW-DP ID 0x{target.dp.dpidr.idr:08x}")
            cores = {core.ap.address.nominal_address: core for core in target.cores.values()}
            if set(cores) != {APP, NET}:
                raise ValueError("both APP AP0 and NET AP1 must be accessible")
            low = cores[APP].read32(0x00FF0204)
            high = cores[APP].read32(0x00FF0208)
            if f"{high:08X}{low:08X}" != DEVICE_ID:
                raise ValueError("APP FICR identifies a different device")
            if (cores[APP].read32(0x00FF8000), cores[APP].read32(0x00FF801C)) != (
                0x50FA50FA, 0x50FA50FA
            ):
                raise ValueError("APP UICR debug tokens are not open")

            running = []
            try:
                for ap in (APP, NET):
                    core = cores[ap]
                    state = core.get_state()
                    if state in (Target.State.RUNNING, Target.State.SLEEPING):
                        running.append(core)
                    elif state != Target.State.HALTED:
                        raise ValueError(f"AP{ap} is in state {state.name}")
                    core.halt()
                    wait_until(lambda: core.get_state() == Target.State.HALTED,
                               f"AP{ap} failed to halt")
                yield cores
            finally:
                if resume:
                    for core in reversed(running):
                        core.resume()
