#!/usr/bin/env python3
"""Verify a saved snapshot and optionally compare it with a second snapshot."""

import argparse
from hashlib import sha256
from pathlib import Path
import sys

from common import REGIONS, load_snapshot


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshot", type=Path)
    parser.add_argument("--against", type=Path, help="second snapshot to compare")
    args = parser.parse_args()
    files = load_snapshot(args.snapshot)
    other = load_snapshot(args.against) if args.against else None
    differences = []
    for region in REGIONS:
        name = region.name
        print(f"{sha256(files[name]).hexdigest()}  {name}")
        if other is not None and files[name] != other[name]:
            differences.append(name)
    if differences:
        raise ValueError("snapshots differ in " + ", ".join(differences))
    print("Matched both snapshots" if other is not None else "Verified snapshot manifest")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        sys.exit(f"Verification failed: {exc}")
