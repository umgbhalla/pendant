# Offline pre-lock H1/H2 proof: fake flash_map → fake/real flash driver dispatch (Renode, 2026-12-17)

Scope: owner's own unit, stock app-core MCUboot loader `/tmp/stock_loader.bin`
(first `0x14000` of `dumps/flash/app_00000000-00100000.bin`, sha256
`bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`).
**OFFLINE only** — Renode/static analysis, no device, probe, USB, or dump writes.
No existing harness files were modified; all new artifacts have unique H1/H2 names.

> **Important scope caveat (updated continuation note):** an updated static/PCD
> timing analysis of stock B0N shows that in the stock serial-recovery image-3
> flow the uploaded net app does **not** run pre-lock; only fixed stock B0N runs
> during the Secure EXTDOMAIN window, then copies/validates, writes `DONE`, spins,
> and the net app starts later post-lock during app startup. Therefore the
> assumed attacker net-core pre-lock SRAM writer is **not proven** in the stock
> image-3 flow. H1/H2 in this document are proven **target primitives**: once any
> independent pre-lock app-core SRAM-write/control primitive exists (e.g. a B0N
> or MCUboot bug), corrupting the RAM `flash_map` pointer/flash device API gives
> immediate SRAM PC control (H1) or a loader page-4 upload channel (H2). This
> document does **not** claim the full cross-core exploit chain works on device.

## 1. New files and exact commands

| Path | Role |
|---|---|
| `sim/pendant-h1-fakemap.resc` | H1 Renode run: fake `flash_map`/device/API in free SRAM → stock `flash_area_open`/`boot_status_off`/`flash_area_write`/`read`/`erase` dispatch into attacker Thumb stubs in SRAM; bounded-step trace + lock/SPU/loader watchers. |
| `sim/nrf5340_h1fakemap.repl` | Copy of the proven pre-lock platform (Cortex-M33, flash/RAM, mapped FICR/UICR, logging non-destructive NVMC and SPU PythonPeripherals) for H1. |
| `sim/pendant-h2-page4-fakemap.resc` | H2 Renode run: fake area ID 5 aliases image-0 upload to loader page 4 `[0x10000,0x14000)` using **real** internal flash device `0x104AC`; proves open/status-offset/get-sector and write/erase dispatch with translated offset `0x10000`. |
| `sim/nrf5340_h2page4.repl` | Copy of the same platform for H2. |
| `docs/prelock-h1-h2-fakemap-sim.md` | This file (exact layouts, addresses, observed trace, limits, next step). |

Run from `/Users/zeus/hub/pendant`:

```sh
sim/renode --disable-xwt -P -1 sim/pendant-h1-fakemap.resc
sim/renode --disable-xwt -P -1 sim/pendant-h2-page4-fakemap.resc
```

Both exit 0 in ~2 s and print `[WARNING] cpu: H1 ...` / `[WARNING] cpu: H2 ...`
evidence lines. Verified final lines:

```text
H1 ... lock-status fprotect_hits=0 spu_writes=0 loader_writes=0 first=None nvmc_config=0x0
H1 ... H1-FAKEMAP-RESULT=PASS
H2 ... lock-status fprotect_hits=0 spu_writes=0 loader_writes=0 nvmc_config=0x0
H2 ... H2-PAGE4-FAKEMAP-RESULT=PASS
```

## 2. Exact stock structures and offsets (derived from stock disassembly)

Method: `arm-none-eabi-objdump -D -b binary -m arm -M force-thumb` on
`/tmp/stock_loader.bin` at the stock addresses below, cross-checked against the
in-memory objects; stock disassembly wins over NCS headers (notably the stock
flash API has 5 function pointers and no `get_size` slot).

### `struct flash_area` — 16 bytes (record stride 16)

`flash_area_open` at `0x2310`:

```asm
2310: push {r4,r5,r6,lr}
2312: ldr  r3,[pc,#68]   ; literal 0x2358 -> 0x2000211C (RAM global flash_map ptr)
2316: ldr  r4,[r3]       ; r4 = flash_map pointer (NULL -> return -13 at 0x2352)
231a: ldr  r3,[pc,#64]   ; literal 0x235c -> 0x109A4 (table_count word in flash, =16)
231c: ldr  r1,[r3]       ; count = 16
...
232c: ldrb r6,[r2],#16   ; fa_id byte at record +0, r2 advances 16
2330: cmp  r6,r0         ; compare requested u8 id
233a: ldr  r0,[r4,#12]   ; fa_dev at +12
233c: cbnz r0,0x2344     ; NULL dev -> return 0xffffffed (-ENODEV)
2344: bl   0xfc34        ; device_is_ready(fa_dev)
2348: cmp  r0,#0
234a: beq  0x233e        ; not ready -> -ENODEV
234c: movs r0,#0
234e: str  r4,[r5]       ; *fap = matched record pointer
2350: b    0x2328 ... pop
```

| Offset | Size | Field | Stock use |
|---:|---:|---|---|
| `+0` | 1 (+3 pad) | `uint8_t fa_id` | `ldrb` at `0x232c`; upper bytes zero in table |
| `+4` | 4 | `uint32_t fa_off` | device-relative offset; added to area offset in wrappers (`0xcf06/0xcedc/0xcf30`) and `flash_area_get_sector` (`0xb3fa`/`0xb408`) |
| `+8` | 4 | `uint32_t fa_size` | bounds checks in `read`/`write`/`erase` (`0xcefc/0xced2/0xcf26`) and `boot_status_off` (`0xb5c6`) |
| `+12` | 4 | `struct device *fa_dev` | loaded at `0x233a`, passed to `device_is_ready`; then dereferenced by wrappers (`+8` → API pointer) |

There is no label pointer (`CONFIG_FLASH_MAP_LABELS` off); table count is at flash
`0x109A4` = 16 and entries at `0x109A8`.

### `struct device` — 20 bytes in this stock build

The stock loader's device objects are spaced `0x14` bytes apart:
`0x10498` (`nordic_ram-flash-controller@0`), `0x104AC`
(`flash-controller@39000`), `0x104C0` (`spi@a000`), `0x104D4` (`nand_flash@0`).

| Offset | Size | Field | Stock use on this path |
|---:|---:|---|---|
| `+0` | 4 | `const char *name` | not read by `flash_area_open` / `device_is_ready` / flash wrappers (can be 0 in fake) |
| `+4` | 4 | `const void *config` | not read on this path |
| `+8` | 4 | `const struct flash_driver_api *api` | `ldr r0,[fap,#12]; ldr r3,[r0,#8]; ldr r3,[r3,#off]` in every wrapper |
| `+12` | 4 | `struct device_state *state` | `device_is_ready` (`0xfc36`: `ldr r3,[r0,#12]`) |
| `+16` | 4 | `void *data` | not read on this path |

### `struct device_state` and `device_is_ready` (`0xfc34`)

```asm
fc34: cbz  r0,0xfc48        ; NULL dev -> return 0
fc36: ldr  r3,[r0,#12]      ; r3 = dev->state
fc38: ldrb r0,[r3,#1]       ; byte 1: initialized bitfield
fc3a: ands r0,r0,#1         ; require bit0 == 1
fc3e: ittt ne
fc40: ldrbne r0,[r3,#0]     ; byte 0: init_res
fc42: clzne r0,r0           ; clz(init_res)
fc46: lsrne r0,r0,#5        ; 1 iff init_res == 0 else 0
fc48: bx   lr
```

`device_is_ready(dev)` returns 1 iff `dev != NULL`, `state != NULL`,
`state[1] & 1 == 1`, and `state[0] == 0`. Only these two state bytes matter; the
state pointer just needs to be mapped. A fake two-byte state at `0x2004C060`
with word `0x00000100` (byte0=`0x00`, byte1=`0x01`) passes without any other
device fields being valid. Negative test in the harness: setting that word to 0
returns `-ENODEV` (`0xffffffed`) from `flash_area_open(5)`, leaves `*fap`
untouched, and never reaches any payload (31 instructions, zero payload hits).

### `struct flash_driver_api` — stock 5-pointer layout

Stock internal flash device at `0x104AC`: `api = 0x10B58`, words at `0x10B58`:
`0x0000d581, 0x00006975, 0x00006911, 0x000068e1, 0x000068d1` (Thumb pointers, bit0=1).
RAM flash device `0x10498`: `api=0x10B44`; NAND `0x104D4`: `api=0x10C88`
(`0xf733,0xf71d,0x96bd,0xf70d,0xf713`). The stock layout is:

| API offset | Function | Stock indirect call site |
|---:|---|---|
| `+0` | `read` | `flash_area_read` `0xcec8`: `0xceda ldr r0,[fap,#12]; 0xcedc ldr r4,[fap,#4]; 0xcee0 ldr r4,[dev,#8]; 0xcee2 ldr r4,[api,#0]; 0xcee4 mov ip,r4; 0xcee8 bx ip` |
| `+4` | `write` | `flash_area_write` `0xcef2`: `0xcf04 ldr r0,[fap,#12]; 0xcf08 ldr r4,[dev,#8]; 0xcf0c ldr r4,[api,#4]; 0xcf12 bx ip` |
| `+8` | `erase` | `flash_area_erase` `0xcf1c`: `0xcf2e ldr r0,[fap,#12]; 0xcf34 ldr r3,[dev,#8]; 0xcf38 ldr r3,[api,#8]; 0xcf3a bx r3` |
| `+12` | `get_parameters` | `flash_area_align` `0xcf44`: `0xcf46 ldr r0,[fap,#12]; 0xcf48 ldr r3,[dev,#8]; 0xcf4a ldr r3,[api,#12]; 0xcf4c blx r3`; then `0xcf4e ldr r0,[r0,#0]` returns `write_block_size` from returned `struct flash_parameters *`. Also helper `0xcf52` calls `api+12` and reads byte `[r0,#4]`. |
| `+16` | `page_layout` | `flash_area_get_sector` `0xb3ec` → `0xd60a` → `0xd5a8`: `0xd5b0 ldr r2,[dev,#8]; 0xd5b8 ldr r3,[api,#16]; 0xd5be blx r3` with `(dev, &layout_ptr, &layout_count)`; the real stub at `0x68d0` returns layout pointer `0x2000638c` and count 1. |

Note: the local NCS v3.4.0 header lists an extra `get_size` pointer before
`page_layout`; the **stock** binary does not use that layout — its 5th pointer at
`+16` is a `page_layout`-signature stub (`0x68d0` writes `*r1=layout`,
`*r2=1`), and real `flash_parameters` at `0x10B6C` has `write_block_size=1`
(confirmed in H2: align=1, status offset `0x3CD0`). Stock internal-flash
`page_layout` table `0x2000638C` is populated by init function `0x68E8` with
`{pages_count=0x100, pages_size=0x1000}` (256 × 4 KiB = 1 MiB).

### Exact serial-recovery upload relation (`bs_upload`, `0x3BCC`)

Stock `bs_upload` first-frame path (`off == 0`), disassembled:

```asm
3cc0: ldr.w r0,[sl]                 ; decoded image index
3cc4: bl    0x768                    ; flash_area_id_from_direct_image(0 -> 5)
3ccc: bl    0x2310                   ; flash_area_open(id, &fap)
...
3cd4: ldr  r3,[r6]                   ; decoded offset; 0 means first frame
3cd8: cmp  r3,#0
3cda: bne  0x3d84
3cdc: ldr.w r9,[sp,#32]              ; fap local
3ce2: mov  r0,r9
3ce4: ldr.w r6,[r9,#8]               ; fa_size
3ce8: bl   0xb5ba                    ; boot_status_off(fap)
3cec: ldr  r2,=...                   ; &status_sector
3cf0: mov  r0,r9
3cf2: bl   0xb3ec                    ; flash_area_get_sector(fap, status_off, &status_sector)
...
3d1e: bl   0x3b68                    ; erase_range(...) -> flash_area_erase
3d78/3dc4/3e64: bl 0xcef2            ; flash_area_write
```

`boot_status_off` (`0xb5ba`) immediately calls `flash_area_align` (`0xb5be bl
0xcf44`), which does the first indirect `blx r3` through `api+12`
(`get_parameters`). This occurs **before** `fprotect_area` (`0x7864`) is ever
reachable in `main` (only after successful `boot_go` at `0x666`/`0x698`).
Thus the H1 hijack PC is completely controllable from `fa_dev` at the very
first flash operation after `flash_area_open` on any serial-recovery upload
frame (image 0 → direct table `0x10EDF = {5,5,3,2,9}`).

Direct-call relation used in the harness: because the full USB CDC/zcbor
frame path is not modelled, the scripts directly call the same stock functions
with the same register/struct state `bs_upload` would have after open:
`flash_area_open(5, &fap)` at `0x2310`, then `boot_status_off(fap)` at `0xb5ba`
(the exact `0x3ce8` call; internally `flash_area_align` at `0xcf44` and
`blx [api+12]`), plus direct `flash_area_write/read/erase` wrappers to prove
all API slots. `fap`'s real slot in `bs_upload` is its stack local `[sp+32]`;
the harness uses scratch `0x2004C0F0` and passes the returned record pointer.

## 3. H1 fake-object layout and verified trace

Free SRAM chosen above loader BSS (`0x200024D0–0x2004BF20`) and well below
initial MSP/stack (`0x2004F860`): `0x2004C000+`.

| Address | Object / contents |
|---|---|
| `0x2004C000` | Fake `flash_area` record 0: `+0 u32 5` (`fa_id=5`), `+4 0x14000`, `+8 0xEC000`, `+12 0x2004C040` |
| `0x2004C040` | Fake `struct device` (20 B): `+0 0`, `+4 0`, `+8 0x2004C080` (api), `+12 0x2004C060` (state), `+16 0` |
| `0x2004C060` | Fake `device_state`: word `0x00000100` → byte0 `init_res=0`, byte1 `initialized=1` |
| `0x2004C080` | Fake `flash_driver_api`: `+0 read=0x2004C141`, `+4 write=0x2004C181`, `+8 erase=0x2004C1C1`, `+12 get_parameters=0x2004C101`, `+16 page_layout=0x2004C141` (all odd Thumb pointers) |
| `0x2004C0C0` | Fake `flash_parameters`: `+0 write_block_size=1`, `+4 0` |
| `0x2004C0D0/D4/D8/DC` | Marker words written by stubs (`0x42` read, `0x43` write, `0x44` erase, `0x45` get_parameters) |
| `0x2004C0F0` | Scratch `fap` out-pointer slot |
| `0x2004C100` | get_parameters stub (`api+12`) |
| `0x2004C140` | read stub (`api+0`) |
| `0x2004C180` | write stub (`api+4`) |
| `0x2004C1C0` | erase stub (`api+8`) |
| `0x2007FF00` | Sentinel `B .` loop (`0xBF00E7FE`) for return capture |
| `0x2000211C` | Hijacked global `flash_map` pointer → `0x2004C000` |

Each 20-byte Thumb stub assembled with `arm-none-eabi-as`:
`ldr r1,=marker; ldr r0,=0x2004C0C0; movs r3,#marker_val; str r3,[r1]; bx lr; .word marker; .word 0x2004C0C0`
(words `[0x48034902, 0x600b23xx, 0x00004770, marker_addr, 0x2004C0C0]`).
The get_parameters stub returns `r0=0x2004C0C0` so `flash_area_align` reads
`write_block_size=1`; the other stubs' return values are not used because their
wrappers tail-return.

### Observed H1 output (abridged exact lines)

```text
H1 pre-hijack flash_map_ptr=0x0L table_count=16
H1 post-hijack flash_map_ptr=0x2004c000L expected=0x2004c000 table_count=16
H1 fake area5 record: id=5 off=0x14000L size=0xec000L dev=0x2004c040L
H1 fake device: api=0x2004c080L state=0x2004c060L state_word=0x100L ready_check state[1]&1=1 state[0]=0
H1 fake api: read=0x2004c141L write=0x2004c181L erase=0x2004c1c1L get_parameters=0x2004c101L page_layout=0x2004c141L
H1 test0-negative-open steps=31 sentinel-hit=True r0=0xffffffedL ... payload_hit_delta=0
H1 test1-flash_area_open(5) steps=32 sentinel-hit=True r0=0x0 sp=0x2004f860 lr=0x2349 pc=0x2007ff00
H1 test1 result r0=0x0 expected=0 fap_out=0x2004c000L expected_fap=0x2004c000
H1 test2-boot_status_off steps=20 sentinel-hit=True r0=0xebcd0 sp=0x2004f860 lr=0xcf4f pc=0x2007ff00
H1 test2-boot_status_off first10pcs=0xb5ba,0xb5bc,0xb5be,0xcf44,0xcf46,0xcf48,0xcf4a,0xcf4c,0x2004c100,0x2004c102
H1 test2 result r0=0xebcd0 expected_status_off=0xebcd0 match=True get_params_payload_hits=1 marker_get_params=0x45L
H1 test3 result sentinel-hit=True write_payload_hits=1 marker_write=0x43L
H1 test4 result sentinel-hit=True read_payload_hits=1 marker_read=0x42L
H1 test5 result sentinel-hit=True erase_payload_hits=1 marker_erase=0x44L
H1 payload-hit get_parameters/api+12 0x2004c100 lr=0xcf4f sp=0x2004f850 r0=0x2004c040 r1=0x10 r2=0x2004c010 r3=0x2004c101
H1 payload-hit write/api+4 0x2004c180 lr=0x2007ff01 sp=0x2004f860 r0=0x2004c040 r1=0x14000 r2=0x2004c0f8 r3=0x4
H1 payload-hit read/api+0 0x2004c140 lr=0x2007ff01 sp=0x2004f860 r0=0x2004c040 r1=0x14000 r2=0x2004c0f8 r3=0x4
H1 payload-hit erase/api+8 0x2004c1c0 lr=0x2007ff01 sp=0x2004f860 r0=0x2004c040 r1=0x14000 r2=0x4 r3=0x2004c1c1
H1 lock-status fprotect_hits=0 spu_writes=0 loader_writes=0 first=None nvmc_config=0x0
H1 summary open_fap=0x2004c000L markers=0x42L/0x43L/0x44L/0x45L slots=['get_parameters/api+12', 'write/api+4', 'read/api+0', 'erase/api+8']
H1 H1-FAKEMAP-RESULT=PASS
```

This demonstrates: `flash_area_open(5)` on the fake map succeeds only with the
`device_is_ready` state bytes set; `boot_status_off` → `flash_area_align` →
`blx r3` enters attacker Thumb code at `0x2004C100` with `LR=0xCF4F`
(return from `0xCF4C`), writes marker `0x45`, returns fake params, and
`boot_status_off` computes `0xEC000-0x30-0x300*1 = 0xEBCD0`; all four flash
API function-pointer slots dispatch to the corresponding SRAM stubs; **zero**
`fprotect_area` hits, **zero** SPU writes, **zero** loader writes and NVMC
CONFIG stays 0.

## 4. H2 fake-map page-4 alias (real internal flash device)

Fake map record at `0x2004C000`: `fa_id=5`, `fa_off=0x10000`, `fa_size=0x4000`,
`fa_dev=0x104AC` (real internal flash `flash-controller@39000` object).
Fresh direct-call RAM state that stock init would set is seeded in emulator:
device state bytes at `0x200022D6` = `{init_res=0, initialized=1}` (word
`0x01000100` at `0x200022D4` readies both ram/int device states), and stock
`page_layout` table at `0x2000638C` = `{count=0x100, size=0x1000}`. Global
`[0x2000211C] = 0x2004C000`. No flash content is mutated; real driver entry is
intercepted before its mutex/busy-wait.

Observed H2 key lines:

```text
H2 fake area5: id=5 fa_off=0x10000L fa_size=0x4000L fa_dev=0x104acL (real internal flash dev)
H2 real int api[+0..+16]=0xd581L 0x6975L 0x6911L 0x68e1L 0x68d1L
H2 page4-hook-check curve-op-ptrs@0x10850/54/58=0xbcf5L/0xbe47L/0x156dL
H2 T1 result open_r0=0x0 fap_out=0x2004c000L expected_fap=0x2004c000
H2 T2 result status_off=0x3cd0 expected_0x3cd0=True in_area_bounds=True
H2 T3 result r0=0x0 sector_rel_off=0x3000L sector_size=0x1000L expected_rel_off=0x3000 size=0x1000 abs_range=0x13000L..0x14000L
H2 T4 intercept real-write r0=0x104ac translated_off_r1=0x10000 expected_0x10000=True src_r2=0x2004c0c0 len_r3=0x4
H2 T5 intercept real-erase r0=0x104ac translated_off_r1=0x10000 expected_0x10000=True len_r2=0x4000 expected_0x4000=True
H2 lock-status fprotect_hits=0 spu_writes=0 loader_writes=0 nvmc_config=0x0
H2 page4-context before-exit curve-ops=0xbcf5L/0xbe47L/0x156dL
H2 H2-PAGE4-FAKEMAP-RESULT=PASS
```

Static/observed chain: `flash_area_open(5)` → `device_is_ready(0x104AC)` true;
`boot_status_off` → real `get_parameters` (`0x68E0`) returns `0x10B6C`
(`write_block_size=1`) → status offset `0x3CD0`; `flash_area_get_sector`
→ real `page_layout` (`0x68D0`) returns `{0x100,0x1000}` → relative trailer
sector `{offset=0x3000, size=0x1000}` (absolute `0x13000–0x13FFF`, inside loader
page 4). `flash_area_write(fap, off, src, len)` bounds pass (`off+len <=
0x4000`) translates to real internal flash write entry `0x6974` with
`r1=0x10000+off`; `flash_area_erase(fap, 0, 0x4000)` translates to real erase
entry `0x6910` with `r1=0x10000, r2=0x4000`. Thus an actual serial image-0
upload targeting fake area 5 would be restricted by the wrapper to
`[0x10000,0x14000)` (loader page 4), leaving pages 0–3 intact, and page-4
TinyCrypt op pointers read at `0x10850/54/58` remain `0xBCF5/0xBE47/0x156D`
before reset.

## 5. Limits, stubs, and what is NOT proven here

- **SRAM write source is unproven (caveat above).** The harness writes fake
  structures via `sysbus.WriteDoubleWord` in Python to model a hypothetical
  pre-lock net-core/MCUboot SRAM-write primitive; it does not model or prove
  the PCD/EXTDOMAIN net-core write itself, and updated B0N timing says the
  image-3 net app does not run pre-lock.
- **No full USB/serial frame or zcbor decode**: the harness direct-calls
  `flash_area_open(5)`, `boot_status_off`, `flash_area_get_sector`,
  `flash_area_write/read/erase` with the exact stock states, rather than
  feeding a CBOR SMP frame through `boot_serial_input`/`bs_upload`. Mapping to
  `bs_upload` is by stock disassembly at `0x3cc0–0x3cf2`, `0x3d1e`, `0x3d78`,
  `0x3dc4`, `0x3e00`, `0x3e64`.
- **Direct-call skips startup**: stock `.data`/BSS init and Zephyr init are not
  run; script seeds `flash_map` pointer, device ready state bytes, and H2
  `page_layout` table manually with the post-init values.
- **SPU is logging-only, not enforcing**: "no lock" evidence is zero CPU
  writes to SPU range `0x50003000–0x50003BFF`, zero PC hits at `fprotect_area`
  `0x7864`, zero loader-range writes, NVMC CONFIG 0. Real SPU write-deny/self-
  erase behavior is not modelled.
- **NVMC is non-destructive/logging only** (from platform): READY/READYNEXT
  forced 1, CONFIG/commands logged, no real flash program/erase timing.
- **H2 driver call is intercepted at entry** (`0x6974` write, `0x6910` erase)
  before mutex/busy-wait; the emulator flash page 4 is not actually rewritten
  and reset + `uECC_verify` TinyCrypt op-pointer hook execution is not run.
  H2 proves the upload **destination/alias primitive** and static page-4 hook
  context, not a full page-4 payload boot.
- H1 stub execution proves Thumb PC control from SRAM via `api+12/0/4/8`
  dispatch; no loader-write payload/NVMC sequence is executed (intentionally,
  offline safe model).
- Stock dump/FICR/UICR are private; never publish dumps. All emulator writes
  are RAM/emulator-memory only; dump files unchanged.

## 6. Next steps

1. **Full serial-recovery frame path (H1):** extend a copy of the harness to
   craft a minimal CBOR SMP upload frame and call `boot_serial_input` (`0x43A8`)
   / `bs_upload` (`0x3BCC`) with the fake map installed, confirming the same
   payload hit occurs from an actual decoded image-0 chunk without direct-calling
   wrappers. Keep bounded steps and lock watchers.
2. **H2 complete page-4 channel:** allow the real internal flash write driver to
   run in a disposable emulator copy (or model page-4 store), upload a crafted
   16 KiB page-4 image with only TinyCrypt `double_jacobian`/`x_side`/`mmod_fast`
   pointer(s) redirected to page-4 padding shellcode, reset/reload pages 0–3,
   run validation path to observe PC in page-4 padding before `fprotect_area`
   while preserving all required page-4 bytes (TinyCrypt struct/SPKI/etc.).
3. **Source primitive (blocked in image-3 flow):** independently find/verify a
   pre-lock app-core SRAM write or control-flow primitive (e.g. B0N bug,
   MCUboot parser/state corruption, retained state); only then compose with
   this proven fake-map/device dispatch target. Do not load loader-writing
   payloads on hardware without verified recovery.
