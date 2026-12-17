# Pre-lock MCUboot writable-RAM targets (static map + Renode plan)

Date: 2026-12-17. Scope: offline static analysis of `/tmp/stock_loader.bin`
(= `dumps/flash/app_00000000-00100000.bin[0:0x14000]`, sha256
`bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`).
No device access, flashing, install, or hardware reset was performed.

Threat assumption: an external bus master (e.g. the net-core app after the
image-3 PCD path sets Secure `EXT_DOMAIN` at `0x50003440`) can write
app-core SRAM while MCUboot runs before `fprotect_area`.

## 1. Memory-map facts used below

| Item | Address / value | Evidence |
|---|---|---|
| `.data` source -> RAM | flash `0x11984` -> `0x20002000`, len `0x4cc` | startup copy (`0xaba0`); word at flash `0x11AA0` -> RAM `0x2000211C` |
| `.bss` zero | `0x200024D0..0x2004BF20` | zero loop at `0x9CD0` (`0xFC4A` is memset) |
| Static stacks/data after `.bss` | `0x2004BF20` -> `0x200502E0` max observed literal (`0x200020E4 = 0x200502E0`) | `0x35D4`, `0x4DB0`, `0x4830`, `0x9D5C`, `0x9D0E`, `0x9E28`, `0xB048`, data init `0x11A48/0x11A68` |
| Free app-core SRAM | `0x200502E0..0x2007FFFF` (e.g. payload at `0x20060000`) | no loader reference above `0x200502E0`; 512 KiB SRAM ends `0x20080000` |
| VTOR | set to `0` (SCB `0xE000ED00 + 8`) | `0x49F0..0x49F6` in startup |
| MPU_CTRL | cleared to `0` | reset `0x47EE` loads `=0xE000ED94` (literal at `0x4828`), `0x47F0` stores `0` |
| Later MPU enable | none found | raw `0xE000ED94` occurs once; no MPU RNR/RBAR/RASR literals; SCB xrefs write only VTOR/CPACR/SHCSR/fault regs |
| `_sw_isr_table` | flash `0x104E8` (read-only for SRAM primitive) | `_isr_wrapper` `0x4B10`: literal `0x4B30 = 0x104E8`, `ldmia {r0,r3}`, `blx r3` |
| `fprotect_area` / `pcd_lock_ram` | `0x7864` / `0x7A50`; called from `main` `0x698` / `0x6AA` after `boot_go` | recovery path `main 0x660 -> boot_serial_enter 0x50C` never returns; lock calls skipped |

`fprotect_area(0,0x14000)` at `0x7864` writes `0x115` to
`0x50003600+4*page` only on the normal-boot path; `pcd_lock_ram 0x7A50`
writes `0x104` to `0x50003700` (RAMREGION[0]) only after `fprotect_area`.
No code writes SPU RAMREGION[1..]; the prior reset-default evidence gives
`0x17` (secure RWX, unlocked) for app-core SRAM above `0x20002000`.

## 2. Writable function pointers / callback / control state

### 2.1 Static `k_timer_area` (2 objects, each `0x38` bytes)

Confirmed `struct k_timer` layout from `z_timer_expiration_handler 0xAE54`,
`z_add_timeout 0xAC60`, `k_timer_start 0xAF38`, `k_timer_stop 0x10278`:

```
+0x00 timeout.node.next      +0x18 wait_q.head      +0x28 period(8)
+0x04 timeout.node.prev      +0x1c wait_q.tail      +0x30 status
+0x08 timeout.fn             +0x20 expiry_fn        +0x34 user_data
+0x0c..0x17 (pad/dticks 64)  +0x24 stop_fn
```

| Object | Base | timeout.fn (+8) | wait_q (+0x18) | expiry_fn (+0x20) | stop_fn (+0x24) |
|---|---:|---:|---:|---:|---:|
| `backoff_timer` (clock calibration) | `0x200022E0` | `0x200022E8 = 0xAE55` | `0x200022F8/F8` | `0x20002300 = 0xD555` | `0x20002304 = 0` |
| `network_core_finished_check_timer` | `0x20002318` | `0x20002320 = 0xAE55` | `0x20002330/30` | **`0x20002338 = 0x000078D9`** | `0x2000233C = 0` |

Evidence: `.data` init at flash `0x11CBC` -> RAM `0x20002338` = `0x000078D9`;
`0x11C84` -> `0x20002300` = `0x0000D555`; `0x11CA4`/`0x11C6C` -> `0xAE55`;
`0x11CB4/8` -> `0x20002330` self-pair. Timer address literals:
`0x7A0C` loads literal `0x20002318` for `k_timer_start`; `0x78E0` loads
`0x20002318` for `k_timer_stop`; backoff timer refs at `0x6692` (start) and
`0x6718` (stop).

Call sites:
- timeout dispatcher (`0xAD4C`): `0xADBE ldr r3,[r0,#8]; 0xADC0 blx r3`
  invokes `timeout.fn` (set to `0xAE55` by `z_add_timeout`).
- `z_timer_expiration_handler 0xAE54`: periodic re-add via `0xAC60`, status++
  `[r4,#0x30]`, then `0xAEDE/AEEC ldr r3,[r4,#0x20]` and
  **`0xAEEE blx r3`** calls `expiry_fn(timer)` with `r0 = 0x20002318`.
- `k_timer_stop 0x10278`: `0x10282 ldr r3,[r4,#0x24]`; **`0x10288 blx r3`**
  calls `stop_fn` (original handler calls stop only if PCD status != COPY).

`k_timer_start 0xAF38` writes period `[r5,#0x28]` (`0xAF94`) and status
`[r5,#0x30]=0` (`0xAF98`), then calls `z_add_timeout 0xAC60` which writes
`timeout.fn=0xAE55` at `+8` (`0xAC74`). It does **not** touch `expiry_fn (+0x20)`
or `stop_fn (+0x24)`.

### 2.2 Serial recovery globals (writable `.bss` pointers/state)

| Global | Address | Value / role | Indirect call evidence |
|---|---:|---|---|
| `flash_map` | `0x2000211C` | init `0x109A8` (flash table); read at `0x2312..0x2316` | `flash_area_open 0x2310` |
| `bs_hdr` | `0x2000580C` | stored from input buffer at `0x43C6`; loaded at `0x3A04` | used as write target in `boot_serial_output` |
| `boot_uf` | `0x20005810` | `boot_uart_funcs*`, init `0x10778`; stored at `0x446A` | `boot_serial_output 0x39E4`: `0x3AC0` loads global, `0x3AE4 ldr r3,[r3,#4]`, **`0x3AEA/0x3B02/0x3B0E blx r3`** (`write`) |
| `cbor_state[2]` | `0x200057C4` | global encoder `zcbor_state_t`; `reset_cbor_state 0x4384` | `payload_mut/end` pointers; `boot_serial_output 0x3A08` reads `[0x200057C4]` |
| `bs_obuf` | `0x20006842` | response buffer base | loaded at `0x3B20` |
| `in_buf` | `0x200079EC` | serial RX buffer; `0x4466 r7=0x200079EC` | read callback target |
| `dec_buf` | `0x200069ED` | decoded packet buffer (passed to `boot_serial_input` at `0x4514`) | stack zsd decoders parse this |
| `bs_entry` | `0x200069EA` | bool written at `0x4460` | control flag |
| `bs_upload` static state | `0x200057AC img_size`, `0x200057B0 not_yet_erased`, `0x200057B4 status_sector[2]`, `0x200057BC curr_off`, `0x200057C0 img_num` | globals at `0x3C9C..0x3E14` | controls offset/erase/write checks |
| `cdc_acm_uart0` device ptr | `0x200057A8` | init 0x395C..0x3960 stores device `0x10484` (name `0x113C6`) | serial adapter `0x388E..0x3896` loads `dev->api[1]` and **`0x3896 blx r3`** (`write`); poll/irq `0x37D8` **`blx r3` at `0x37E4/0x3804/0x3854`** through `dev->api` |
| serial adapter ring/list state | `0x20005350`, `0x20005358`, `0x20005360` | queue head/tail/count used in `0x38A0` read path | data-only (no function ptr) |
| `boot_uart_funcs` read ptr | flash table `0x10778` -> read `0x38A1`, write `0xD145` | cached in register `r6` in `boot_serial_start 0x4450` | **`0x44CA blx r3`** (`r6->read`); register copy not replaceable by RAM write, but global `boot_uf` is used by output |

Note `zcbor_state_t zsd[4]` in `bs_upload` (`0x3BCC`, frame 0x154), `bs_list`,
`bs_set` are stack-local, not fixed SRAM globals. The global encoder
`cbor_state` has only data pointers, no callback function pointer.

Other boot-populated RAM function-pointer table: `0x2000228C` gets five words
from flash `0x10AC4` = `{0x3719,0x35E9,0x363D,0x36B1,0x4EC5}` via
`0x37AC -> 0xB1D4` (init entry `0xDAB6`), with matching object list at
`0x20002278` from `0x10AB0`; indirect dispatch at `0xB31A`, `0xB32E`,
`0xB342`, `0xB34C`, `0xB35C`. It is a boot-time status/log helper table, not
used by the serial PCD/upload path.

### 2.3 Kernel scheduler/workqueue state (pre-lock)

| Object | Address | Evidence / indirect path |
|---|---:|---|
| `_kernel` | `0x2000651C` | PendSV `0x48F8`: `0x48FA ldr r2,[r1,#8]` (current), `0x491A ldr r2,[r1,#20]` (next), `0x491C str r2,[r1,#8]`; literal at `0x4920+` etc. Fields: current ptr `0x20006524`, next ptr `0x20006530`; overlapping fake thread pointers can steer PSP/register restore on next PendSV |
| timeout list sentinel | `0x20002268` (head/tail self-pair) | `.data` init words `0x20002268/0x20002268`; timeout processing `0xAD4C` loads literal `0x20002268` at `0xAD60`, walks nodes, calls `[node+8]` at `0xADC0` |
| timeout tick state | `0x20006550`, `0x20002708` | literals at `0xAE18`, `0xAE1C` used by `0xAD4C` |
| main thread | `0x20002680`; stack `0x2004D060..0x2004F860` (0x2800) | `0x9E20=0x20002680`, name `0x11943` "main" (`0x9E24`), stack `0x9E28=0x2004D060`; set up at `0x9EAC -> 0x4A24` |
| `sysworkq` work-queue/thread | `0x20002710`; stack `0x2004F860..0x2004FC60` (0x400) | init `0xB01C`: literal `0xB044=0x11976` "sysworkq", `0xB048=0x2004F860`, `0xB04C=0x20002710`, calls `0xA484` |
| `usbworkq` work-queue/thread | `0x200024D0`; stack `0x2004BF20..0x2004C320` (0x400) | init `0x35A8`: `0x35D0=0x200024D0`, `0x35D4=0x2004BF20`, `0x35D8=0x113D4` "usbworkq", calls `0xA484`, `0xFCF2` |
| `usbd_workq` work-queue/thread | `0x20002560`; stack `0x2004C320..0x2004C720` (0x400) | init `0x4D44`: `0x4DB0=0x2004C320`, `0x4DB4=0x20002560`, `0x4DB8=0x11603` "usbd_workq", calls `0xA484`, `0xFCF2` |
| **work handler call site** | generic `struct k_work.handler` at `+4` | workqueue thread `0xA298`: `0xA306 ldr r3,[r5,#4]`, `0xA310 r0=r5`, **`0xA312 blx r3`**; queue pending list at work_q `+0x70` (`0xA2BA ldr r5,[r4,#0x70]`) |

No statically initialised `k_work` handler pointer is present in the `.data`
init region outside the two `k_timer` objects above (all odd code words in
`.data` 0x11984..0x11E50 were accounted for by the timer fields, UART/LED
helper tables, and function-returning stubs). USB/CDC work items are
runtime-initialised in `.bss`/driver data and were not individually named.

### 2.4 Boot/validation/PCD data control state (non-pointer)

- `boot_data` (loader state) `0x20004BA4`, size `0xBC`: `boot_go 0x1490`
  zeroes it via literal `0x14AC=0x20004BA4`, then `context_boot_go 0xD64`
  fills it. Pointers inside include flash-area pointers/sector arrays used
  during validation/copy; overwrite could alter validation/copy state but no
  simple function-pointer call.
- PCD shared command block `0x20000000`: `{magic +0, data +4, len +8,
  offset +0xc}`. Stock writes from `0x78F8` at `0x7918..0x791E`
  (`magic COPY=0xB5B4B3B6`, `src`, `len`, `offset=0x8800`). `pcd_cmd_p`
  source global was constant-folded to `0x20000000`; `pcd_fw_copy_status_get
  0x78A0` reads magic at `0x20000000`.
- `SPU EXT_DOMAIN` `0x50003440` = `0x10` written by `0x79F4` / `0x7A3A`
  (PCD path). `PCD_CMD` offset/len/magic are writable control state.
- Flash/hook function tables in flash (`_sw_isr_table 0x104E8`, flash map
  table `0x109A8`, device API tables `0x10B58` etc, TinyCrypt curve object
  `0x107AC`) are **not** writable by an SRAM-only primitive except via the
  `flash_map` pointer indirection in §4.

## 3. Best minimal target: `network_core_finished_check_timer.expiry_fn`

Exact trigger sequence in stock serial recovery, image 3 upload:

1. `bs_upload 0x3BCC`: final chunk reaches `curr_off == img_size`; at
   `0x3E0A..0x3E14` calls hook with `r0 = img_num`:
   `0x3E14 bl 0xDA96`.
2. Hook `0xDA96`: `cmp r0,#3`; `mov r0,#0`; `bne`; `0xDA9E b.w 0x7BA0`.
3. `network_core_update 0x7BA0`: `device_is_ready(0x10498)`; reads staged
   image from RAM flash simulator (`0x68C0` returns base, size `0x40000` in
   `[sp+4]`); checks `*(u32*)hdr == 0x96F3B83D`, reset vector `> 0x1000000`;
   with `r4==0` calls `0x7BD4 bl 0x79EC` (`pcd_network_core_update_initiate`).
4. `0x79EC`: `0x79F4 str 0x10,[0x50003440]` (EXT_DOMAIN secure); `0x79FE
   bl 0x78F8` writes PCD command at `0x20000000` and boots net core with
   `wait=false`; then `0x7A06 r2=0x8000, r3=0`, `0x7A0C r0=0x20002318`,
   `0x7A0E strd r2,r3,[sp]`, **`0x7A12 bl 0xAF38`** (`k_timer_start(timer,
   1s, 1s)`, 32768 ticks = 1s at 32768 Hz); `0x7A16 r0=0xF4240`,
   `0x7A18 bl 0xFC2A` (`k_busy_wait(1 s)`); returns.
5. `bs_upload` returns to `boot_serial_output 0x39E4` at `0x3C8C`, then
   serial loop `0x4450` waits for more frames; timer remains periodic.

Why `expiry_fn` is the strongest single-word target:
- One 32-bit overwrite: write `0x20002338 = payload_addr | 1` (Thumb bit set).
- Plant small payload at `0x20060000` (or any address >= `0x200502E0`, e.g.
  marker payload below). No fake struct/table required.
- `expiry_fn` is not rewritten by `k_timer_start`; overwrite is order-independent
  relative to arming.
- Trigger is built into the stock image-3 PCD path; no additional host frame is
  required. If the first 1 s expiry happens before the write, the original
  handler `0x78D8` returns when `pcd_fw_copy_status_get()==0` (COPY), and the
  periodic timer re-arms itself for the next 1 s; if the net image writes
  DONE/FAIL, attacker can leave magic `COPY` (0) in `0x20000000` or overwrite
  `expiry_fn` before that.
- On expiry: timeout processing `0xAD4C` -> `0xADC0 blx r3` -> `0xAE55
  z_timer_expiration_handler` -> periodic re-add -> `0xAEEE blx r3` with
  `r0=0x20002318` -> payload in Handler mode, privileged, MSP valid
  (`0x2004F...`), interrupts enabled. SPU RAMREGION[1..] default `0x17`
  allows execute; MPU_CTRL=0.

Example 20-byte Thumb payload at `0x20060000` (writes marker `0xC0DE1234`
to `0x20060014`, then returns cleanly via `bx lr` so the kernel path
continues without fault):

```
0x20060000: 4802 4903 6001 4770 bf00 bf00 20060014 c0de1234
```
(as 4-byte words: `0x49034802`, `0x47706001`, `0xBF00BF00`, `0x20060014`,
`0xC0DE1234`; call address = `0x20060001`.)

Prerequisites/gotchas: payload executes in ISR context with the timer
spinlock released (handler unlocks before `blx`). Returning normally is safe
(the timer's wait queue is the empty self-pair at `0x20002330`). A payload
that rewrites loader flash should disable interrupts/mask faults and execute
from SRAM while erasing pages; `fprotect_area` has not run in recovery.

## 4. `flash_map` pointer redirect (`0x2000211C`) analysis

`flash_area_open 0x2310`:

```
0x2312 ldr r3,=0x2000211C ; 0x2316 ldr r4,[r3]      ; flash_map
0x2318 cbz r4 -> -EACCES (mvn #12)
0x231A ldr r3,=0x109A4 ; 0x231C ldr r1,[r3]         ; count = 16 (flash)
0x232A r2=r4 ; 0x232C ldrb r6,[r2],#16              ; 16-byte stride
0x2330 cmp r6,r0 (requested id)
0x233A ldr r0,[r4,#12] ; cbz -> -ENODEV (mvn #18)
0x2344 bl 0xFC34 (device_is_ready)
0x2348 beq -> -ENODEV
0x234C movs r0,#0 ; 0x234E str r4,[r5,#0]           ; *fap = &entry
```

- Fake directory **can** be in SRAM. Only entries up to the first matching
  `fa_id` are read; placing `fa_id=5` in entry 0 gives a 16-byte fake
  `struct flash_area` (count still 16 from flash, loop returns on first match).
- `device_is_ready 0xFC34` validation: `dev != 0`, `state = [dev+12]`,
  `[state+1] & 1` must be set (`initialized`), `[state+0] == 0`
  (`init_res`). Real internal flash device **`0x104AC`** (`flash-controller@39000`,
  state `0x200022D6`) passes after stock device init. A fake device in SRAM
  can also pass if its `state` bytes are `{0,1}`.
- Real table entry 5 is `{id=5, off=0x14000, size=0xEC000, dev=0x104AC}`
  (entry 1 is loader `[0,0x14000)`). `flash_area_id_from_direct_image(0 or 1)`
  table at `0x10EDF = {5,5,3,2,9}` returns **5**; so image 0/1 uploads open
  fake entry 5.
- With fake `{id=5, fa_off=0, fa_size=0xEC000, fa_dev=0x104AC}`, bs_upload
  `off=0` calls `boot_status_off 0xB5BA` (`fa_size - (0x300*align+0x30)`),
  `flash_area_get_sector 0xB3EC` (checks `off < fa_size`, queries real page
  info at `fa_off+off`), then progressive `erase_range 0x3B68` ->
  `flash_area_erase 0xCF1C` and writes via `flash_area_write 0xCEF2`.
  Wrappers bound-check against the **fake** `fa_size` and then dispatch to
  `dev->api->erase/write` with `addr = fa_off + off` (`0xCF3A`/`0xCF12`
  `bx`/`blx`), so the real NVMC writes/erases loader offsets.
- However **loader execution does not survive full replacement**: MCUboot is
  XIP from `0x0..0x13FFF`. Progressive erase erases a 4 KiB page before
  writing its replacement. Active code pages fail as soon as erased: page 3
  contains `bs_upload`/`erase_range` (`0x3BCC/0x3B68`), page 4 contains
  `boot_serial_input/start` (`0x43A8/0x4450`), page 12 contains the
  `flash_area_*` wrappers (`0xCEC8..0xCF52`), and page 0 holds VTOR=0 vector
  table plus startup (`0x47D4`, `0x49EC`, `main 0x578`). Return to an erased
  page or any exception during erased-page window (SysTick/USB IRQ reading
  vectors from page 0) fetches `0xFFFFFFFF` -> fault/lockup before the write
  phase can restore it. Rewriting only passive pages may return safely but
  does not give control; page-0 overwrite + serial reset command
  (`0x4416 -> 0x4444 -> sys_reboot 0x22E0`) is theoretically possible but
  has an unsafe erase window and high brick risk.
- **Fake-device variant (direct hijack):** if fake `flash_area.fa_dev` points
  to a fake device in SRAM whose `state` bytes satisfy `device_is_ready`, and
  fake `dev->api[3]` (offset `+0xc`) holds `payload|1`, then `boot_status_off`
  -> `flash_area_align 0xCF44` does
  `0xCF46 ldr r0,[r0,#12]` (dev); `0xCF48 ldr r3,[r0,#8]` (api);
  `0xCF4A ldr r3,[r3,#12]`; **`0xCF4C blx r3`** with `r0=dev`. This executes
  on the next upload packet without erasing flash, but needs ~4 SRAM
  objects/pointers (fake entry, device, state, api table + payload) and host
  interaction, so it is less minimal than overwriting one timer word.

## 5. Comparison / priority

1. **`0x20002338 expiry_fn = payload|1` (`0x20060000`)** — minimal, automatic
   trigger via stock image-3 PCD path, no flash erase risk, no host packet
   needed. Payload runs pre-lock in privileged Handler mode.
2. **`boot_uf` global `0x20005810` -> fake struct in SRAM with `+4 =
   payload|1`** — also only one global pointer + 2-word fake struct; fires at
   `boot_serial_output` `0x3AEA` immediately after the 1 s PCD busy-wait
   returns (same window), but requires the output path to run; good
   secondary/cross-check target.
3. **`cdc_acm_uart0` device pointer `0x200057A8` -> fake device** — fires
   through serial adapter API calls at `0x3896`/`0x37E4..`, requires fake
   device/api/state structs and console I/O.
4. **`flash_map` `0x2000211C` -> fake table** — with real `0x104AC` gives
   loader flash erase/write via image 0 upload but loader XIP survival is the
   blocker (not simpler/safe); fake-device API variant gives indirect call at
   `0xCF4C` on next upload but needs more SRAM setup and host packet.
5. `backoff_timer.expiry_fn 0x20002300` (same call site `0xAEEE`) is an
   alternate if the clock-calibration one-shot 4 s timer happens to be armed
   pre-lock; `network_core_finished_check_timer` is guaranteed by the PCD
   path.

## 6. Direct-call Renode test plan (offline, non-destructive)

Use `sim/nrf5340_prelock_harness.repl` as platform (already maps stock
loader, FICR/UICR, logging NVMC; no device). Scripts should run with
`sim/renode --disable-xwt -P -1 <script>.resc` and never touch hardware.

### Test A — timer `expiry_fn` direct call

1. Load stock loader at `0x0`; plant payload at `0x20060000`:
   `sysbus WriteDoubleWord 0x20060000 0x49034802`,
   `0x20060004 0x47706001`, `0x20060008 0xBF00BF00`,
   `0x2006000C 0x20060014`, `0x20060010 0xC0DE1234`.
2. Populate the timer object (or copy stock `.data` 0x11984->0x20002000, then
   overwrite timer fields): `0x20002318=0`, `0x2000231C=0`,
   `0x20002320=0xAE55`, `0x20002330=0x20002330`, `0x20002334=0x20002330`,
   `0x20002338=0x20060001`, `0x2000233C=0`, `0x20002340..0x2000234C=0`.
3. Write sentinel `0xE7FE` (`b .`) at `0x2007FE00`; set
   `SP=0x2004F860`, `R0=0x20002318`, `LR=0x2007FE01`, `PC=0xAE55`
   (`z_timer_expiration_handler`). Run a bounded `cpu.Step` loop
   (2000 insns, via monitor Python block; don't use unbounded `RunFor`).
4. Pass criteria: no HardFault; PC reaches `0x2007FE00` (returned via LR)
   after passing `0xAEEE`; marker `ReadDoubleWord 0x20060014 == 0xC0DE1234`.
5. Optional full-chain: copy `.data`, overwrite `0x20002338=0x20060001`,
   call `k_timer_start 0xAF38` with `r0=0x20002318`, `r2:r3=0x8000:0`,
   period `0x8000:0` at `[sp]`, LR sentinel; then call timeout processor
   `0xAD4C` with `r0=0x8000` (or let SysTick advance) and verify
   `0xADC0 -> 0xAE55 -> 0xAEEE -> payload` and marker.

### Test B — `boot_uf` global (`0x20005810`)

1. Plant fake `boot_uart_funcs` at `0x20060000`: `[0]=0`,
   `[+4]=0x20060021` (payload at `0x20060020`, Thumb bit).
2. Overwrite global `0x20005810 = 0x20060000`.
3. Initialize minimal globals for `boot_serial_output 0x39E4`: `bs_hdr`
   `0x2000580C = 0x20060040` (fake 8-byte header), `cbor_state.payload_mut`
   `[0x200057C4] = 0x20006842` (`bs_obuf`), or call the write callback path
   directly. Set `SP` valid, `LR=sentinel`, `PC=0x39E5`; bounded step.
4. Pass: PC reaches `0x3AEA` -> `blx r3` -> payload marker; no fault.

### Test C — `flash_map` redirect / `flash_area_open(5)`

1. Write fake entry at `0x20060000`: `+0 = 5`, `+4 = 0` (`fa_off`),
   `+8 = 0xEC000` (`fa_size`), `+12 = 0x000104AC` (`fa_dev`). Overwrite
   `0x2000211C = 0x20060000`.
2. Without running boot, set internal flash device state bytes
   `0x200022D6` halfword `0x0100` (`init_res=0`, `initialized=1`), or run
   stock `.data` + init so `device_is_ready(0x104AC)==1`.
3. Call `flash_area_open` (`0x2311`): `R0=5`, `R1=0x20060020` (out ptr),
   `SP` valid, `LR=sentinel`; bounded step. Pass: `R0==0` and
   `[0x20060020]==0x20060000`. Negative test: `fa_dev=0` -> `R0==-19`
   (`0xFFFFFFED`), out unchanged. Also test `fa_id=4` -> `-2` (`-ENOENT`).
4. Redirect proof: call `flash_area_erase 0xCF1C` with `R0=0x20060000`,
   `R1=0`, `R2=0x1000`, or `flash_area_write 0xCEF2` with
   `R0=0x20060000`, `R1=0`, `R2=src`, `R3=len`; harness NVMC log should show
   internal flash erase/write at address `0`/`fa_off+off`. For full upload
   path, feed a synthetic SMP image-0 frame to `boot_serial_input 0x43A8` with
   dec_buf at `0x200069ED`, and assert `flash_area_id_from_direct_image` -> 5
   and addresses at loader range; keep harness flash writes fail-closed/logged
   (do not emulate destructive real flash).
5. Fake-device variant: fake entry `fa_dev=0x20060040`; fake device at
   `0x20060040`: `+8=0x20060060` (api), `+12=0x20060080` (state); state bytes
   `{0,1}` at `0x20060080`; api word at `api+0xC = 0x200600A1` (payload).
   Call `flash_area_open(5)` then `flash_area_align 0xCF44` with
   `R0=0x20060000`; pass: `blx r3` at `0xCF4C` enters payload.

## 7. Confidence and gaps

- High confidence: all addresses/words above come from stock loader
  disassembly/literals (`0x11984` `.data` init, explicit literal pools,
  PC-relative `ldr` targets); PCD/timer call chain and `k_timer` field offsets
  are directly visible in `k_timer_start 0xAF38`, `z_add_timeout 0xAC60`,
  `z_timer_expiration_handler 0xAE54`, `k_timer_stop 0x10278`.
- High confidence: VTOR=0, MPU_CTRL cleared and no later MPU enable in stock
  image; `_sw_isr_table` and `flash_map` table/device API tables live in
  flash, not RAM.
- High confidence: `flash_map` redirection can retarget serial image-0
  uploads to loader offsets; loader XIP erasure/code-page survival failure is
  statically certain for active pages (page 3/4/12/code return addresses) and
  high-risk/likely for page 0 interrupt vectors.
- Medium confidence: whether `backoff_timer` is armed at the exact moment of
  the serial-recovery PCD path (clock-calibration timing in stock boot is not
  stepped); the network timer is guaranteed by `PCD` initiate, so this does
  not affect the recommended target.
- Gap: static `K_WORK` objects with handlers initialised dynamically in USB
  CDC/device data (bss) were not individually enumerated beyond the generic
  workqueue handler call site `0xA312` and queue/thread objects; no static
  work handler word exists in `.data`.
- Gap: hardware SPU reset defaults (RAMREGION[1..]=0x17) and NVMC timing/
  interrupt behavior during flash erase were not measured here; the Renode
  platform models NVMC non-destructively and does not model SPU permission
  faults, so Test A/B prove control-flow redirection, not real-flash
  persistence. No physical device test was performed.

## 8. Renode execution results (2026-12-17, offline only)

All three direct-call tests were executed against the private stock dump
read-only via `sim/nrf5340_prelock_harness.repl`. No device or hardware was
touched; no dump file was modified.

### Scripts

| Script | Purpose |
|---|---|
| `sim/pendant-prelock-ramtarget-timer.resc` | Timer `expiry_fn` overwrite + `z_timer_expiration_handler` direct call |
| `sim/pendant-prelock-ramtarget-bootuf.resc` | `boot_uf` global pointer overwrite + `boot_serial_output` indirect call at `0x3AEA` |
| `sim/pendant-prelock-ramtarget-flashmap.resc` | `flash_map` fake entry redirect + real internal-flash erase/write NVMC address log |

### Exact commands

```sh
cd /Users/zeus/hub/pendant
sim/renode --disable-xwt -P -1 sim/pendant-prelock-ramtarget-timer.resc
sim/renode --disable-xwt -P -1 sim/pendant-prelock-ramtarget-bootuf.resc
sim/renode --disable-xwt -P -1 sim/pendant-prelock-ramtarget-flashmap.resc
```

### Observed results

1. **Timer target — PASS.**
   - Setup: payload at `0x20060000` (marker `0xC0DE1234` at `0x20060014`),
     timer `0x20002318`, `expiry_fn 0x20002338 = 0x20060001`, timer fields
     zero/self-paired, `R0=0x20002318`, `SP=0x2004F860`, `LR=0x2007FF01`,
     `PC=0xAE55`, bounded `cpu.Step` loop.
   - Log:
     ```
     RAMTARGET-TIMER result steps=39 sentinel_hit=True sentinel_pc=0x2007ff00 sentinel_r0=0x20060014L sentinel_sp=0x2004f860L sentinel_lr=0xaef1L
     RAMTARGET-TIMER payload_hit=True payload_pc=0x20060000 payload_lr=0xaef1L marker=0xc0de1234L status=0x1
     ```
   - `payload_lr=0xaef1` is the Thumb return address after `blx r3` at
     `0xAEEE`; no HardFault/abort was logged.

2. **`boot_uf` target — PASS.**
   - Setup: fake `boot_uart_funcs` at `0x20060000` (`+4 = 0x20060021`),
     payload at `0x20060020` (marker `0xC0DE5678`), `boot_uf` global
     `0x20005810 = 0x20060000`, `bs_hdr 0x2000580C = 0x20060300`,
     `cbor_state.payload_mut [0x200057C4] = 0x20006852`; stock `.data`
     copied (`0x11984 -> 0x20002000`, `0x4cc`) so post-output logging at
     `0x3AD4` is valid; `SP=0x2004F860`, `LR=0x2007FF01`, `PC=0x39E5`;
     bounded `cpu.Step`.
   - Log:
     ```
     RAMTARGET-BOOTUF result steps=1171 sentinel_hit=True sentinel_pc=0x2007ff00 sentinel_r0=0x6L
     RAMTARGET-BOOTUF call_3AEA_count=1 first_call_pc=0x3aea first_call_r3=0x20060021L payload_count=3 payload_first_pc=0x20060020 payload_first_lr=0x3aedL marker=0xc0de5678L
     ```
   - `first_call_pc=0x3aea`, `r3=0x20060021`; `payload_first_lr=0x3aed`
     matches return after `blx r3` at `0x3AEA` (`0x3AEC|1`). All 3 write
     callbacks (`0x3AEA`, `0x3B02`, `0x3B0E`) hit the payload; the function
     returned to sentinel `0x2007FF00`.

3. **`flash_map` fake-entry redirect — PASS.**
   - Setup: fake entry at `0x20060000` `{id=5, fa_off=0, fa_size=0x14000,
     fa_dev=0x104AC}`, global `flash_map 0x2000211C = 0x20060000`,
     internal-flash device state `0x200022D6/7 = {0,1}`, stock
     `nrf_flash_init 0x68E8` called directly to initialize driver mutex/layout
     (`pages_count=0x100`, `pages_size=0x1000`).
   - Log:
     ```
     RAMTARGET-FLASHMAP nrf_flash_init steps=24 rc=0x0L pages_count=0x100 pages_size=0x1000 sentinel=True
     RAMTARGET-FLASHMAP open5 steps=33 rc=0x0L out=0x20060000 expect_out=0x20060000 sentinel=True
     RAMTARGET-FLASHMAP open4 steps=157 rc=0xfffffffeL expect=-2(ENOENT)
     RAMTARGET-FLASHMAP NVMC-CONFIG pc=0x8b88 value=0x2
     RAMTARGET-FLASHMAP FLASH-WRITE pc=0x8b90 addr=0x0 width=4 value=0xffffffffL
     RAMTARGET-FLASHMAP NVMC-CONFIG pc=0x8b54 value=0x0
     RAMTARGET-FLASHMAP erase steps=134 rc=0x0L flash_write_delta=1 nvmc_config_delta=2 first_events=[(35728, 0, 4, 4294967295L)]
     RAMTARGET-FLASHMAP NVMC-CONFIG pc=0x8bbe value=0x1
     RAMTARGET-FLASHMAP FLASH-WRITE pc=0x8b6a addr=0x0 width=4 value=0x11223344L
     RAMTARGET-FLASHMAP NVMC-CONFIG pc=0x8b54 value=0x0
     RAMTARGET-FLASHMAP write steps=138 rc=0x0L flash_write_delta=1 nvmc_config_delta=2 first_events=[(35690, 0, 4, 287454020)]
     RAMTARGET-FLASHMAP summary total_flash_writes=2 nvmc_config_writes=4 readback_addr0=0x11223344 readback_addr0x1000=0xf04fbf18L
     ```
   - `flash_area_open(5)` returned the fake SRAM entry (`out=0x20060000`);
     id 4 returned `-2` (`ENOENT`). Real internal-flash driver erase
     programmed the NVMC model with `CONFIG=2 (Een)` at `0x8B88`, then
     performed the erase-value store `0xFFFFFFFF` at **address `0x0`** from
     `PC 0x8B90`; write set `CONFIG=1 (Wen)` at `0x8BBE` and stored
     `0x11223344` at **address `0x0`** from `PC 0x8B6A`; both restored
     `CONFIG=0`. Readback at emulator address 0 = `0x11223344` (emulator
     MappedMemory only; dump files unchanged).

Note: the driver flash stores go through the harness's NVMC non-destructive
logging model and only modify the in-process Renode flash copy; `0x8B90` /
`0x8B6A` are the stock NVMC helper PCs, confirming the fake entry redirected
internal-flash addresses to offset 0.

