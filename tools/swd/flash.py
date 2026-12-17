#!/usr/bin/env python3
"""Plan or apply an erase-free own-key image set, NET first and then APP."""

import argparse
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import struct
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
from intelhex import IntelHex

from common import APP, NET, FLASH_REGIONS, capture, halted_pendant, load_snapshot, wait_until

NVMC = {APP: 0x50039000, NET: 0x41080000}
READY, READYNEXT, CONFIG = 0x400, 0x408, 0x504
NET_PROVISION = 0x01008580
NET_APP = 0x01008800
# Primary base -> (NVS start / primary limit, NVS end).
APP_LAYOUTS = {0x14000: (0xF7000, 0xFF000), 0x20000: (0xF8000, 0x100000)}
ERASED_WORD = b"\xff" * 4


@dataclass
class Image:
    name: str
    ap: int
    hex: IntelHex

    def bytes_at(self, start: int, end: int) -> bytes:
        return self.hex.tobinstr(start=start, end=end - 1)


def read_image(path: Path, name: str, ap: int, low: int, high: int) -> Image:
    image = Image(name, ap, IntelHex(str(path)))
    segments = image.hex.segments()
    if not segments or segments[0][0] != low or segments[-1][1] > high:
        raise ValueError(f"{name}: data must start at 0x{low:x} and fit below 0x{high:x}")
    return image


def public_key(path: Path) -> ec.EllipticCurvePublicKey:
    key = serialization.load_pem_public_key(path.read_bytes())
    if not isinstance(key, ec.EllipticCurvePublicKey) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError(f"expected an ECDSA P-256 public PEM: {path}")
    return key


def verify_signature(key, signature: bytes, payload: bytes, name: str) -> None:
    try:
        key.verify(signature, payload, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature as exc:
        raise ValueError(f"{name}: invalid ECDSA signature") from exc


def check_vectors(data: bytes, code_start: int, code_end: int, ram_base: int, ram_size: int):
    sp, pc = struct.unpack_from("<II", data)
    if not (ram_base < sp <= ram_base + ram_size and sp % 4 == 0
            and pc & 1 and code_start <= (pc & ~1) < code_end):
        raise ValueError(f"vector table at 0x{code_start:x} has invalid SP or Thumb reset PC")


def signed_payload(binary: bytes, key) -> bytes:
    magic, load, header, protected, payload, flags = struct.unpack_from("<IIHHII", binary)
    if magic != 0x96F3B83D or load or flags or header != 0x200 or payload < 8:
        raise ValueError("invalid signed MCUboot APP header")
    tlv_start = header + payload + protected
    if tlv_start + 4 > len(binary):
        raise ValueError("signed APP is truncated before the TLV area")
    if protected and struct.unpack_from("<HH", binary, header + payload) != (0x6908, protected):
        raise ValueError("invalid protected TLV area")
    kind, length = struct.unpack_from("<HH", binary, tlv_start)
    if kind != 0x6907 or length < 4 or tlv_start + length != len(binary):
        raise ValueError("expected an unpadded signed APP BIN with one regular TLV area")
    records = {}
    cursor = tlv_start + 4
    while cursor < len(binary):
        tag, size = struct.unpack_from("<HH", binary, cursor)
        cursor += 4
        if tag in records or cursor + size > len(binary):
            raise ValueError("invalid or duplicate APP TLV")
        records[tag] = binary[cursor:cursor + size]
        cursor += size
    der = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    if records.get(1) != sha256(der).digest() or records.get(0x10) != sha256(binary[:tlv_start]).digest():
        raise ValueError("APP TLV key or image hash mismatch")
    if 0x22 not in records:
        raise ValueError("missing APP ECDSA signature TLV")
    verify_signature(key, records[0x22], binary[:tlv_start], "signed APP")
    return binary[:tlv_start]


def check_app(loader: Image, app: Image, binary: bytes, key) -> None:
    slot = app.hex.minaddr()
    end = app.hex.maxaddr() + 1
    if app.hex.segments() != [(slot, end)]:
        raise ValueError("signed APP HEX must contain one contiguous image")
    payload = signed_payload(app.bytes_at(slot, end), key)
    if payload != signed_payload(binary, key):
        raise ValueError("signed APP HEX and BIN carry different payloads")
    der = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    if der not in loader.bytes_at(0, loader.hex.maxaddr() + 1):
        raise ValueError("MCUboot image does not embed the expected APP public key")
    check_vectors(loader.bytes_at(0, 8), 0, loader.hex.maxaddr() + 1, 0x20000000, 0x80000)
    image_size, = struct.unpack_from("<I", payload, 12)
    check_vectors(payload[0x200:0x208], slot + 0x200, slot + 0x200 + image_size,
                  0x20000000, 0x80000)


def check_net(boot: Image, radio: Image, unsigned: Image, key) -> None:
    payload_end = unsigned.hex.maxaddr() + 1
    payload = unsigned.bytes_at(NET_APP, payload_end)
    raw_key = key.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)[1:]
    if radio.bytes_at(NET_APP, payload_end) != payload:
        raise ValueError("signed HCI HEX differs from the unsigned HCI build inside the payload")
    # NCS validation_data.py appends magic[3], address, SHA-256, X||Y and r||s.
    metadata_address = (payload_end + 3) & ~3
    if radio.hex.maxaddr() + 1 != metadata_address + 176:
        raise ValueError("expected NCS P-256 HCI validation record immediately after payload")
    metadata = radio.bytes_at(metadata_address, metadata_address + 176)
    magic0, magic1, _, entry = struct.unpack_from("<4I", metadata)
    if (magic0, magic1, entry) != (0x281EE6DE, 0x86518483, NET_APP):
        raise ValueError("HCI validation record differs from the NCS v3.4.0 format or address")
    digest = sha256(payload).digest()
    if metadata[16:48] != digest or metadata[48:112] != raw_key:
        raise ValueError("HCI validation hash or public key mismatch")
    r = int.from_bytes(metadata[112:144], "big")
    signature_s = int.from_bytes(metadata[144:176], "big")
    verify_signature(key, encode_dss_signature(r, signature_s), digest, radio.name)
    provision = boot.bytes_at(NET_PROVISION, NET_APP)
    if sha256(raw_key).digest()[:16] not in provision:
        raise ValueError("B0N provisioning does not contain the expected NET key hash")
    check_vectors(boot.bytes_at(0x01000000, 0x01000008), 0x01000000, NET_PROVISION,
                  0x21000000, 0x10000)
    check_vectors(payload, NET_APP, payload_end, 0x21000000, 0x10000)


def image_set(build: Path, app_key_path: Path, net_key_path: Path) -> list[Image]:
    app_key = public_key(app_key_path)
    net_key = public_key(net_key_path)
    if app_key.public_numbers() == net_key.public_numbers():
        raise ValueError("APP and NET must use separate owner keys")
    boot = read_image(build / "b0n_provision_merged.hex", "B0N + provision", NET, 0x01000000, NET_APP)
    radio = read_image(build / "signed_by_b0_hci_ipc.hex", "signed HCI", NET, NET_APP, 0x01040000)
    unsigned = read_image(build / "hci_ipc/zephyr/zephyr.hex", "unsigned HCI", NET, NET_APP, 0x01040000)
    app_dir = build / "usb_firmware/zephyr"
    app = Image("signed APP", APP, IntelHex(str(app_dir / "zephyr.signed.hex")))
    slot = app.hex.minaddr()
    if slot not in APP_LAYOUTS or app.hex.maxaddr() >= APP_LAYOUTS[slot][0]:
        raise ValueError("signed APP is out of bounds for the known stock-offset and RePendant layouts")
    loader = read_image(build / "mcuboot/zephyr/zephyr.hex", "MCUboot", APP, 0, slot)
    check_net(boot, radio, unsigned, net_key)
    check_app(loader, app, (app_dir / "zephyr.signed.bin").read_bytes(), app_key)
    return [boot, radio, loader, app]


def build_plan(images: list[Image], snapshot: dict[str, bytes]):
    expected = snapshot.copy()
    flash = {ap: bytearray(snapshot[region.name]) for ap, region in FLASH_REGIONS.items()}
    plan = []
    nvs_start, nvs_end = APP_LAYOUTS[images[-1].hex.minaddr()]
    if flash[APP][nvs_start:nvs_end] != b"\xff" * (nvs_end - nvs_start):
        raise ValueError("reserved APP NVS is populated in this snapshot")
    for image in images:
        base = FLASH_REGIONS[image.ap].address
        bank = flash[image.ap]
        offsets = set()
        for start, end in image.hex.segments():
            offsets.update(range((start - base) & ~3, end - base, 4))
        for start, end in image.hex.segments():
            bank[start - base:end - base] = image.bytes_at(start, end)
        words = []
        before = snapshot[FLASH_REGIONS[image.ap].name]
        for offset in sorted(offsets):
            old = before[offset:offset + 4]
            new = bank[offset:offset + 4]
            if old == new:
                continue
            if old != ERASED_WORD:
                raise ValueError(f"{image.name}: 0x{base + offset:08x} is populated. "
                                 "Erase-free programming stops before any write.")
            words.append((base + offset, int.from_bytes(new, "little")))
        plan.append((image, words))
    for ap, region in FLASH_REGIONS.items():
        expected[region.name] = bytes(flash[ap])
    return plan, expected


def expect_match(actual: dict[str, bytes], expected: dict[str, bytes]) -> None:
    for name, data in expected.items():
        if actual[name] != data:
            raise ValueError(f"live readback differs: {name}")


def program_words(core, ap: int, words: list[tuple[int, int]]) -> None:
    if not words:
        return
    nvmc = NVMC[ap]
    if core.read32(nvmc + CONFIG) & 7:
        raise ValueError(f"AP{ap} NVMC is not in read-only mode")
    try:
        core.write32(nvmc + CONFIG, 1)
        if core.read32(nvmc + CONFIG) & 7 != 1:
            raise IOError(f"AP{ap} NVMC did not enter word programming mode")
        for address, word in words:
            wait_until(lambda: core.read32(nvmc + READYNEXT) & 1,
                       f"AP{ap} NVMC stalled at 0x{address:08x}")
            core.write32(address, word)
        wait_until(lambda: core.read32(nvmc + READY) & 1, f"AP{ap} NVMC did not finish")
    finally:
        # Never enter an erase mode or retry a word whose write status is uncertain.
        try:
            wait_until(lambda: core.read32(nvmc + READY) & 1, f"AP{ap} NVMC remains busy")
        finally:
            core.write32(nvmc + CONFIG, 0)
        if core.read32(nvmc + CONFIG) & 7:
            raise IOError(f"AP{ap} NVMC did not return to read-only mode")
    for address, word in words:
        if core.read32(address) != word:
            raise IOError(f"AP{ap} readback mismatch at 0x{address:08x}")


def apply_plan(probe: str, snapshot: dict[str, bytes], plan, expected: dict[str, bytes]) -> None:
    from pyocd.core.target import Target

    with halted_pendant(probe, resume=False) as cores:
        expect_match(capture(cores), snapshot)
        for ap, address in NVMC.items():
            core = cores[ap]
            if core.read32(address + CONFIG) & 7 or not core.read32(address + READY) & 1:
                raise IOError(f"AP{ap} NVMC is not idle in read-only mode")
        app_regions = {address // 0x4000 for image, words in plan
                       if image.ap == APP for address, _ in words}
        for region in sorted(app_regions):
            if not cores[APP].read32(0x50003600 + 4 * region) & 2:
                raise IOError(f"APP SPU blocks writes to flash region {region}")
        for image, words in plan:
            if any(core.get_state() != Target.State.HALTED for core in cores.values()):
                raise IOError("both cores must stay halted between stages")
            program_words(cores[image.ap], image.ap, words)
            print(f"Verified {image.name}: {len(words)} words")
        expect_match(capture(cores), expected)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", type=Path, help="verified preimage for the erase-free plan")
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--app-pubkey", required=True, type=Path)
    parser.add_argument("--net-pubkey", required=True, type=Path)
    parser.add_argument("--probe", help="exact CMSIS-DAP serial for --apply")
    parser.add_argument("--apply", action="store_true", help="write after offline and live checks")
    args = parser.parse_args()
    if args.apply and (not args.probe or not args.snapshot):
        parser.error("--apply requires --probe and --snapshot")
    images = image_set(args.build, args.app_pubkey, args.net_pubkey)
    if not args.snapshot:
        print(f"Verified four image domains. APP slot 0x{images[-1].hex.minaddr():x}. No probe opened.")
        return 0
    snapshot = load_snapshot(args.snapshot)
    plan, expected = build_plan(images, snapshot)
    for image, words in plan:
        print(f"AP{image.ap} {image.name}: {len(words)} eligible words")
    if args.apply and any(words for _, words in plan):
        apply_plan(args.probe, snapshot, plan, expected)
        print("Matched both full flashes and both UICR/FICR readbacks. Cores left halted.")
    else:
        print("Offline validation complete. No probe opened.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        sys.exit(f"Flash stopped: {exc}")
