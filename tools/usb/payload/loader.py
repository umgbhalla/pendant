#!/usr/bin/env python3
"""loader.py: RAM payload loader for stock fw 1.1.5 over the USB shell. SCAFFOLD.

Default is --plan (prints every shell line it would send; touches nothing).
Anything that writes requires --execute AND --i-mean-it. Writes are allowlisted to
the payload window 0x20068000-0x2006A000 plus VTOR/MPU-RBAR/NVIC ISER1/ICER1/STIR and
(optionally) the getopt state words. NVMC/UICR/flash/NAND are refused outright.

Steps (docs/archive/exploit/payload-loader-plan.md, docs/archive/exploit/rpc-mailbox-proof.md):
  spawn-rpc    load mailbox.S as thread "rpc" (REQ 0x20068430 / RES 0x20068440)
  rpc <op>     host-issued call: uptime | cycles | battery (fixed allowlist in mailbox.S)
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

WIN_LO, WIN_HI = 0x20068000, 0x2006B000   # 0x2006A000 page = rpc thread stack (static/unreferenced)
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


# ---------------------------------------------------------------- RPC mailbox (thread "rpc")
REQ, RES, WORK2, STATUS2, NAME2, CODE2, THREAD2, STACK2 = (
    0x20068430, 0x20068440, 0x20068460, 0x20068470, 0x20068480, 0x20068500, 0x20068A00, 0x2006A000)
OPS = {'uptime': 1, 'cycles': 2, 'battery': 3}


def payload2():
    b = (HERE / 'out' / 'mailbox.bin').read_bytes()
    syms = {}
    for ln in (HERE / 'out' / 'mailbox.sym').read_text().split('\n'):
        p = ln.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    assert CODE2 + len(b) <= 0x20068600, 'mailbox payload too large'
    return b, syms


def cmd_spawn_rpc(p: Plan):
    code, syms = payload2()
    print('# 1. mailbox code, REQ/RES/k_work/STATUS2/name, zeroed thread object')
    p.load(CODE2, code)
    p.load(REQ, bytes(0x10) + bytes(0x20) + struct.pack('<4I', 0, syms['work_handler2'] | 1, 0, 0)
           + bytes(0x10) + b'rpc\x00')
    p.load(THREAD2, bytes(0x200))
    print('# 2. IRQ32 entry of the RAM vector table -> isr2 (rest of table re-verified against flash)')
    flash_vt = struct.unpack('<85I', (Path(__file__).resolve().parents[3] / 'dumps/flash/chunks/app/00014000.bin').read_bytes()[0x200:0x200 + 340])
    vt = list(flash_vt); vt[16 + IRQ] = syms['isr2'] | 1
    p.load(T, struct.pack('<85I', *vt))
    print('# 3. MPU region 1 XN off (already off while "ours" runs; idempotent)')
    p.w32(RBAR, 0x20002000)
    print('# 4. VTOR -> RAM, fire IRQ32, restore VTOR + ICER')
    p.w32(VTOR, T); p.w32(ISER1, 1 << (IRQ - 32)); p.w32(STIR, IRQ)
    p.w32(ICER1, 1 << (IRQ - 32)); p.w32(VTOR, S.CONST['vtor_flash'])
    if p.execute:
        time.sleep(1.0)
        st = p.sh.read_words([STATUS2, STATUS2 + 4, STATUS2 + 8, STATUS2 + 12])
        print('STATUS2 tid=0x%x submit_rc=%d isr_hits=%d loops=%d' % tuple(st[STATUS2 + 4 * i] for i in range(4)))


def decode(op, status, lo, hi):
    if op == 1:
        t = lo | (hi << 32)
        return {'ticks': t, 'uptime_ms': t * 1000 >> 15}
    if op == 2:
        return {'cycles': lo}
    if op == 3:
        b = struct.pack('<II', lo, hi)
        mv, ma, c, pct, mah = struct.unpack('<HhbBB', b[:7])
        return {'mV': mv, 'mA': ma, 'C': c, 'pct': pct, 'mAh': mah, 'ret': '0x%x' % status}
    return {'status': '0x%x' % status}


def rpc(p: Plan, op: int, arg0=0, arg1=0, timeout=3.0):
    """Write REQ (args first, opcode last), wait for the thread to clear it, read RES."""
    print('  rpc op=%d: devmem 0x%x <- args, 0x%x <- %d; poll until 0' % (op, REQ + 4, REQ, op))
    if not p.execute:
        return None
    seq0 = p.sh.read32(RES + 12)
    p.w32(REQ + 4, arg0); p.w32(REQ + 8, arg1)
    p.sh.cmd('devmem 0x%x 32 0x%x' % (REQ, op))          # opcode last (no readback: thread may clear it)
    t0 = time.time()
    while time.time() - t0 < timeout:
        if p.sh.read32(REQ) == 0:
            break
        time.sleep(0.02)
    else:
        raise SystemExit('rpc timeout: REQ not consumed')
    r = p.sh.read_words([RES, RES + 4, RES + 8, RES + 12, RES + 16])
    status, lo, hi, seq, echo = (r[RES + 4 * i] for i in range(5))
    assert echo == op and seq == seq0 + 1, 'RES mismatch (echo %d seq %d->%d)' % (echo, seq0, seq)
    out = {'op': op, 'seq': seq, 'latency_s': round(time.time() - t0, 3)}
    out.update(decode(op, status, lo, hi))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('step', choices=['rearm-dump', 'spawn', 'spawn-rpc', 'rpc'])
    ap.add_argument('op', nargs='?', help='rpc: uptime | cycles | battery | <int>')
    ap.add_argument('args', nargs='*', type=lambda s: int(s, 0))
    ap.add_argument('--execute', action='store_true')
    ap.add_argument('--i-mean-it', action='store_true')
    a = ap.parse_args()
    if a.execute and not a.i_mean_it:
        ap.error('--execute needs --i-mean-it (owner greenlight required)')
    p = Plan(a.execute)
    if a.step == 'rpc':
        if not a.op:
            ap.error('rpc needs an op: %s' % ', '.join(OPS))
        op = OPS.get(a.op) or int(a.op, 0)
        args = (a.args + [0, 0])[:2]
        print(rpc(p, op, *args))
        return
    {'rearm-dump': cmd_rearm, 'spawn': cmd_spawn, 'spawn-rpc': cmd_spawn_rpc}[a.step](p)


if __name__ == '__main__':
    main()
