#!/usr/bin/env python3
"""pendant.py: probe-free control of the Limitless Pendant over the stock 1.1.5 USB Zephyr shell.

Safety model: every shell line goes through classify() first.
  READ        always allowed (status, get, list, devmem read, ...)
  REVERSIBLE  allowed; the old value is logged to dumps/unit-state/control-log.jsonl first
              (config set, led, mic/vad/sync flags, imu enable/disable, bt name, log level)
  DESTRUCTIVE refused unless --i-mean-it (erase, clear, write, reset, unpair, gen_keys,
              mcuboot upgrade/erase, devmem WRITE, kernel reboot, button long ...)
  NVM WRITE   devmem writes to internal flash / FICR / UICR / net region also need
              --allow-nvm-write on top of --i-mean-it. Do not.

Examples:
  pendant.py info
  pendant.py config list | get led_brightness | set led_brightness 50
  pendant.py led 40            pendant.py vad 3000          pendant.py sync-mode 0
  pendant.py mic --beam-dir 2 --raw-pdm off --store-raw off
  pendant.py devmem 0x14000 [--count 8]
  pendant.py nand-page 768     (raw SPI-NAND page read via 'flash page read')
  pendant.py button short      pendant.py run "kernel threads"
"""
from __future__ import annotations
import argparse
import json
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pendant_shell import DEFAULT_PORT, PendantShell  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
LOG = ROOT / 'dumps' / 'unit-state' / 'control-log.jsonl'

# ---------------------------------------------------------------- config schema
# Field names and current defaults are from 'config list' on fw 1.1.5 (2026-12-17).
# 'effect' is from the BLE protocol RE (docs/reference/ble-protocol.md) and the shell; see
# docs/archive/exploit/probe-free-control.md for the evidence and confidence of each.
CONFIG = {
    'server_name':      ('str',  'Wi-Fi/cloud upload host (empty = none). Cloud path; leave empty for local-only.'),
    'port_num':         ('str',  'Upload server port.'),
    'upload_method':    ('str',  'Upload transport (observed STREAM).'),
    'upload_period_sec': ('int', 'Upload batch period, seconds (300).'),
    'ingest_token':     ('str',  'Cloud ingest auth token (empty). Never needed locally.'),
    'should_store_raw_mic_data': ('bool', 'Store raw mic PCM to NAND instead of Opus (fills NAND fast).'),
    'beamforming_direction': ('int', 'Manual beam direction index (BLE SetDebugFeatures field 5).'),
    'should_output_manual_beamforming': ('bool', 'Emit manual-beam audio (field 4).'),
    'should_output_uncompressed_beamforming': ('bool', 'Emit uncompressed (PCM) beamformed audio (field 3).'),
    'should_output_raw_pdm_data': ('bool', 'Emit raw PDM mic data (field 2).'),
    'should_output_raw_omni_data': ('bool', 'Emit raw omni mic data (field 1).'),
    'vad_threshold_ms': ('int',  'VAD hangover: stop storing after this much silence (5000).'),
    'led_brightness':   ('int',  'RGB LED PWM brightness (78).'),
    'allow_recording_on_usb': ('bool', 'Keep recording while on USB power (false).'),
    'sync_mode':        ('int',  'BLE sync mode (0).'),
    'show_vad_status_led': ('bool', 'Light the LED on VAD activity.'),
    'show_debug_led':   ('bool', 'Debug LED patterns (field 9).'),
}

# ---------------------------------------------------------------- classifier
READ_PATTERNS = [
    r'help', r'\S+ -h', r'\S+ \S+ -h', r'dev (ver|get_bt_name)', r'device list',
    r'kernel (version|uptime( -p)?|threads|stacks|heap|cycles)', r'mcuboot', r'mcuboot_info( stored_images_info)?',
    r'battery info', r'config (list|get \S+)', r'settings (list( \S+)?|read( (hex|string))? \S+)',
    r'storage (status|state)', r'time (absolute|uptime|synced|consistency)', r'date get', r'imu read',
    r'flash (status|bad_blocks)', r'flash page (read|read_through|read_meta) \d+', r'flash page calc_page \d+ \d+',
    r'ftl (status|get_size|read_sector \d+|get_meta \d+|get_page \d+)', r'crypto get_keys',
    r'devmem (0x[0-9a-fA-F]+|\d+)( (8|16|32))?', r'devmem dump( \S+)* -a \S+ -s \S+( -w \S+)?', r'retval', r'shell (stats|backends)',
]
REVERSIBLE_PATTERNS = [
    r'config set \S+ .*', r'dev set_bt_name .+', r'imu (enable|disable)', r'kernel log-level \S+ [0-4]',
    r'battery force temp (-?\d+|clear)', r'button push( (short|double-short))?', r'date set .+',
    r'shell (echo|colors|prompt|vt100) (on|off)', r'flash set_active_cs [0-3]',
]
NVM = [(0x00000000, 0x00100000, 'app internal flash'), (0x00FF0000, 0x00FF1000, 'FICR'),
       (0x00FF8000, 0x00FF9000, 'UICR'), (0x01000000, 0x01040000, 'net flash (unmapped: faults)'),
       (0x50039000, 0x5003A000, 'NVMC (secure)'), (0x40039000, 0x4003A000, 'NVMC (non-secure)'),
       (0x50003000, 0x50004000, 'SPU')]


def classify(line: str) -> str:
    line = ' '.join(line.split())
    if any(re.fullmatch(p, line) for p in READ_PATTERNS):
        return 'read'
    if any(re.fullmatch(p, line) for p in REVERSIBLE_PATTERNS):
        return 'reversible'
    return 'destructive'   # default-deny: anything unknown is treated as destructive


def devmem_write_target(line: str):
    m = re.fullmatch(r'devmem (0x[0-9a-fA-F]+|\d+) (8|16|32) \S+', ' '.join(line.split()))
    if not m:
        return None
    a = int(m.group(1), 0)
    for lo, hi, name in NVM:
        if lo <= a < hi:
            return name
    return 'ram/peripheral'


class Guard:
    def __init__(self, i_mean_it=False, allow_nvm=False, dry_run=False):
        self.i_mean_it, self.allow_nvm, self.dry_run = i_mean_it, allow_nvm, dry_run

    def check(self, line: str) -> str:
        kind = classify(line)
        if kind == 'destructive':
            if not self.i_mean_it:
                raise SystemExit('REFUSED (destructive): %r. Re-run with --i-mean-it if you are sure.' % line)
            tgt = devmem_write_target(line)
            if tgt and tgt != 'ram/peripheral' and not self.allow_nvm:
                raise SystemExit('REFUSED: devmem write into %s. Needs --allow-nvm-write too.' % tgt)
        return kind


def log_event(ev: dict):
    LOG.parent.mkdir(parents=True, exist_ok=True)
    ev['t'] = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())
    with LOG.open('a') as f:
        f.write(json.dumps(ev) + '\n')


class Pendant:
    def __init__(self, port=DEFAULT_PORT, guard: Guard | None = None):
        self.guard = guard or Guard()
        self.port = port
        self._sh = None

    @property
    def sh(self) -> PendantShell:
        # Opened lazily, only after the guard/refusal checks have passed.
        if self._sh is None:
            self._sh = PendantShell(self.port)
        return self._sh

    def run(self, line: str, wait: float = 8.0) -> str:
        kind = self.guard.check(line)
        if self.guard.dry_run:
            return '[dry-run %s] %s' % (kind, line)
        out = self.sh.cmd(line, wait)
        if kind != 'read':
            log_event({'kind': kind, 'cmd': line, 'out': out[-500:]})
        return out

    # -- config
    def config_list(self) -> dict:
        out = self.run('config list')
        d = {}
        for ln in out.splitlines():
            if ': ' in ln or ln.rstrip().endswith(':'):
                k, _, v = ln.partition(':')
                if k.strip() in CONFIG:
                    d[k.strip()] = v.strip()
        return d

    def config_get(self, field: str) -> str:
        self._field(field)
        out = self.run('config get %s' % field)
        m = re.search(r'%s:\s*(.*)' % re.escape(field), out)
        return m.group(1).strip() if m else out.strip()

    def config_set(self, field: str, value) -> tuple[str, str]:
        typ = self._field(field)
        if typ == 'bool':
            v = str(value).lower()
            if v in ('1', 'on', 'yes', 'true'):
                value = 'true'
            elif v in ('0', 'off', 'no', 'false'):
                value = 'false'
            else:
                raise SystemExit('%s expects a boolean' % field)
        elif typ == 'int':
            int(str(value), 0)
        old = None if self.guard.dry_run else self.config_get(field)
        out = self.run('config set %s %s' % (field, value))
        new = None if self.guard.dry_run else self.config_get(field)
        log_event({'kind': 'config_set', 'field': field, 'old': old, 'new': new, 'requested': str(value), 'out': out})
        return old, new

    @staticmethod
    def _field(field):
        if field not in CONFIG:
            raise SystemExit('unknown config field %r; known: %s' % (field, ', '.join(CONFIG)))
        return CONFIG[field][0]

    # -- memory
    def devmem_read(self, addr: int, count: int = 1) -> dict[int, int]:
        for a in range(addr, addr + 4 * count, 4):
            for lo, hi, name in NVM:
                if name.startswith('net') and lo <= a < hi:
                    raise SystemExit('refusing read of 0x%x: net-core flash is not mapped in the app core '
                                     '(bus fault -> reboot)' % a)
        if self.guard.dry_run:
            return {}
        return self.sh.read_words(list(range(addr, addr + 4 * count, 4)))

    def devmem_write(self, addr: int, value: int, width: int = 32) -> str:
        return self.run('devmem 0x%x %d 0x%x' % (addr, width, value))

    # -- composite
    def info(self) -> dict:
        cmds = ['dev ver', 'dev get_bt_name', 'kernel version', 'kernel uptime', 'mcuboot', 'battery info',
                'storage status', 'time synced', 'date get', 'crypto get_keys']
        return {c: self.run(c) for c in cmds}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default=DEFAULT_PORT)
    ap.add_argument('--i-mean-it', action='store_true', help='allow DESTRUCTIVE commands (never used by default)')
    ap.add_argument('--allow-nvm-write', action='store_true', help='with --i-mean-it: allow devmem writes to flash/UICR/FICR/NVMC/SPU')
    ap.add_argument('--dry-run', action='store_true', help='classify and print, do not touch the device')
    ap.add_argument('--json', action='store_true')
    sub = ap.add_subparsers(dest='cmd', required=True)

    sub.add_parser('info')
    c = sub.add_parser('config'); cs = c.add_subparsers(dest='op', required=True)
    cs.add_parser('list'); cs.add_parser('fields')
    g = cs.add_parser('get'); g.add_argument('field')
    s = cs.add_parser('set'); s.add_argument('field'); s.add_argument('value')
    cs.add_parser('reset')                                   # destructive
    st = sub.add_parser('settings'); sts = st.add_subparsers(dest='op', required=True)
    sl = sts.add_parser('list'); sl.add_argument('subtree', nargs='?')
    sr = sts.add_parser('read'); sr.add_argument('name'); sr.add_argument('--type', choices=['hex', 'string'], default='hex')
    sw = sts.add_parser('write'); sw.add_argument('name'); sw.add_argument('value'); sw.add_argument('--type', choices=['hex', 'string'], default='hex')
    sd = sts.add_parser('delete'); sd.add_argument('name')
    d = sub.add_parser('devmem'); d.add_argument('addr'); d.add_argument('--count', type=int, default=1)
    d.add_argument('--write', metavar='VALUE', help='DESTRUCTIVE write (needs --i-mean-it)'); d.add_argument('--width', type=int, default=32)
    for name in ('battery', 'imu', 'flash-status', 'ftl-status', 'storage', 'keys', 'time', 'threads'):
        sub.add_parser(name)
    np_ = sub.add_parser('nand-page'); np_.add_argument('page', type=int); np_.add_argument('--meta', action='store_true')
    fs = sub.add_parser('ftl-sector'); fs.add_argument('sector', type=int)
    b = sub.add_parser('button'); b.add_argument('kind', choices=['short', 'double-short', 'long'])
    l = sub.add_parser('led'); l.add_argument('brightness', type=int)
    l.add_argument('--vad-led', choices=['on', 'off']); l.add_argument('--debug-led', choices=['on', 'off'])
    v = sub.add_parser('vad'); v.add_argument('ms', type=int)
    sm = sub.add_parser('sync-mode'); sm.add_argument('mode', type=int)
    u = sub.add_parser('record-on-usb'); u.add_argument('state', choices=['on', 'off'])
    m = sub.add_parser('mic', help='mic/beamforming/raw-output flags')
    m.add_argument('--beam-dir', type=int); m.add_argument('--manual-beam', choices=['on', 'off'])
    m.add_argument('--uncompressed-beam', choices=['on', 'off']); m.add_argument('--raw-pdm', choices=['on', 'off'])
    m.add_argument('--raw-omni', choices=['on', 'off']); m.add_argument('--store-raw', choices=['on', 'off'])
    bn = sub.add_parser('bt-name'); bn.add_argument('name', nargs='?')
    ll = sub.add_parser('log-level'); ll.add_argument('module'); ll.add_argument('level', type=int, choices=range(5))
    r = sub.add_parser('run', help='raw shell line (classified + guarded)'); r.add_argument('line')
    cl = sub.add_parser('classify', help='show how a shell line would be classified'); cl.add_argument('line')
    a = ap.parse_args(argv)

    if a.cmd == 'classify':
        print(classify(a.line), devmem_write_target(a.line) or '')
        return
    if a.cmd == 'config' and a.op == 'fields':
        for k, (t, e) in CONFIG.items():
            print('%-40s %-5s %s' % (k, t, e))
        return

    p = Pendant(a.port, Guard(a.i_mean_it, a.allow_nvm_write, a.dry_run))
    out = None
    onoff = lambda x: 'true' if x == 'on' else 'false'  # noqa: E731
    if a.cmd == 'info':
        out = p.info()
    elif a.cmd == 'config':
        if a.op == 'list':
            out = p.config_list()
        elif a.op == 'get':
            out = p.config_get(a.field)
        elif a.op == 'set':
            out = dict(zip(('old', 'new'), p.config_set(a.field, a.value)))
        elif a.op == 'reset':
            out = p.run('config reset')
    elif a.cmd == 'settings':
        if a.op == 'list':
            out = p.run('settings list' + (' ' + a.subtree if a.subtree else ''))
        elif a.op == 'read':
            out = p.run('settings read %s %s' % (a.type, a.name))
        elif a.op == 'write':
            out = p.run('settings write %s %s %s' % (a.type, a.name, a.value))
        else:
            out = p.run('settings delete %s' % a.name)
    elif a.cmd == 'devmem':
        addr = int(a.addr, 0)
        if a.write is not None:
            out = p.devmem_write(addr, int(a.write, 0), a.width)
        else:
            out = {'0x%08x' % k: '0x%08x' % v for k, v in sorted(p.devmem_read(addr, a.count).items())}
    elif a.cmd == 'battery':
        out = p.run('battery info')
    elif a.cmd == 'imu':
        out = p.run('imu read')
    elif a.cmd == 'flash-status':
        out = p.run('flash status', wait=4)
    elif a.cmd == 'ftl-status':
        out = p.run('ftl status') + '\n' + p.run('ftl get_size')
    elif a.cmd == 'storage':
        out = p.run('storage status') + '\n' + p.run('storage state')
    elif a.cmd == 'keys':
        out = p.run('crypto get_keys')
    elif a.cmd == 'time':
        out = {c: p.run(c) for c in ('time absolute', 'time uptime', 'time synced', 'date get')}
    elif a.cmd == 'threads':
        out = p.run('kernel threads') + '\n' + p.run('kernel stacks') + '\n' + p.run('kernel heap')
    elif a.cmd == 'nand-page':
        out = p.run('flash page %s %d' % ('read_meta' if a.meta else 'read', a.page), wait=10)
    elif a.cmd == 'ftl-sector':
        out = p.run('ftl read_sector %d' % a.sector, wait=10)
    elif a.cmd == 'button':
        # 'long' is held-button semantics (power/pairing/factory-reset paths): treated as destructive.
        line = 'button push %s' % a.kind
        out = p.run(line if a.kind != 'long' else line + ' ')  # trailing space keeps it off the reversible list
    elif a.cmd == 'led':
        out = {'led_brightness': p.config_set('led_brightness', a.brightness)}
        if a.vad_led:
            out['show_vad_status_led'] = p.config_set('show_vad_status_led', onoff(a.vad_led))
        if a.debug_led:
            out['show_debug_led'] = p.config_set('show_debug_led', onoff(a.debug_led))
    elif a.cmd == 'vad':
        out = p.config_set('vad_threshold_ms', a.ms)
    elif a.cmd == 'sync-mode':
        out = p.config_set('sync_mode', a.mode)
    elif a.cmd == 'record-on-usb':
        out = p.config_set('allow_recording_on_usb', onoff(a.state))
    elif a.cmd == 'mic':
        out = {}
        for opt, field in (('beam_dir', 'beamforming_direction'), ('manual_beam', 'should_output_manual_beamforming'),
                           ('uncompressed_beam', 'should_output_uncompressed_beamforming'),
                           ('raw_pdm', 'should_output_raw_pdm_data'), ('raw_omni', 'should_output_raw_omni_data'),
                           ('store_raw', 'should_store_raw_mic_data')):
            val = getattr(a, opt)
            if val is not None:
                out[field] = p.config_set(field, val if isinstance(val, int) else onoff(val))
        if not out:
            out = {f: p.config_get(f) for f in ('beamforming_direction', 'should_output_manual_beamforming',
                   'should_output_uncompressed_beamforming', 'should_output_raw_pdm_data',
                   'should_output_raw_omni_data', 'should_store_raw_mic_data', 'vad_threshold_ms')}
    elif a.cmd == 'bt-name':
        out = p.run('dev set_bt_name %s' % a.name) if a.name else p.run('dev get_bt_name')
    elif a.cmd == 'log-level':
        out = p.run('kernel log-level %s %d' % (a.module, a.level))
    elif a.cmd == 'run':
        out = p.run(a.line)
    if a.json or not isinstance(out, str):
        print(json.dumps(out, indent=2) if not isinstance(out, str) else json.dumps(out))
    else:
        print(out)


if __name__ == '__main__':
    main()
