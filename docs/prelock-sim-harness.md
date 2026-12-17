# Offline pre-lock Renode harness (verified 2026-12-17)

Local/offline only: no USB device access, no probe, no hardware reset, no real
flash or dump writes, no installs. Renode is invoked through `sim/renode`
(v1.17.1, `/Applications/Renode.app`). Run from `/Users/zeus/hub/pendant`.

## Files

| Path | Role |
|---|---|
| `sim/nrf5340_prelock_harness.repl` | nRF5340 app-core platform for pre-lock work: Cortex-M33, flash/RAM, mapped FICR + UICR memory, logging SPU_S Python peripheral at `0x50003000` (FLASHREGION/RAMREGION PERM), logging non-destructive NVMC Python peripheral at `0x50039000`, tagged unmodelled blocks. |
| `sim/pendant-prelock-harness.resc` | Loads the private stock dump + FICR/UICR dumps, installs the loader-range write watchpoint, bounded-steps the stock loader, direct-calls stock `fprotect_area` (aligned + misaligned), then runs synthetic program/erase/NVMC command logging proofs. |
| `docs/prelock-sim-harness.md` | This file (commands, verified output, limits, next experiment). |

Stock loader identity verified before/after the run (file unchanged):

```sh
dd if=dumps/flash/app_00000000-00100000.bin bs=1 count=$((0x14000)) 2>/dev/null \
  | shasum -a 256
# bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a
```

## Exact working command

```sh
cd /Users/zeus/hub/pendant
sim/renode --disable-xwt -P -1 sim/pendant-prelock-harness.resc
```

Optional shorter bounded step (default `30000`; read via env var inside the
monitor Python block):

```sh
PRELOCK_STEPS=1000 sim/renode --disable-xwt -P -1 sim/pendant-prelock-harness.resc
```

Exit status 0, ~2–3 s wall time. It prints `[WARNING] ... PRELOCK ...` lines to
stdout (monitor `echo`/Python `print` are suppressed in `-P -1` batch mode, so
the harness emits evidence through Renode logging).

## Verified output (abridged, exact key lines)

```text
cpu: PRELOCK watchpoint-armed mode=CPU.SetHookAtMemoryAccess range=0x0000-0x13FFF access=WRITE
cpu: PRELOCK vector-sp=0x2004f860 vector-reset-pc=0x47d5
cpu: PRELOCK app-magic=0x96f3b83dL app-hdr-size=0x200
cpu: PRELOCK ficr-codepagesize=0x1000 ficr-codesize=0x100 ficr-trim0-addr=0x5000e640 ficr-trim0-data=0x25
nvmc: PRELOCK-NVMC-INIT base=0x50039000 READY=1 READYNEXT=1 non_destructive=true
cpu: PRELOCK nvmc-ready=1 nvmc-readynext=1 nvmc-config=0x0
cpu: PRELOCK watchpoint-active mode=CPU.SetHookAtMemoryAccess range=0x0000-0x13FFF access=WRITE
cpu: PRELOCK bounded-step-start instructions=30000
cpu: Setting initial values: PC = 0x47D5, SP = 0x2004F860.
pendant-prelock: Machine started.
cpu: PRELOCK bounded-step-done executed=30000 dt=0.76 pc=0xd2fa sp=0x2004cf10
cpu: PRELOCK post-step loader-writes=0 first=None
cpu: PRELOCK post-step nvmc-ready=1 nvmc-readynext=1 nvmc-config=0x0
cpu: PRELOCK fprotect-setup sentinel=0x2007FF00 sentinel-code=0xBF00BF00 ret-hook=installed
spu: PRELOCK-SPU-INIT base=0x50003000 FLASHREGION_PERM=0x50003600 RAMREGION_PERM=0x50003700 default_read=0 logging=true
cpu: PRELOCK fprotect-pre spu-perm0=0x0 spu-writes=0 loader-writes=0 nvmc-config=0x0
spu: PRELOCK-SPU-WRITE pc=0x788c reg=FLASHREGION[0].PERM offset=0x600L address=0x50003600L value=0x115L
spu: PRELOCK-SPU-WRITE pc=0x788c reg=FLASHREGION[1].PERM offset=0x604L address=0x50003604L value=0x115L
spu: PRELOCK-SPU-WRITE pc=0x788c reg=FLASHREGION[2].PERM offset=0x608L address=0x50003608L value=0x115L
spu: PRELOCK-SPU-WRITE pc=0x788c reg=FLASHREGION[3].PERM offset=0x60cL address=0x5000360cL value=0x115L
spu: PRELOCK-SPU-WRITE pc=0x788c reg=FLASHREGION[4].PERM offset=0x610L address=0x50003610L value=0x115L
cpu: PRELOCK fprotect-success steps=53 sentinel-hit=True r0=0x0L pc=0x2007ff00 sp=0x2004f860L lr=0x2007ff01L
cpu: PRELOCK fprotect-success spu-write-delta=5 spu-writes=[(30860, 1342191104, 4, 277), (30860, 1342191108, 4, 277), (30860, 1342191112, 4, 277), (30860, 1342191116, 4, 277), (30860, 1342191120, 4, 277)]
cpu: PRELOCK fprotect-success loader-write-delta=0 nvmc-config=0x0
cpu: PRELOCK fprotect-success spu-perm-readback=0x115 0x115 0x115 0x115 0x115 0x0
cpu: PRELOCK fprotect-misaligned-r0 steps=8 sentinel-hit=True r0=0xffffffeaL spu-write-delta=0 loader-write-delta=0 nvmc-config=0x0
cpu: PRELOCK fprotect-misaligned-r0 spu-perm-readback=0x115 0x115 0x115 0x115 0x115 0x0
cpu: PRELOCK fprotect-misaligned-r1 steps=8 sentinel-hit=True r0=0xffffffeaL spu-write-delta=0 loader-write-delta=0 nvmc-config=0x0
cpu: PRELOCK fprotect-misaligned-r1 spu-perm-readback=0x115 0x115 0x115 0x115 0x115 0x0
cpu: PRELOCK flashmap-preinit flash_map=0x0 device_state_bytes=0 0 0 0 0 0 0 0 0 0 0 0
cpu: PRELOCK flashmap-preinit-open5 steps=9 rc=0xfffffff3L ptr=0x0 expect=-13(EACCES)
cpu: PRELOCK flashmap-data-copy src=0x11984 dst=0x20002000 len=0x4cc flash_map=0x109a8 startup_memcpy=0xaba0
cpu: PRELOCK flashmap-map-only-open5 steps=77 rc=0xffffffedL ptr=0x0 expect=-19(ENODEV) device_state_bytes=0 0 0 0 0 0 0 0 0 0 0 0
cpu: PRELOCK flashmap-device-states initialized=ram,internal,spi,nand bytes=0 1 0 1 0 0 0 0 0 1 0 1 (emu of 0x9c54..0x9c96 post-success state[0]=0,state[1]|=1)
cpu: PRELOCK flashmap-internal-layout addr=0x2000638C pages_count=0x100 pages_size=0x1000 from nrf_flash_init 0x68e8 (0xdf5c/0xdf56)
cpu: PRELOCK flashmap-nand-layout addr=0x200064A8 pages_count=0x17700(emulated map extent) pages_size=0x1000 (spi_nand_init 0x972e store; ONFI probe unmodelled)
cpu: PRELOCK flashmap-open id=0 steps=33 rc=0 ptr=0x109a8 fa_id=0 fa_off=0x0 fa_size=0x10000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xfcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=68
cpu: PRELOCK flashmap-open id=1 steps=42 rc=0 ptr=0x109b8 fa_id=1 fa_off=0x0 fa_size=0x14000 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0x13cd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=68
cpu: PRELOCK flashmap-open id=2 steps=51 rc=0 ptr=0x109c8 fa_id=2 fa_off=0x0 fa_size=0x40000 fa_dev=0x10498 align=4 align_steps=10 boot_status_off=0x3f3d0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=68
cpu: PRELOCK flashmap-open id=3 steps=60 rc=0 ptr=0x109d8 fa_id=3 fa_off=0x10000 fa_size=0xec000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xebcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=4 steps=69 rc=0 ptr=0x109e8 fa_id=4 fa_off=0x14000 fa_size=0x200 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0xfffffed0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=5 steps=78 rc=0 ptr=0x109f8 fa_id=5 fa_off=0x14000 fa_size=0xec000 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0xebcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=6 steps=87 rc=0 ptr=0x10a08 fa_id=6 fa_off=0x14200 fa_size=0xeae00 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0xeaad0L sector_rc=0 sector_off=0xfffffe00L sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=7 steps=96 rc=0 ptr=0x10a18 fa_id=7 fa_off=0x14200 fa_size=0xeae00 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0xeaad0L sector_rc=0 sector_off=0xfffffe00L sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=8 steps=105 rc=0 ptr=0x10a28 fa_id=8 fa_off=0x40000 fa_size=0x0 fa_dev=0x10498 align=4 align_steps=10 boot_status_off=0xfffff3d0L sector_rc=4294967262 sector_off=0xdead sector_size=0xdead sector_steps=12
cpu: PRELOCK flashmap-open id=9 steps=114 rc=0 ptr=0x10a38 fa_id=9 fa_off=0xfc000 fa_size=0x40000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0x3fcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=10 steps=123 rc=0 ptr=0x10a48 fa_id=10 fa_off=0xff000 fa_size=0x1000 fa_dev=0x104ac align=1 align_steps=10 boot_status_off=0xcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=11 steps=132 rc=0 ptr=0x10a58 fa_id=11 fa_off=0x13c000 fa_size=0xc3000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xc2cd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=12 steps=141 rc=0 ptr=0x10a68 fa_id=12 fa_off=0x1ff000 fa_size=0x1000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=13 steps=150 rc=0 ptr=0x10a78 fa_id=13 fa_off=0x200000 fa_size=0x100000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xffcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=14 steps=159 rc=0 ptr=0x10a88 fa_id=14 fa_off=0x300000 fa_size=0x17400000 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0x173ffcd0L sector_rc=0 sector_off=0x0 sector_size=0x1000 sector_steps=70
cpu: PRELOCK flashmap-open id=15 steps=168 rc=0 ptr=0x10a98 fa_id=15 fa_off=0x17700000 fa_size=0x0 fa_dev=0x104d4 align=1 align_steps=11 boot_status_off=0xfffffcd0L sector_rc=4294967262 sector_off=0xdead sector_size=0xdead sector_steps=12
cpu: PRELOCK flashmap-open id=16 steps=157 rc=0xfffffffeL ptr=0x0
cpu: PRELOCK flashmap-summary opened=16 align_by_id={0: 1, 1: 1, 2: 4, 3: 1, 4: 1, 5: 1, 6: 1, 7: 1, 8: 4, 9: 1, 10: 1, 11: 1, 12: 1, 13: 1, 14: 1, 15: 1} align_gt8_count=0 max_align=4
cpu: PRELOCK flashmap-key aligns: nand3=1 nand9=1 app_primary5=1 ram2=4 ram8=4
cpu: PRELOCK flashmap-tests-done loader-write-delta=0 nvmc-config=0x0
nvmc: PRELOCK-NVMC-WRITE pc=0x20000000 reg=CONFIG offset=0x504 old=0x0 new=0x1L mode=WRITE(Wen)
cpu: PRELOCK synth-config-writeback=0x1 pc=0x20000002
cpu: PRELOCK-FLASH-FIRST-WRITE pc=0x20000000 address=0x13ff0 width=4 value=0xcafebabeL nvmc_wen=1(WRITE(Wen))
cpu: PRELOCK synth-loader-readback addr=0x13FF0 value=0xcafebabeL
cpu: PRELOCK synth-watchpoint-total-writes=1 first=(536870912, 81904, 4, 3405691582L, 1) events=[...]
nvmc: PRELOCK-NVMC-WRITE pc=0x20000000 reg=CONFIG offset=0x504 old=0x1L new=0x2L mode=ERASE(Een)
cpu: PRELOCK synth-erase-config-writeback=0x2 pc=0x20000002
cpu: PRELOCK-FLASH-WRITE pc=0x20000000 address=0x13000 width=4 value=0xffffffffL nvmc_wen=2(ERASE(Een)) erase_value_store=true
cpu: PRELOCK synth-erase-store-readback addr=0x13000 value=0xffffffffL
cpu: PRELOCK synth-after-erase-store total-writes=2 events=[...]
nvmc: PRELOCK-NVMC-WRITE pc=0x20000000 reg=ERASEALL offset=0x50C value=0x1L NOT_EXECUTED
cpu: PRELOCK synth-eraseall-register-test pc=0x20000002
nvmc: PRELOCK-NVMC-WRITE pc=0x20000000 reg=CONFIG offset=0x504 old=0x2L new=0x0L mode=READONLY(Ren)
cpu: PRELOCK synth-final-nvmc-config=0x0 pc=0x20000002
cpu: PRELOCK harness-complete
```

What this proves:

- The vector table is sane: SP `0x2004f860` in RAM, Thumb reset PC `0x47d5`
  inside the loader; app header at `0x14000` is `0x96f3b83d` with size `0x200`.
- FICR/UICR are real mapped data, so `SystemInit` reads the unit's TRIMCNF pair
  (`0x5000e640 -> 0x25`) instead of treating zero reads as addresses.
- NVMC READY (`0x400`) and READYNEXT (`0x408`) return 1; CONFIG reads 0 initially.
- 30,000 bounded instructions run (`cpu.Step(30000)`), PC ends at `0xd2fa`, SP at
  `0x2004cf10`; **zero** loader flash writes occurred during this bounded boot.
- Direct-call `fprotect_area(0, 0x14000)` at `0x7864` (implementation:
  `0x7864..0x7898`) returned to the RAM sentinel at `0x2007ff00` in 53 steps
  with **R0 = 0** and SP restored to `0x2004f860`. It emitted **exactly five**
  CPU writes of `0x115` at PC `0x788c` to SPU `FLASHREGION[0..4].PERM`
  (`0x50003600/604/608/60C/610`); readback `0x115` five times and `0x0` at
  `0x50003614`. Loader write delta was **0**; NVMC CONFIG remained **0**.
- Misaligned calls `(R0=1, R1=0x14000)` and `(R0=0, R1=1)` returned to sentinel
  in 8 steps with **R0 = 0xffffffea = -22 = -EINVAL** (note: `0xffffffeb`
  would be -21; the stock instruction is `mvn.w r0,#21` = `~21 = 0xffffffea`),
  **zero** SPU writes, **zero** loader writes, NVMC CONFIG still 0.
- Direct-call `flash_area_open(id, &fap)` for IDs 0..15 succeeded (ID 16
  returned `0xfffffffe` = -2 ENOENT). Per-area `struct flash_area` fields and
  `flash_area_align(fap)` values are in the next section; **every area returned
  align 1 or 4, none >8**, including NAND areas 3/9 (align 1) and app primary 5
  (align 1).
- Synthetic CPU Thumb stores from RAM at `0x20000000` prove logging:
  - `STR` to NVMC `CONFIG` (`0x50039504`) logs old/new WEN mode with PC.
  - `STR` to loader `0x13ff0` logs PC `0x20000000`, target address `0x13ff0`,
    width 4, value `0xcafebabe`, NVMC mode `Wen`; readback matches; watchpoint
    total writes = 1.
  - `CONFIG = Een` + `STR 0xFFFFFFFF` to `0x13000` logs the nRF5340 page-erase
    style target address/value (`nvmc_wen=2(ERASE(Een)) erase_value_store=true`).
  - `STR 1` to `ERASEALL` (`0x5003950C`) logs `NOT_EXECUTED` with PC.
  - `CONFIG` restored to 0. Emulator memory was mutated only in the emulator;
    dump files were not touched.

Optional interactive inspection (delete final `quit` in the `.resc`, run with
`--port 1234`, then `telnet localhost 1234`); keep `cpu Step N` bounded.

## NVMC register map verified for nRF5340 (not nRF52)

Checked against the locally installed NCS v3.4.0 MDK headers:

- `/Users/zeus/ncs/v3.4.0/modules/hal/nordic/nrfx/bsp/stable/mdk/nrf5340_application.h`
  (`NRF_NVMC_Type` @ `0x50039000`, `FLASHREGION`/`RAMREGION` in `NRF_SPU_Type` @ `0x50003000`)
- `/Users/zeus/ncs/v3.4.0/modules/hal/nordic/nrfx/bsp/stable/mdk/nrf5340_application_bitfields.h`
- `/Users/zeus/ncs/v3.4.0/modules/hal/nordic/nrfx/hal/nrf_nvmc.h` and
  `/Users/zeus/ncs/v3.4.0/modules/hal/nordic/nrfx/drivers/src/nrfx_nvmc.c`

| Register | Offset | Behaviour modelled |
|---|---:|---|
| `READY` | `0x400` | read returns bit0 = 1 (never busy) |
| `READYNEXT` (READY2) | `0x408` | read returns bit0 = 1 (write-ready) |
| `CONFIG` | `0x504` | stored; write logged with PC, old/new, WEN name (`0=Ren`, `1=Wen`, `2=Een`, `4=PEen`) |
| `ERASEALL` | `0x50C` | write logged with PC, `NOT_EXECUTED` |
| `ERASEPAGEPARTIALCFG` | `0x51C` | stored; write logged |
| `CONFIGNS` | `0x584` | stored; write logged |
| `WRITEUICRNS` | `0x588` | write logged, `NOT_EXECUTED` |
| `0x508/0x510/0x514/0x518` | — | **reserved on nRF5340**; logged `RESERVED_NRF52_ONLY`/ignored if written |

There is **no** `ERASEPAGE`, `ERASEPAGEPARTIAL` or `ERASEUICR` register on
nRF5340 (those are nRF52 offsets). On nRF5340, `nrf_nvmc_page_erase_start()`
writes `0xFFFFFFFF` directly to the flash page address while `CONFIG.WEN=2`
(or partial erase under `WEN=4`). The watchpoint therefore logs CPU flash stores
with target address, width, value, PC and the tracked NVMC WEN mode, flagging
`0xFFFFFFFF` stores as erase-value stores. NVMC peripheral size is `0x590`;
the errata-160 targets `0x50039E04/0x50039E08` are outside NVMC and tagged
unmodelled.

## FICR/UICR mapping caveat (important)

`sim/nrf5340_cpuapp.repl` tags FICR (`0xFF0000`) and UICR (`0xFF8000`) as
zero-returning stubs. Stock `SystemInit` reads `FICR.TRIMCNF[32]` at
`0xFF0300+8*i` as `(address,value)` pairs and writes value to address (code at
`0x7EEE..0x7F0A`). With zero-returning FICR, the loop writes 32 zero words to
address `0x0` — a false loader write that also corrupts loader words in the
emulator. The pre-lock platform therefore maps FICR/UICR as `MappedMemory`
loaded from the unit's local dumps (`dumps/flash/ficr_*.bin`,
`dumps/flash/uicr_*.bin`); TRIMCNF's terminator (`0xFFFFFFFF` after 7 entries)
ends the loop with zero loader writes. Keep those dumps local/private.

## Watchpoint implementation note

`sysbus.AddWatchpointHook` is exact-address/width only (verified: a Hook at
`0x100` did not fire for a write at `0x104`). Covering the loader range
`0x0..0x13FFF` word-by-word would need 20,480 hooks; registration measured
superlinear (~4.7 s for 6100 hooks in Renode 1.17.1, extrapolating to ~1 min).
The harness instead installs `cpu.SetHookAtMemoryAccess` and filters CPU
`MemoryWrite`/`MemoryIOWrite` operations with `paddr < 0x14000` — one hook
covering the whole range and all widths. It also tracks writes to
`0x50039504` to label the NVMC mode. The hook is armed after
`cpu VectorTableOffset` and the bounded step is invoked as `cpu.Step(...)` from
the monitor Python engine; calling the monitor command `cpu Step` while this
Python memory-access hook is active stalled in Renode 1.17.1 (it worked when
`cpu.Step` was called from inside the Python block). Direct monitor/sysbus
writes (`sysbus WriteDoubleWord ...`) bypass the CPU memory-access hook; the
synthetic proof uses real CPU Thumb stores from RAM so it exercises the hook.

## Stubs and limitations (current harness)

- **NVMC is non-destructive/logging only.** READY/READYNEXT are forced ready;
  CONFIG/commands are recorded, ERASEALL/WRITEUICRNS are not executed. Program
  writes still update Renode's `MappedMemory` copy (no `old & new` flash rule,
  no per-page erase implementation, no partial-erase timing, no busy waits).
- **SPU_S is a logging model, not enforcement.** `0x50003000` PythonPeripheral
  stores/returns register values (default read 0; reset permissions are not
  known/measured) and logs FLASHREGION/RAMREGION PERM writes with CPU PC.
  It does not block NVMC/flash writes or model bus faults when a permission is
  locked; separate SPU reads/writes outside `0x50003000–0x50003BFF` (including
  the legacy `0x50840000` tag) are unmapped/tagged.
- **Unmodelled peripherals:** regulators/oscillators (`0x50015xxx`), GPIO,
  CRYPTOCELL, SPIM4/SPI-NAND/FTL, IPC, USB/CDC serial recovery, codec, sensors,
  timers/radio. Stock loader reaches its polling/init boundary and is only
  stepped in a bounded way; no unbounded `start`/`RunFrom` and no full app boot.
- **No crypto/signature verification**, no serial parser/SMP frames yet.
  CryptoCell and USB are absent.
- FICR/UICR come from this unit's private dumps; using another unit or a
  missing dump requires changing `$ficr`/`$uicr` inputs. Never run this
  platform with a zero FICR unless you intend to see the false `0x0` writes.
- Direct-call sentinel is two Thumb NOPs at `0x2007FF00` plus `cpu.AddHook`;
  each call is stepped one instruction at a time inside a bounded loop
  (max 2000). A branch-to-self sentinel (`0xE7FE`) caused subsequent stepping
  in the same Renode run to stall, so NOPs + hook are used instead.
- Watchpoint logs the first loader write in detail (PC/address/width/value/WEN),
  then additional writes up to 16 events; total count is kept. It does not pause
  or abort on a hit.
- Earlier untracked draft files `sim/nrf5340_prelock.repl` /
  `sim/pendant-prelock-diagnostic.resc` are not used by this harness; note that
  the draft `.repl` listed `0x508`/`0x518` as erase registers (nRF52-only) and
  did not map real FICR data.

## Verified direct-call result: stock `fprotect_area(0, 0x14000)`

**Implemented in `sim/pendant-prelock-harness.resc` (offline only).** Stock
`fprotect_area` is at `0x7864` (called from `main` at `0x698`; see
[mcuboot-stock-fingerprint.md](mcuboot-stock-fingerprint.md)). It validates
low-14-bit alignment of `r0|r1`, computes start page `r0>>14`, page count
`r1>>14`, and writes `0x115` to `SPU_S->FLASHREGION[page].PERM` at
`0x50003000 + 4*(0x180+page)`, returning 0; misalignment returns
`mvn r0,#21 = 0xffffffea` (-22/-EINVAL). No device or real flash access.

| Case | `r0` range / size | Steps to sentinel | Return `R0` | SPU writes | Loader writes | NVMC CONFIG |
|---|---|---:|---:|---|---:|---:|
| Aligned `(0, 0x14000)` | 0..0x13FFF (5 pages) | 53 | `0x0` | 5 × `0x115` at `0x50003600/604/608/60C/610` (PC `0x788c`) | 0 | 0 |
| Misaligned `R0=1` | 1 / 0x14000 | 8 | `0xffffffea` | 0 | 0 | 0 |
| Misaligned `R1=1` | 0 / 1 | 8 | `0xffffffea` | 0 | 0 | 0 |

Readback after aligned call: `0x50003600..0x50003610` = `0x115` × 5,
`0x50003614` = `0x0`. SPU readback after both misaligned calls is unchanged.
The success return stack restores `SP=0x2004f860`; sentinel capture observed
`PC=0x2007ff00`, `LR=0x2007ff01`.

Note on numbering: `0xffffffea` is `-22` (`-EINVAL`); `0xffffffeb` would be
`-21`. The stock instruction at `0x7894` is `mvn.w r0, #21`, so the emulator
observes `0xffffffea` for both misaligned cases.

## Verified direct-call result: `flash_area_open(0..15)` / `flash_area_align` / sector path

**Implemented in `sim/pendant-prelock-harness.resc` (offline only).** Stock
`flash_area_open` is at `0x2310` (`r0=id`, `r1=&fap` out pointer). On success it
returns 0 and stores the record pointer (records start at flash `0x109A8`, 16
bytes each, stride 16). `flash_area_align` is at `0xcf44` (calls
`dev->api->get_parameters(dev)` at `api+0x0c` and returns the first word
`write_block_size`). `flash_area_get_size` is a header inline returning
`fa->fa_size` (no standalone symbol; compiled inline at `bs_upload` `0x3CE4`
`ldr r6,[r9,#8]`); we read `fa_size` directly. `flash_area_get_sector` is at
`0xb3ec` (`fap, off, &flash_sector`); `boot_status_off` is at `0xb5ba` and
calls `flash_area_align` (`fa_size - 0x30 - 0x300*align`).

### Init state required (observed + emulated exactly)

Before calling `flash_area_open`, the harness logs and fixes three startup
preconditions:

1. **`flash_map` global (`0x2000211C`) is 0 before startup `.data` copy.**
   `flash_area_open` returns `0xfffffff3` (-13 / `EACCES`) when `flash_map==NULL`.
   Startup code `0xaba0` does `memcpy(dst=0x20002000, src=flash 0x11984,
   len=0x4cc)` (after BSS clear `0x9cd0`: `0x200024d0..0x2004bf1f`); the copy
   places flash word `0x11AA0 = 0x109A8` at RAM `0x2000211C`. The harness runs
   that exact `0x4cc` byte copy: `flash_map` becomes `0x109a8`.
2. **Device init states are all zero before Zephyr device init.** With
   `flash_map` set but states zero, `flash_area_open(5)` returns `0xffffffed`
   (-19 / `ENODEV`) because `device_is_ready` (`0xfc34`) requires
   `state[1]&1 == 1` and `state[0] == 0`. The Zephyr device-init loop
   `0x9c54..0x9c96` sets `state[0]=init_res` (0 on success) and
   `state[1] |= 1` after each driver init. A bounded 1,250,000-step startup run
   in Renode naturally reached `flash_map=0x109a8` and internal-flash state
   bytes `[0,1]` (ready); the RAM-flash init `0x68a8` was still clearing its
   256 KiB RAM-flash-sim buffer and NAND init (`0x96fc`) needs SPI/ONFI probe
   (SPI NAND unmodelled). The harness therefore writes the exact post-success
   state bytes `[0,1]` for `ram` (`0x200022d4`), `internal` (`0x200022d6`),
   `spi` (`0x200022dc`) and `nand` (`0x200022de`).
3. **Driver page layouts for the sector path.** Internal `nrf_flash_init`
   (`0x68e8`) sets `dev_layout` at `0x2000638C` to `pages_count=0x100`
   (`0xdf5c`) and `pages_size=0x1000` (`0xdf56`); harness writes those values.
   RAM-flash page layout is static at flash `0x10B34 = {0x40, 0x1000}`
   (`page_layout` `0x67a4`), no RAM init required. `spi_nand_init` (`0x96fc`)
   writes `pages_size=0x1000` at `dev->data=0x200064A8` (`0x972e`) and
   `pages_count` from `0x9a50` (ONFI/probe dependent; SPI NAND unmodelled), so
   harness emulates the post-init NAND layout with `pages_size=0x1000` and
   `pages_count=0x17700` (covers the flash-map max extent `0x17700000`).
   **Alignment does not depend on these RAM layouts**: `get_parameters` reads
   static flash config (`0x10b6c` internal, `0x10c80` NAND, `0x10b3c` RAM).

### Exact per-area results (all 16 IDs)

| ID | `fap` ptr | `fa_id` | `fa_off` | `fa_size` | `fa_dev` (device) | `align` | `boot_status_off` | `sector` off/size (`off=0`) |
|---:|---:|---:|---:|---:|---|---:|---:|---|
| 0 | `0x109a8` | 0 | `0x0` | `0x10000` | `0x104d4` `nand_flash@0` | **1** | `0xfcd0` | 0 / `0x1000` |
| 1 | `0x109b8` | 1 | `0x0` | `0x14000` | `0x104ac` `flash-controller@39000` | **1** | `0x13cd0` | 0 / `0x1000` |
| 2 | `0x109c8` | 2 | `0x0` | `0x40000` | `0x10498` `nordic_ram-flash-controller@0` | **4** | `0x3f3d0` | 0 / `0x1000` |
| 3 | `0x109d8` | 3 | `0x10000` | `0xec000` | `0x104d4` `nand_flash@0` | **1** | `0xebcd0` | 0 / `0x1000` |
| 4 | `0x109e8` | 4 | `0x14000` | `0x200` | `0x104ac` internal | **1** | `0xfffffed0` | 0 / `0x1000` |
| 5 | `0x109f8` | 5 | `0x14000` | `0xec000` | `0x104ac` internal/app primary | **1** | `0xebcd0` | 0 / `0x1000` |
| 6 | `0x10a08` | 6 | `0x14200` | `0xeae00` | `0x104ac` internal | **1** | `0xeaad0` | `0xfffffe00` / `0x1000` (unaligned `fa_off`) |
| 7 | `0x10a18` | 7 | `0x14200` | `0xeae00` | `0x104ac` internal | **1** | `0xeaad0` | `0xfffffe00` / `0x1000` |
| 8 | `0x10a28` | 8 | `0x40000` | `0x0` | `0x10498` RAM | **4** | `0xfffff3d0` | `0xffffffde` (-34 ERANGE; zero size) |
| 9 | `0x10a38` | 9 | `0xfc000` | `0x40000` | `0x104d4` NAND | **1** | `0x3fcd0` | 0 / `0x1000` |
| 10 | `0x10a48` | 10 | `0xff000` | `0x1000` | `0x104ac` internal | **1** | `0xcd0` | 0 / `0x1000` |
| 11 | `0x10a58` | 11 | `0x13c000` | `0xc3000` | `0x104d4` NAND | **1** | `0xc2cd0` | 0 / `0x1000` |
| 12 | `0x10a68` | 12 | `0x1ff000` | `0x1000` | `0x104d4` NAND | **1** | `0xcd0` | 0 / `0x1000` |
| 13 | `0x10a78` | 13 | `0x200000` | `0x100000` | `0x104d4` NAND | **1** | `0xffcd0` | 0 / `0x1000` |
| 14 | `0x10a88` | 14 | `0x300000` | `0x17400000` | `0x104d4` NAND | **1** | `0x173ffcd0` | 0 / `0x1000` |
| 15 | `0x10a98` | 15 | `0x17700000` | `0x0` | `0x104d4` NAND | **1** | `0xfffffcd0` | `0xffffffde` (-34 ERANGE; zero size) |
| 16 | — | — | — | — | — | — | — | open rc `0xfffffffe` (-2 ENOENT) |

Summary from harness: `opened=16 align_by_id={0:1,1:1,2:4,3:1,4:1,5:1,6:1,
7:1,8:4,9:1,10:1,11:1,12:1,13:1,14:1,15:1} align_gt8_count=0 max_align=4`.
`loader-write-delta=0`, NVMC CONFIG stayed 0.

### Does fix `96110a06` (align > 8) apply to NAND 3/9 or internal 5?

In this stock loader dump (`bd35f61d...`), **no flash area returns alignment
>8**. NAND areas **3 and 9 both return align 1** (static NAND
`flash_parameters` at `0x10c80`: `write_block_size=1, erase_value=0xff`);
internal app primary **5 returns align 1** (static internal params at
`0x10b6c`: `write_block_size=1, erase_value=0xff`); only RAM-flash areas
2/8 return align 4. Therefore the `align > 8` condition associated with
pre-lock serial-upload fix `96110a06` is **not reachable through any of the
16 flash areas** on this stock firmware — not for NAND areas 3/9 and not for
internal area 5 either (both are align 1, max overall alignment is 4). This
is a property of this loader's static `flash_parameters`; a different build
with a different `write_block_size` config could change it, but not this
dump.

## Next offline experiment after `fprotect_area`

Now that the lock call path itself is verified in isolation, the next step is
the pre-lock parser surface:

1. Direct-call `boot_serial_input` (`0x43a8`) with crafted-but-bounded SMP
   frames in its expected RAM buffer (or `boot_serial_enter` `0x50C` →
   `boot_serial_start` `0x4450`), keeping the loader-range watchpoint and NVMC
   logging active so every loader flash write attempt is logged/fails closed.
2. Trace `main` (`0x578`) through `boot_serial_enter` (`0x50C`) → `boot_go`
   (`0x1490`) → `fprotect_area` (`0x7864`) with bounded `cpu.Step`, recording
   SPU writes and any flash writes. Remains offline; no USB/device interaction.
