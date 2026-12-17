#!/usr/bin/env python3
"""RAM code-execution proof (owner-greenlit 2026-12-17). Non-persistent; RAM + SCB/NVIC/MPU writes only."""
import sys, time, struct
sys.path.insert(0, '/Users/zeus/hub/pendant/tools/usb')
from pendant_shell import PendantShell, DEVMEM_RE

T = 0x20068000            # RAM vector table copy (512-aligned)
S = 0x20068200            # stub
M = 0x20068300            # marker
IRQ = 32                  # EGU5, disabled in NVIC
NV = 16 + 69              # vector entries (Zephyr CONFIG_NUM_IRQS=69 on nRF5340 app)
VTOR, RNR, RBAR = 0xE000ED08, 0xE000ED98, 0xE000ED9C
ISER1, ICER1, ISPR1, STIR = 0xE000E104, 0xE000E184, 0xE000E204, 0xE000EF00
MAGIC = 0xC0DE1234
STUB = [0x49024801, 0x47706001, M, MAGIC]   # ldr r0,=M; ldr r1,=MAGIC; str r1,[r0]; bx lr
ALLOWED = set(range(T, T + 0x400, 4)) | {VTOR, RBAR, ISER1, ICER1, STIR}

log = []
def P(*a):
    s = ' '.join(str(x) for x in a); print(s, flush=True); log.append(s)

sh = PendantShell()
def W(a, v):
    assert a in ALLOWED, 'write outside allowlist: 0x%x' % a
    assert not (0x50039000 <= a < 0x5003A000 or 0x00FF8000 <= a < 0x00FF9000 or a < 0x00100000)
    out = sh.cmd('devmem 0x%x 32 0x%x' % (a, v))
    P('W 0x%08x <- 0x%08x  | %s' % (a, v, out.strip().replace('\n', ' / ')))
def R(a):
    v = sh.read32(a); P('R 0x%08x == 0x%08x' % (a, v)); return v

# flash vector table from our dump (cross-checked live below)
C = '/Users/zeus/hub/pendant/dumps/flash/chunks/app'
chunk = open(C + '/00014000.bin', 'rb').read()
vt = list(struct.unpack_from('<%dI' % NV, chunk, 0x200))

P('== baseline'); P(sh.cmd('kernel uptime'))
up0 = int(sh.cmd('kernel uptime').split()[1])
for a in (VTOR, RNR, RBAR, 0xE000EDA0, 0xE000ED94, ISER1, 0xE000E420): R(a)
assert R(VTOR) == 0x14200 and R(RNR) == 1 and R(RBAR) == 0x20002001, 'unexpected MPU/VTOR state: abort'
assert R(ISER1) & 1 == 0, 'IRQ32 already enabled: abort'
live = sh.read_words([0x14200 + 4 * i for i in range(NV)])
assert all(live[0x14200 + 4 * i] == vt[i] for i in range(NV)), 'dump/live vector table mismatch: abort'
P('vector table: %d entries, IRQ%d vec 0x%08x' % (NV, IRQ, vt[16 + IRQ]))

P('== 1. stub + marker')
for i, w in enumerate(STUB): W(S + 4 * i, w)
W(M, 0)
assert [R(S + 4 * i) for i in range(4)] == STUB and R(M) == 0, 'stub readback failed: abort'

P('== 2. RAM vector table copy')
vt2 = list(vt); vt2[16 + IRQ] = S | 1
for i, w in enumerate(vt2): W(T + 4 * i, w)
back = sh.read_words([T + 4 * i for i in range(NV)])
bad = [i for i in range(NV) if back.get(T + 4 * i) != vt2[i]]
assert not bad, 'table readback mismatch at %s: abort' % bad
P('table copy verified (%d words)' % NV)

hot = False
try:
    P('== 3. MPU region 1 XN off')
    W(RBAR, 0x20002000); assert R(RBAR) == 0x20002000
    P('== 4. VTOR -> RAM table'); hot = True
    W(VTOR, T); assert R(VTOR) == T
    P('== 5. enable + trigger IRQ%d' % IRQ)
    W(ISER1, 1 << (IRQ - 32))
    W(STIR, IRQ)
    time.sleep(0.2)
    P('== 6. marker')
    mk = R(M)
    P('RESULT marker = 0x%08x -> %s' % (mk, 'CODE RAN' if mk == MAGIC else 'did NOT run'))
finally:
    P('== 7. restore')
    W(ICER1, 1 << (IRQ - 32))
    if hot:
        W(VTOR, 0x14200)
    W(RBAR, 0x20002001)
    for a in (VTOR, RBAR, ISER1): R(a)
P('== 8. health')
up1 = int(sh.cmd('kernel uptime').split()[1])
P('uptime %d -> %d ms (%s)' % (up0, up1, 'no reboot' if up1 > up0 else 'REBOOTED'))
for c in ('dev ver', 'battery info', 'mcuboot', 'kernel stacks'):
    P('$ ' + c); P(sh.cmd(c))
open('/Users/zeus/hub/pendant/dumps/unit-state/ram-exec-test-2026-12-17.txt', 'w').write('\n'.join(log) + '\n')
