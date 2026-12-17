#!/usr/bin/env python3
"""Read and hash both internal flashes and factory/configuration regions."""

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import sys
from tempfile import mkdtemp

from common import (DEVICE_ID, DPIDR, DUMPS, PACK, PYOCD_VERSION, REGIONS,
                    capture, check_snapshot_identity, halted_pendant, local_pack)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", help="exact CMSIS-DAP serial")
    parser.add_argument("--output", type=Path, default=DUMPS, help="snapshot parent directory")
    parser.add_argument("--check-tools", action="store_true", help="offline version and pack check")
    args = parser.parse_args()
    if args.check_tools:
        print(f"pyOCD {PYOCD_VERSION}\nPack {local_pack()}")
        return 0
    if not args.probe:
        parser.error("--probe is required for a backup")

    with halted_pendant(args.probe, resume=True) as cores:
        files = capture(cores)
        check_snapshot_identity(files)
        second = capture(cores)
        for region in REGIONS:
            if files[region.name] != second[region.name]:
                raise ValueError(f"repeated read differs: {region.name}")

    now = datetime.now(timezone.utc)
    args.output.mkdir(parents=True, exist_ok=True)
    directory = Path(mkdtemp(prefix=now.strftime("%Y%m%dT%H%M%SZ-"), dir=args.output))
    for region in REGIONS:
        (directory / region.name).write_bytes(files[region.name])
    manifest = {
        "format": 1,
        "captured_at": now.isoformat(),
        "device_id": DEVICE_ID,
        "dpidr": DPIDR,
        "pyocd": PYOCD_VERSION,
        "pack": ".".join(PACK),
        "regions": [region.record(files[region.name]) for region in REGIONS],
    }
    manifest_path = directory / "manifest.json"
    pending = manifest_path.with_suffix(".pending")
    pending.write_text(json.dumps(manifest, indent=2) + "\n")
    pending.rename(manifest_path)
    print(f"Verified two reads of six regions. Snapshot: {directory}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        sys.exit(f"Backup stopped: {exc}")
