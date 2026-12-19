#!/usr/bin/env python3
"""post-dump read-only probe for docs/archive/exploit/probe-free-control.md (SPU, MPU, RAM map, config round-trip)."""
import sys, json; sys.path.insert(0, '/Users/zeus/hub/pendant/tools/usb')
from pendant_shell import PendantShell
sh = PendantShell()
r = {}
def rd(addrs): 
    g = sh.read_words(list(addrs)); return {('0x%08x' % a): ('0x%08x' % v) for a, v in sorted(g.items())}
r['spu_flashregion'] = rd(range(0x50003600, 0x50003700, 4))   # 64 x 16 KiB regions PERM
r['spu_ramregion'] = rd(range(0x50003700, 0x50003800, 4))     # 64 x 8 KiB regions PERM
r['spu_misc'] = rd([0x50003400, 0x50003440, 0x50003480, 0x50003484, 0x50003490])  # CAP, EXTDOMAIN[0], DPPI, GPIOPORT
r['ctrlap'] = rd([0x50006500, 0x50006504, 0x50006540, 0x50006544, 0x50006548, 0x5000654c, 0x50006508])
r['scb'] = rd([0xE000ED00, 0xE000ED04, 0xE000ED08, 0xE000ED0C, 0xE000ED14, 0xE000ED24, 0xE000ED28, 0xE000ED2C, 0xE000ED34, 0xE000ED38, 0xE000E008])
r['mpu'] = rd([0xE000ED90, 0xE000ED94, 0xE000ED98, 0xE000ED9C, 0xE000EDA0, 0xE000EDA4, 0xE000EDA8, 0xE000EDAC, 0xE000EDB0, 0xE000EDB4, 0xE000EDB8, 0xE000EDC0, 0xE000EDC4])
r['nvic_iser'] = rd(range(0xE000E100, 0xE000E10C, 4))
r['nvmc'] = rd([0x50039400, 0x50039408, 0x50039504, 0x50039584])   # READY, READYNEXT, CONFIG, CONFIGNS
r['wdt'] = rd([0x40018000+0x400, 0x40018000+0x504, 0x40018000+0x508, 0x50018000+0x400, 0x50018504, 0x50018508])
r['pcd_shared_0x20000000'] = rd(range(0x20000000, 0x20000010, 4))
# RAM occupancy survey: first word of every 4 KiB page, plus 16 words in candidate holes
r['ram_page_heads'] = rd(range(0x20000000, 0x20080000, 0x1000))
for nm in ['kernel heap', 'kernel stacks']:
    r[nm] = sh.cmd(nm)
# config round-trip on a cosmetic field (reversible): led_brightness X -> 60 -> X
old = sh.cmd('config get led_brightness'); s1 = sh.cmd('config set led_brightness 60'); mid = sh.cmd('config get led_brightness')
s2 = sh.cmd('config set led_brightness ' + old.split(':')[-1].strip()); fin = sh.cmd('config get led_brightness')
r['config_roundtrip'] = dict(old=old, set=s1, mid=mid, restore=s2, final=fin)
r['config_get_bool'] = sh.cmd('config get allow_recording_on_usb')
r['config_bad'] = sh.cmd('config set led_brightness_nope 1')
r['settings_name'] = sh.cmd('settings read string bt/name')
r['dev ver'] = sh.cmd('dev ver')
print(json.dumps(r, indent=1))
