#!/usr/bin/env python3
"""loader.py: RAM payload loader for stock fw 1.1.5 over the USB shell. SCAFFOLD.

Default is --plan (prints every shell line it would send; touches nothing).
Anything that writes requires --execute AND --i-mean-it. Writes are allowlisted to
the payload window 0x20068000-0x2006A000 plus VTOR/MPU-RBAR/NVIC ISER1/ICER1/STIR and
(optionally) the getopt state words. NVMC/UICR/flash/NAND are refused outright.

Steps (docs/payload-loader-plan.md):
  rearm-dump   write getopt_state.optind=1 (+place=EMSG) so 'devmem dump' works again (fast verify)
  load         bulk-write bytes with 'devmem load -e <addr>' + hex stream + Ctrl-X Ctrl-Q, then verify
  spawn        load payload + k_work + name + zeroed thread/stack, XN off, RAM VTOR, pend IRQ32,
               restore VTOR/ICER, then poll STATUS/HEARTBEAT and 'kernel threads' for "ours"
"""
from __future__ import annotations
import argparse
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE))
import fw115_symbols as S  # noqa: E402

WIN_LO, WIN_HI = 0x20068000, 0x2006A000
VTOR, RBAR, RNR = 0xE000ED08, 0xE000ED9C, 0xE000ED98
ISER1, ICER1, STIR = 0xE000E104, 0xE000E184, 0xE000EF00
IRQ = 32
T, CODE, WORK, HEARTBEAT, STATUS, NAME, THREAD, STACK = (
    0x20068000, 0x20068200, 0x20068400, 0x20068410, 0x20068414, 0x20068420, 0x20068800, 0x20069000)
REGS_OK = {VTOR, RBAR, ISER1, ICER1, STIR, S.DATA['getopt_state.optind'][0], S.DATA['getopt_state.place'][0]}
FORBIDDEN = [(0x00000000, 0x00100000), (0x00FF0000, 0x01000000), (0x01000000, 0x01040000),
             (0x50039000, 0x5003A000), (0x40039000, 0x4003A000), (0x50003000, 0x50004000)]
CHUNK_HEX = 64          # hex chars per write in bypass mode (RX ring ~128 B); tune empirically
CHUNK_PAUSE = 0.05


def check_addr(a: int, n: int = 4):
    for lo, hi in FORBIDDEN:
        if a < hi and a + n > lo:
            raise SystemExit('REFUSED: 0x%x+%d overlaps protected range 0x%x-0x%x' % (a, n, lo, hi))
    if not (WIN_LO <= a and a + n <= WIN_HI) and a not in REGS_OK:
        raise SystemExit('REFUSED: 0x%x not in payload window or register allowlist' % a)


class Plan:
    """Collects / executes shell actions. execute=False -> print only."""
    def __init__(self, execute: bool):
        self.execute = execute
        self.sh = None
        if execute:
            from pendant_shell import PendantShell
            self.sh = PendantShell()

    def w32(self, a, v):
        check_addr(a)
        line = 'devmem 0x%x 32 0x%x' % (a, v)
        print('  ' + line)
        if self.execute:
            self.sh.cmd(line)
            if a not in (STIR, ICER1, ISER1):
                got = self.sh.read32(a)
                if got != v:
                    raise SystemExit('verify failed at 0x%x: 0x%x != 0x%x' % (a, got, v))

    def load(self, a, data: bytes):
        """Word-write loader (measured 2026-12-17: 'devmem load' bypass on 1.1.5 consumes only
        ~1 char per shell poll, i.e. ~25 B/s with 20 ms/char pacing and silent drops if faster,
        so plain 'devmem <a> 32 <v>' writes (~74 B/s) are used instead). Verified by readback."""
        check_addr(a, len(data))
        data = data + bytes(-len(data) % 4)
        words = struct.unpack('<%dI' % (len(data) // 4), data)
        print('  %d x devmem 0x%x.. 32 <word>  (+readback verify)' % (len(words), a))
        if not self.execute:
            return
        for i, w in enumerate(words):
            self.sh.cmd('devmem 0x%x 32 0x%x' % (a + 4 * i, w))
        got = self.sh.read_words([a + 4 * i for i in range(len(words))])
        bad = [i for i, w in enumerate(words) if got.get(a + 4 * i) != w]
        if bad:
            raise SystemExit('load verify mismatch at word %s' % bad[:8])

    def load_bypass(self, a, data: bytes):
        """devmem load -e (unreliable on 1.1.5; kept for reference, needs >=20 ms per char)."""
        check_addr(a, len(data))
        hexs = data.hex()
        if not self.execute:
            return
        ser = self.sh.ser
        self.sh.raw('devmem load -e 0x%x' % a, wait=1.0)        # prints "Loading..."; shell now in bypass
        for i in range(0, len(hexs), CHUNK_HEX):
            ser.write(hexs[i:i + CHUNK_HEX].encode()); ser.flush(); time.sleep(CHUNK_PAUSE)
        ser.write(b'\x18\x11'); ser.flush()                       # Ctrl-X Ctrl-Q -> "Number of bytes read: N"
        out = self.sh.drain(0.5).decode('utf-8', 'replace')
        if 'Number of bytes read: %d' % len(data) not in out:
            raise SystemExit('load byte count mismatch: %r' % out[-200:])
        words = (len(data) + 3) // 4
        got = self.sh.read_words([a + 4 * i for i in range(words)])
        back = b''.join(got[a + 4 * i].to_bytes(4, 'little') for i in range(words))[:len(data)]
        if back != data:
            raise SystemExit('load verify mismatch')


def payload():
    b = (HERE / 'out' / 'spawn_thread.bin').read_bytes()
    syms = {}
    for ln in (HERE / 'out' / 'spawn_thread.sym').read_text().split('\n'):
        p = ln.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    return b, syms


def cmd_rearm(p: Plan):
    print('# re-arm devmem dump (getopt state reset, RAM only)')
    p.w32(S.DATA['getopt_state.optind'][0], 1)
    p.w32(S.DATA['getopt_state.place'][0], S.DATA['getopt_EMSG'][0])


def cmd_spawn(p: Plan):
    code, syms = payload()
    assert CODE + len(code) <= WORK, 'payload overlaps data'
    flash_vt = struct.unpack('<85I', (Path(__file__).resolve().parents[3] / 'dumps/flash/chunks/app/00014000.bin').read_bytes()[0x200:0x200 + 340])
    vt = list(flash_vt); vt[16 + IRQ] = syms['isr_stub'] | 1
    print('# 1. code, k_work, name, zeroed thread object')
    p.load(CODE, code)
    p.load(WORK, struct.pack('<4I', 0, syms['work_handler'] | 1, 0, 0) + struct.pack('<4I', 0, 0, 0, 0) + b'ours\x00\x00\x00\x00')
    p.load(THREAD, bytes(0x200))
    print('# 2. RAM vector table (IRQ32 -> isr_stub)')
    p.load(T, struct.pack('<85I', *vt))
    print('# 3. XN off on MPU region 1 (stays off: thread code lives in RAM until reboot)')
    p.w32(RBAR, 0x20002000)
    print('# 4. VTOR -> RAM, fire IRQ32, restore VTOR')
    p.w32(VTOR, T); p.w32(ISER1, 1 << (IRQ - 32)); p.w32(STIR, IRQ)
    p.w32(ICER1, 1 << (IRQ - 32)); p.w32(VTOR, S.CONST['vtor_flash'])
    print('# 5. verify: STATUS.isr_hits==1, STATUS.submit_rc==1, STATUS.tid==0x%x, HEARTBEAT rising, kernel threads shows "ours"' % THREAD)
    if p.execute:
        time.sleep(2.5)
        st = p.sh.read_words([STATUS, STATUS + 4, STATUS + 8, HEARTBEAT])
        print({hex(k): hex(v) for k, v in st.items()})
        print(p.sh.cmd('kernel threads'))
    print('# undo: reboot (dev reset / power cycle). Nothing persistent was written.')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('step', choices=['rearm-dump', 'spawn'])
    ap.add_argument('--execute', action='store_true')
    ap.add_argument('--i-mean-it', action='store_true')
    a = ap.parse_args()
    if a.execute and not a.i_mean_it:
        ap.error('--execute needs --i-mean-it (owner greenlight required)')
    p = Plan(a.execute)
    {'rearm-dump': cmd_rearm, 'spawn': cmd_spawn}[a.step](p)


if __name__ == '__main__':
    main()
