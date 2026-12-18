#!/usr/bin/env python3
"""Owner-gated single-block NAND scratch runner (requires private block backup).

This tool never performs erase/program by itself. It first validates that the
target block has a complete, double-read-consistent private backup manifest
from `nand_read_backup.py --block <block> --cs <cs>` (all 64 pages, matching
CS/block, clean/config=0x10, CRC/sha256/file contents). Without `--execute` it
only prints the exact confirmation token and planned shell command.

With `--execute --token CONFIRM-ERASE-CS<cs>-BLOCK<block>`, it sends the
compile-time-gated `nandscratch run <token>` command to a firmware build that
has `PENDANT_NAND_SCRATCH_CS`/`PENDANT_NAND_SCRATCH_BLOCK` enabled, then parses
the structured result and requires erase verify, program/readback match, final
erase verify and cleanup success.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
from pendant_shell import PendantShell  # noqa: E402

RAW_BYTES = 4352
PAGES_PER_BLOCK = 64


def kv(line: str) -> dict[str, str]:
    return dict(re.findall(r"([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)", line))


def validate_manifest(path: pathlib.Path, cs: int, block: int) -> list[dict]:
    if not path.is_file():
        raise SystemExit(f"missing private backup manifest: {path}")
    try:
        manifest = json.loads(path.read_text())
    except Exception as exc:
        raise SystemExit(f"cannot parse manifest {path}: {exc}") from exc
    if manifest.get("block") != block:
        raise SystemExit(
            f"manifest block={manifest.get('block')!r} does not match requested block={block}; "
            "create with nand_read_backup.py --block <N> --cs <CS>"
        )
    pages = manifest.get("pages")
    if not isinstance(pages, list):
        raise SystemExit("manifest has no pages list")
    expected_rows = set(range(block * PAGES_PER_BLOCK,
                               (block + 1) * PAGES_PER_BLOCK))
    seen_rows: dict[int, dict] = {}
    for rec in pages:
        if rec.get("cs") != cs:
            raise SystemExit(f"manifest CS mismatch: {rec.get('cs')} != {cs}")
        row = rec.get("row")
        if row not in expected_rows:
            raise SystemExit(f"manifest row outside target block: {row}")
        if row in seen_rows:
            raise SystemExit(f"duplicate manifest row: {row}")
        if rec.get("bytes") != RAW_BYTES:
            raise SystemExit(f"row {row}: unexpected byte count {rec.get('bytes')}")
        if rec.get("twice_match") is not True:
            raise SystemExit(f"row {row}: backup was not twice-read verified")
        if rec.get("config") != "0x10" or rec.get("clean") != "1":
            raise SystemExit(
                f"row {row}: unexpected config/clean {rec.get('config')}/{rec.get('clean')}"
            )
        if rec.get("host_crc32") != rec.get("device_crc32"):
            raise SystemExit(f"row {row}: host/device CRC mismatch in manifest")
        raw_path = pathlib.Path(rec.get("path", ""))
        if not raw_path.is_absolute():
            raw_path = (path.parent / raw_path)
        if not raw_path.is_file():
            # Fall back to the standard filename next to the manifest.
            alt = path.parent / f"cs{cs}-row{row:06d}.raw"
            if alt.is_file():
                raw_path = alt
            else:
                raise SystemExit(f"row {row}: missing raw backup file {raw_path}")
        data = raw_path.read_bytes()
        if len(data) != RAW_BYTES:
            raise SystemExit(f"row {row}: raw file size {len(data)} != {RAW_BYTES}")
        sha = hashlib.sha256(data).hexdigest()
        if sha != rec.get("sha256"):
            raise SystemExit(f"row {row}: sha256 mismatch for {raw_path}")
        seen_rows[row] = rec
    missing = expected_rows - set(seen_rows)
    if missing:
        raise SystemExit(
            f"manifest missing {len(missing)} of {PAGES_PER_BLOCK} target block pages "
            f"(first missing row {min(missing)})"
        )
    return [seen_rows[r] for r in sorted(seen_rows)]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cs", type=int, required=True, choices=[1, 3])
    ap.add_argument("--block", type=int, required=True)
    ap.add_argument("--manifest", type=pathlib.Path, required=True,
                    help="manifest.json from nand_read_backup.py --block")
    ap.add_argument("--port", default=None)
    ap.add_argument("--execute", action="store_true",
                    help="actually send nandscratch run to the device")
    ap.add_argument("--token", default=None,
                    help="exact CONFIRM-ERASE-CS<cs>-BLOCK<block> token (required with --execute)")
    ap.add_argument("--log", type=pathlib.Path, default=None)
    args = ap.parse_args()
    if not 0 <= args.block < 2048:
        ap.error("block must be 0..2047")
    pages = validate_manifest(args.manifest, args.cs, args.block)
    token = f"CONFIRM-ERASE-CS{args.cs}-BLOCK{args.block}"
    all_ff = sum(1 for r in pages if r.get("all_ff") is True)
    print(
        f"BACKUP_OK cs={args.cs} block={args.block} rows={len(pages)} "
        f"all_ff_rows={all_ff} manifest={args.manifest}",
        flush=True,
    )
    if not args.execute:
        print(f"DRY_RUN token={token} command=nandscratch run {token}", flush=True)
        return 0
    if args.token != token:
        raise SystemExit("--execute requires exact --token matching target CS/block")
    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            ap.error("no /dev/cu.usbmodem* port found")
        port = ports[0]
    with PendantShell(port) as sh:
        out = sh.cmd(f"nandscratch run {token}", wait=180)
    if args.log is not None:
        args.log.parent.mkdir(parents=True, exist_ok=True)
        args.log.write_text(out)
    lines = [ln.strip() for ln in out.splitlines() if ln.strip()]
    for ln in lines:
        print(ln, flush=True)
    done = next((ln for ln in reversed(lines)
                 if ln.startswith("NANDSCRATCH_DONE ")), None)
    if done is None:
        raise SystemExit("missing NANDSCRATCH_DONE line")
    d = kv(done)
    required = {
        "overall_rc": "0", "initialized": "1", "erase_verified": "1",
        "program_rc": "0", "readback_rc": "0", "readback_matched": "64",
        "final_verified": "1", "cleanup_ok": "1", "aux_high": "1",
        "cs_high": "1", "bus_released": "1", "feature_writes": "0",
        "token_ok": "1", "one_shot": "1",
    }
    bad = {k: (d.get(k), v) for k, v in required.items() if d.get(k) != v}
    if bad:
        raise SystemExit(f"NANDSCRATCH_DONE verification failed: {bad}")
    print("NAND_SCRATCH_OK", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
