#!/usr/bin/env python3
"""dump_flash.py: probe-free, READ-ONLY flash backup of the Limitless Pendant over the USB shell.

Uses only 'devmem <addr>' word reads (32-bit). Never writes. Resumable: each 4 KiB
chunk is stored under dumps/flash/chunks/<region>/ once fully read; rerun to continue.

Why word reads: 'devmem dump' works exactly once per boot on stock 1.1.5 (getopt
optind is never reset), so it can't be relied on. Measured: ~59 words/s (~236 B/s)
pipelined 8 deep; 1 MiB of app flash takes about 75 min.

Regions (app-core address map, nRF5340):
  app   0x00000000-0x00100000  internal flash: MCUboot 0x0, app slot 0x14000, ...
  ficr  0x00FF0000-0x00FF1000  factory info (device id, trim)
  uicr  0x00FF8000-0x00FF9000  user config (APPROTECT etc.)
  net   0x01000000-0x01040000  NET-CORE flash: NOT mapped in the app core. A read
                               bus-faults and reboots the unit, so it is refused
                               unless --unsafe-net-fault is given (do not).

Usage:
  dump_flash.py                    # ficr, uicr, app (default order)
  dump_flash.py --regions uicr     # just one region
  dump_flash.py --verify 64        # re-read 64 random words from finished dumps and compare
"""
from __future__ import annotations
import argparse
import hashlib
import json
import os
import random
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pendant_shell import DEFAULT_PORT, PendantShell  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'dumps' / 'flash'
CHUNK = 0x1000
REGIONS = {
    'ficr': (0x00FF0000, 0x00FF1000),
    'uicr': (0x00FF8000, 0x00FF9000),
    'app': (0x00000000, 0x00100000),
    'net': (0x01000000, 0x01040000),
}


def chunk_path(region: str, addr: int) -> Path:
    return OUT / 'chunks' / region / ('%08x.bin' % addr)


def dump_region(sh: PendantShell, region: str) -> Path:
    start, end = REGIONS[region]
    total = (end - start) // CHUNK
    done_before = sum(chunk_path(region, a).exists() for a in range(start, end, CHUNK))
    t0 = time.time()
    fresh = 0
    for addr in range(start, end, CHUNK):
        p = chunk_path(region, addr)
        if p.exists() and p.stat().st_size == CHUNK:
            continue
        data = sh.read_block(addr, CHUNK)
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = p.with_suffix('.tmp')
        tmp.write_bytes(data)
        os.replace(tmp, p)
        fresh += 1
        done = done_before + fresh
        rate = fresh * CHUNK / (time.time() - t0)
        eta = (total - done) * CHUNK / rate if rate else 0
        print('[%s] 0x%08x  %d/%d chunks  %.0f B/s  eta %dm%02ds' % (
            region, addr, done, total, rate, eta // 60, eta % 60), flush=True)
    img = OUT / ('%s_%08x-%08x.bin' % (region, start, end))
    with open(img, 'wb') as f:
        for addr in range(start, end, CHUNK):
            f.write(chunk_path(region, addr).read_bytes())
    return img


def write_manifest(sh: PendantShell | None):
    entries = {}
    for img in sorted(OUT.glob('*_????????-????????.bin')):
        b = img.read_bytes()
        region, rng = img.stem.split('_', 1)
        entries[img.name] = {
            'region': region, 'range': rng, 'bytes': len(b),
            'sha256': hashlib.sha256(b).hexdigest(),
            'nonzero_bytes': len(b) - b.count(0), 'non_ff_bytes': len(b) - b.count(0xFF),
        }
    meta = {'created_utc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), 'method': 'shell devmem 32-bit word reads (read-only)', 'images': entries}
    if sh:
        meta['fw'] = sh.cmd('dev ver').strip()
    app = OUT / 'app_00000000-00100000.bin'
    if app.exists():
        b = app.read_bytes()
        meta['checks'] = {
            'app_magic_0x14000': '0x%08x' % int.from_bytes(b[0x14000:0x14004], 'little'),
            'app_magic_ok': b[0x14000:0x14004] == bytes.fromhex('3db8f396'),
            'mcuboot_initial_sp': '0x%08x' % int.from_bytes(b[0:4], 'little'),
            'app_vtor_0x14200_sp': '0x%08x' % int.from_bytes(b[0x14200:0x14204], 'little'),
            'app_reset_vector': '0x%08x' % int.from_bytes(b[0x14204:0x14208], 'little'),
        }
    (OUT / 'manifest.json').write_text(json.dumps(meta, indent=2) + '\n')
    (OUT / 'SHA256SUMS').write_text(''.join('%s  %s\n' % (v['sha256'], k) for k, v in entries.items()))
    return meta


def verify(sh: PendantShell, n: int):
    bad = 0
    for img in sorted(OUT.glob('*_????????-????????.bin')):
        region, rng = img.stem.split('_', 1)
        start = int(rng.split('-')[0], 16)
        b = img.read_bytes()
        offs = random.sample(range(0, len(b), 4), min(n, len(b) // 4))
        got = sh.read_words([start + o for o in offs])
        for o in offs:
            exp = int.from_bytes(b[o:o + 4], 'little')
            if got.get(start + o) != exp:
                bad += 1
                print('MISMATCH %s 0x%08x file=0x%08x dev=%s' % (region, start + o, exp, got.get(start + o)))
        print('verify %s: %d words sampled' % (img.name, len(offs)))
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default=DEFAULT_PORT)
    ap.add_argument('--regions', default='ficr,uicr,app')
    ap.add_argument('--verify', type=int, metavar='N', help='re-read N random words per finished image')
    ap.add_argument('--unsafe-net-fault', action='store_true', help=argparse.SUPPRESS)
    a = ap.parse_args()
    regions = [r.strip() for r in a.regions.split(',') if r.strip()]
    for r in regions:
        if r not in REGIONS:
            ap.error('unknown region %s' % r)
    if 'net' in regions and not a.unsafe_net_fault:
        ap.error('net-core flash is not mapped in the app core: reading 0x01000000 bus-faults and '
                 'reboots the pendant. Refusing. (Net image comes from mcumgr/axAilotl dumps instead.)')
    OUT.mkdir(parents=True, exist_ok=True)
    with PendantShell(a.port) as sh:
        if a.verify:
            sys.exit(1 if verify(sh, a.verify) else 0)
        for r in regions:
            print('dumped', dump_region(sh, r), flush=True)
        meta = write_manifest(sh)
    print(json.dumps(meta, indent=2))


if __name__ == '__main__':
    main()
