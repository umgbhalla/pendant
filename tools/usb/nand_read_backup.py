#!/usr/bin/env python3
"""Read-only raw NAND page backup + verifier for clean moment firmware.

Pulls `nandread <cs> <row> dump` raw pages (4352 B = 4096 main + 256 spare)
over USB shell, reads each page twice to verify consistency, validates device
CRC32 and chunk layout, and writes private dumps under dumps/nand-readonly/
(gitignored). No erase/program/feature writes are issued by this tool.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import re
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
from pendant_shell import PendantShell  # noqa: E402

RAW_BYTES = 4352
BEGIN_RE = re.compile(r"^NANDREAD_BEGIN\s+(.*)$")
CHUNK_RE = re.compile(r"^NANDREAD_CHUNK\s+(\d+)\s+(\d+)\s+(\d+)\s+([0-9a-fA-F]+)$")
DONE_RE = re.compile(r"^NANDREAD_DONE\s+(.*)$")


def kv(line: str) -> dict[str, str]:
    return dict(re.findall(r"([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)", line))


def zlib_crc32(data: bytes) -> int:
    import zlib
    return zlib.crc32(data) & 0xFFFFFFFF


def read_page(sh: PendantShell, cs: int, row: int) -> dict:
    text = sh.cmd(f"nandread {cs} {row} dump", wait=30)
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    begin = None
    done = None
    buf = bytearray(RAW_BYTES)
    seen = bytearray(RAW_BYTES)
    for ln in lines:
        m = BEGIN_RE.match(ln)
        if m:
            begin = kv(m.group(1))
            continue
        m = CHUNK_RE.match(ln)
        if m:
            c, r, off, hexstr = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)
            if c != cs or r != row:
                raise ValueError(f"chunk cs/row mismatch: {c}/{r}")
            data = bytes.fromhex(hexstr)
            if off + len(data) > RAW_BYTES or len(data) != 32:
                raise ValueError(f"bad chunk offset/len at {off}: {len(data)}")
            buf[off:off + len(data)] = data
            seen[off:off + len(data)] = b"\x01" * len(data)
            continue
        m = DONE_RE.match(ln)
        if m:
            done = kv(m.group(1))
    if begin is None:
        raise ValueError(f"no NANDREAD_BEGIN in output ({len(lines)} lines): {text[:200]!r}")
    if begin.get("rc") != "0":
        raise ValueError(f"device read failed rc={begin.get('rc')} cs={cs} row={row}")
    if done is None or sum(seen) != RAW_BYTES:
        raise ValueError(f"incomplete dump seen={sum(seen)}/{RAW_BYTES} cs={cs} row={row}")
    data = bytes(buf)
    crc = zlib_crc32(data)
    if crc != int(begin["crc"], 16) or done.get("crc") != begin["crc"]:
        raise ValueError(f"CRC mismatch host={crc:08x} device={begin['crc']} cs={cs} row={row}")
    return {
        "data": data, "begin": begin, "done": done, "crc": crc,
        "sha256": hashlib.sha256(data).hexdigest(),
        "status": begin.get("status"), "ecc": begin.get("ecc"),
        "config": begin.get("config"), "clean": begin.get("clean"),
        "all_ff": data == b"\xff" * RAW_BYTES,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("--cs", nargs="+", type=int, default=[1, 3])
    ap.add_argument("--pages", default="0,63,64,65536,131071",
                    help="comma-separated rows 0..131071 (default selected sample pages)")
    ap.add_argument("--block", type=int, default=None,
                    help="back up all 64 pages of one block (rows block*64..+63); overrides --pages")
    ap.add_argument("--out-dir", type=pathlib.Path,
                    default=ROOT / "dumps/nand-readonly")
    ap.add_argument("--once", action="store_true", help="single read instead of twice-consistency")
    args = ap.parse_args()
    if args.block is not None:
        if not 0 <= args.block < 2048:
            ap.error(f"block out of range 0..2047: {args.block}")
        rows = [args.block * 64 + i for i in range(64)]
    else:
        rows = [int(x, 0) for x in args.pages.split(",") if x.strip()]
    for r in rows:
        if not 0 <= r <= 131071:
            ap.error(f"row out of range: {r}")
    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            ap.error("no /dev/cu.usbmodem* port found")
        port = ports[0]
    args.out_dir.mkdir(parents=True, exist_ok=True)
    manifest = {"port": port, "generated": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                "block": args.block, "pages": []}
    with PendantShell(port) as sh:
        for cs in args.cs:
            for row in rows:
                first = read_page(sh, cs, row)
                second = None if args.once else read_page(sh, cs, row)
                if second is not None and (second["data"] != first["data"] or
                                           second["sha256"] != first["sha256"]):
                    raise SystemExit(f"inconsistent read cs={cs} row={row}: "
                                     f"{first['sha256']} vs {second['sha256']}")
                path = args.out_dir / f"cs{cs}-row{row:06d}.raw"
                path.write_bytes(first["data"])
                pin = {0: 13, 1: 15, 2: 11, 3: 12}[cs]
                rec = {
                    "cs": cs, "pin": f"P1.{pin}",
                    "row": row, "bytes": RAW_BYTES,
                    "status": first["status"], "ecc": first["ecc"],
                    "config": first["config"], "device_crc32": first["crc"],
                    "host_crc32": first["crc"],
                    "sha256": first["sha256"], "all_ff": first["all_ff"],
                    "twice_match": True if second is not None else None,
                    "clean": first["clean"], "path": str(path),
                }
                manifest["pages"].append(rec)
                print(f"NAND_BACKUP cs={cs} row={row} bytes={RAW_BYTES} "
                      f"status={first['status']} ecc={first['ecc']} "
                      f"config={first['config']} crc={first['crc']:08x} "
                      f"sha256={first['sha256'][:16]}... all_ff={int(first['all_ff'])} "
                      f"twice_match={int(second is not None)} clean={first['clean']}",
                      flush=True)
    (args.out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True))
    print(f"NAND_BACKUP_OK pages={len(manifest['pages'])} dir={args.out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
