# Pre-lock asynchronous / exceptional-path audit (stock loader)

Date: 2026-12-18. Scope: offline static analysis only; no device/USB/flash access.
Target: `/tmp/stock_loader.bin` (first `0x14000` bytes of the stock app-core dump,
sha256 `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`).
Reference source: `/tmp/mcuboot-2.0.99-ncs1` (MCUboot) and NCS v3.4 tree
(`~/ncs/v3.4.0`, used only as source lineage when it matches the stock code;
all addresses below are from the stock disassembly).

## 1. Vector table, ISR table, and active paths

Stock vector table at flash `0x0`:

| Vector | Word | Entry | Notes |
|---|---:|---:|---|
| initial MSP | `0x2004f860` | — | top of main stack |
| Reset | `0x000047d5` | `0x47d4` | startup at `0x47d4`; `CONTROL=0`, clears `MPULIM`, calls `0x4cb4`, `MPU_CTRL=0`, `MSP=0x2004f860`, `bl 0x4858` (NVIC clear), `BASEPRI=0x20`, `PSP=0x2004cf20`, `CONTROL=2`, `bl 0x49ec` |
| NMI | `0x0000d26b` | `0xd26a` | `bl 0x4534`, where `0x4534` is `wfi; b 0x4534`; never returns |
| HardFault / MemManage / BusFault / UsageFault / Reserved7 / DebugMon / SysTick | `0x000047c1` | `0x47c0` | all share `z_arm_fault` shell `0x47c0` -> `0x4698` |
| SVC | `0x00004941` | `0x4940` | stack-select, reads stacked PC, tail `bl 0xd262` -> fatal reset |
| PendSV | `0x000048f9` | `0x48f8` | context switch; uses MSP for its own frame, PSP/thread objects in `.bss` |
| all 69 external IRQ vectors | `0x00004b11` | `0x4b10` | `_isr_wrapper`: `push {r0,lr}; mrs r0,IPSR; ... ldr r1,=_sw_isr_table; ldmia {r0,r3}; blx r3; pop...; b 0x453c` (posts PendSV if reschedule needed) |

`_sw_isr_table` is at `0x104e8`, 8-byte entries `{arg, isr}`. Mapped entries:

| IRQ | Source | arg / isr -> handler | Active |
|---:|---|---|---|
| 5 | CLOCK_POWER | `0xdf63` / `0xdc7f` (`bx r0`) -> `0xdf62` | enabled at level-1 clock device init `0x63d4` -> `0x8130` -> `irq_enable(5)` at `0x8142` |
| 10 | SPIM4 | `0x9365` / `0xdc7f` -> `0x9364` | **never enabled**: every `bl 0x4960` target was scanned (only call sites at `0x4d52,0x58da,0x76aa,0x8142,0x8894,0x8ca8`); `0x8894` computes IRQ 13 only; no direct NVIC ISER write for bit 10; handler dormant |
| 13 | GPIOTE0 | `0x8995` / `0xdc7f` -> `0x8994` | enabled in GPIO device init `0x6b0c` -> `0x8864` -> `irq_enable(13)` `0x8894` (level 1) |
| 21 | RTC1 | arg `0`, isr `0x76f5` -> `0x76f4` | enabled in system-timer init `0x7664` at `0x76aa` (level 2, before main); RTC priority set at `0x76a4` |
| 54 | USBD | `0x5ad1` / `0xdc7f` -> `0x5ad0` | enabled only by `usb_dc_attach` path `0x5290 -> bl 0x58c0` -> `irq_enable(54)` `0x58da` (serial recovery `boot_console_init` -> `usb_enable`); not enabled in normal boot |
| 55 | USBREGULATOR | `0x9429` / `0xdc7f` -> `0x9428` | `irq_enable(55)` at `0x4d52` inside level-3 `usb_init` (`0x4d44`); peripheral `INTENSET` remains 0 until serial-recovery `usb_dc_attach` calls `0x93b8` (writes 7 to `0x50037304`), so no event runs it in normal boot |
| all other 0..68 | default | arg `0`, isr `0xd279` -> `0xd278` spurious | `0xd278`: `movs r1,#0; movs r0,#1; b.w 0xd25e` -> fatal reset |

`0x4858` (called from Reset at `0x47fc`) clears all 16 `ICER0..15`
(`0xE000E180..0xE000E1BC`) and all 16 `ICPR0..15` (`0xE000E280..0xE000E2BC`)
before `cpsie i`; later `0x4af8` writes `0x20` to all 69 NVIC priority bytes
(`0xE000E400..`). Thus app-left NVIC enables/pending bits cannot fire before
loader enables an IRQ; only peripheral-internal latch/INTEN state matters
(see §5).

### 1.1 Per-handler stack, globals, and initialization

Stacks: after `z_cstart` (`0x9d64`) sets `MSP=0x2004cf20` at `0x9d70`, all
Handler-mode code (all ISRs, faults, SVC, PendSV) runs on MSP = top of the
interrupt stack `0x2004c720..0x2004cf20`, regardless of which thread was
interrupted. Before `0x9d70`, exceptions use initial MSP `0x2004f860` in the
main stack; early startup uses PSP=`0x2004cf20` (also the top of the IRQ stack)
from `0x480e` to `0x9d6e`. Tasks run on PSP stacks in `.noinit` (layout §3).

| Handler / callback | Stock addr | Stack frame | Global/function-pointer state read | Init/order |
|---|---:|---|---|---|
| `_isr_wrapper` | `0x4b10` | MSP; pushes `{r0,lr}` | `_sw_isr_table` `0x104e8` (flash) | static; `0x453c` on exit checks `_kernel` (.bss) |
| RTC1 ISR | `0x76f4` | MSP; pushes 10 regs (`0x28`), no local array; `[sp]` written before callback | HW RTC1 `0x50015000`; `.bss` globals `0x200063bc`, `0x200063c4`; timeout channel struct at `0x200025f0` (callback ptr at +0, set to `0x7469`/code `0x7468` by `0x7540` at `0x763c`); timeout list/head, next compare/rearm `0x77c4` | init `0x7664` writes `INTENCLR/EVTENCLR=0x000f0003`, clears pending NVIC bit21, enables IRQ `0x76aa`; handler null-checks callback before `0x77b0` |
| RTC timeout channel callback | `0x7468` | pushes `{r4,r5,r6}` only | `0x20002600`, `0x200063c4`, `0x20002608`; tail-calls `0xad4c` timeout dispatcher | callback pointer set by `0x7540` after IRQ enable but null-checked |
| Timeout dispatcher / `z_timer_expiration_handler` | `0xad4c` / `0xae54` | push regs only; no sub-sp locals; `0xaeee blx r3` calls `expiry_fn` with IRQs unlocked (`0xaee2`), periodic re-add at `0xaed4` | `_timeout` node `[node+8]` fn called `0xadc0`; `k_timer.expiry_fn` at timer+`0x20`, e.g. PCD `0x20002338`; `wait_q` list | `.data` timer objects reloaded from flash on every reset; `.bss` timeout state zeroed/init; **pre-lock bus writer can overwrite**, pre-reset app cannot persist |
| CLOCK_POWER ISR | `0xdf62` -> `0x8ccc`, `0x82a4` | pushes `{r3,lr}` / `{r4,lr}`; no locals | `0x200063c8` callback (initialized to `0x647c` by `0x810c` from `0x63d4` before IRQ enable; called `0x82c4/0x82e6/0x8312/0x8336`); `0x200063d0` and `0x200063d4` loaded/called at `0x8d08/0x8d26/0x8cea` | **no store to `0x200063d0/d4` found anywhere in stock** (only loads at `0x8d08,0x8d26,0x8cea`); branches guarded by POWER `INTENSET` bits 2/5/6 (`0x8cd2..0x8d10`), which stock never sets (only clock bits 0/1/7/8/9) |
| SPIM4 ISR | `0x9364` | pushes `{r4,lr}` no locals | `0x200063e4` event state, `0x200063d8` callback ptr/arg `0x200063e0` called `0x939c`; `.bss`/driver data initialized by SPI init | IRQ 10 never enabled (dormant) |
| GPIOTE0 ISR | `0x8994` | push 10 regs + `sub sp,#0x24`; slots `sp+4,8,c,14,18..` all written before use; calls only direct functions | HW `0x5000d000`; `.bss` state `0x200021c4` etc (reset/init before IRQ13 enable) | enabled after `0x8864` initialized state |
| USBD ISR | `0x5ad0` | push 12 regs; uses event struct at `sp+4`: byte +4 type, +6/+7 fields written; byte `sp+5` left stale but `0x4fa0` reads only `[r6]`, `[r6,#2]`, `[r6,#3]`; no local arrays | HW `0x50036000`; callback ptr `0x200062b0` (set to `0x4fa1`/code `0x4fa0` by `0x5960` at `0x596e`); endpoint state `0x200062a8/0x200062ac` | callback set at level-3 `usb_init` `0x4d44`; IRQ54 only enabled by attach `0x58c0` in serial recovery |
| USBD event handler | `0x4fa0` | push 5 regs + `sub sp,#0x24`; `evt` at `sp+0xc..0x1f` zeroed by `0xd2f2` (`0x4fa6..4fac`); setup struct at `sp+4` zeroed/filled 8 bytes by `0x5fa8` (`0x5fab..5fea`); all reads initialized | `0x20005828` context; allocates slab event (`0x4e80`), sets fields, submits `usbd_workq` | runs on IRQ/MSP stack in serial recovery |
| USBREG ISR | `0x9428` | push `{r4,lr}`, no locals | HW `0x50037000` events +0x100/104/108; callback ptr `0x200063fc` (set by `0x93f8` from flash `0x10ad4`=`0x4ec5`/code `0x4ec4`; called `0x943c/0x9450/0x946a`) | `0x93f8` first calls `0x93d8` (INTENCLR=7, irq_disable55, callback=0), then sets callback, clears events, enables IRQ55. `0x4d44` calls `irq_enable(55)` at `0x4d52` *before* `0x93f8`; USBREG INTEN=0 until attach `0x93b8` writes INTEN=7 to `0x50037304` |
| USB power event handler | `0x4ec4` | push `{r4,lr}`, no locals | `0x20005828`, `0x1160e` state table, calls `0x4e80/0x4d28/0x4d18` to queue/schedule USBD work | runs from USBREG IRQ when enabled in serial recovery; callback ptr already initialized then |
| `work_queue_main` | `0xa298` | push 9 regs + `sub sp,#0x14`; local wait args at `sp..sp+8` set at `0xa2d0..a2d4` before `0xab7c`; handler `work+4` called `0xa312`; all locals initialized | `work_q` fields + `0x70` pending list, work item ptr/handler, `.bss` | all workqueue threads created at level 3 before main |
| `usbd_work_handler` | `0x50bc` | push 8 regs + `sub sp,#0x14`; only stack slots written at `0x51b0/51b4` (`sp+4..0xf`) before call; all reads initialized | USBD context `0x20005828`, event FIFO/slab; calls status/endpoint callbacks; `ev` fields initialized by producer | queued by `0x4fa0`/`0x4ec4`; `k_work_init(&ctx->usb_work,0x50bd)` at `0x4d8e` after queue start |
| `usb_transfer_work` | `0x2f48` | push 8 regs; local `[sp+4]` bytes output written by `usb_write`/`usb_dc_ep_read_wait` before success-path read; all locals initialized | `ut_data` slots (static data), transferred callback `cb` called `0x303e`; work handler pointer `0x2f49` installed at `0x3212` in `usb_transfer_init` | runs on `usbworkq` stack during serial recovery USB transfers |
| CDC `tx_work_handler` | `0x33b8` | push 5 regs + `sub sp,#0x14`; `[sp+0xc]` output pointer from `ring_buf_get_claim` written on success before read; all arg slots written before `0x30a4` | CDC data at `0x20002000` (`.data`), ringbuf objects, `usb_transfer` callback `0x32f1` at `[sp]`, dev_data at `[sp+4]` | work handler ptr `0x33b9` installed by cdc init `0x341c`; runs on `usbworkq` |
| CDC `cdc_acm_irq_callback_work_handler` | `0xd078` | **tail-call only** (`ldrd r3,r1,[r0,#-8]; ldr r0,[r0,#0x9c]; bx r3`) | callback ptr/data immediately before `cb_work` in CDC data (`.data`) | installed by `0x341c` (`0xd079`); callback installed by `boot_uart_fifo_init` `0x3934` via API at `0x398e..0x3992`, after `usb_enable`? order: `usb_enable` at `0x397a` then callback set `0x3992` then rx enable `0x39c4` |
| serial adapter `boot_uart_fifo_callback` | `0x37d8` | push 8 regs; local byte at `[sp,#7]` filled by `uart_fifo_read` before read when `blx r3` returns 1; all locals initialized | `.bss` queues `0x20005358/0x20005360`, line buffers `0x20005368`, `cmd` `0x20005350`, `cur` `0x2000672c`, UART device ptr `0x200057a8`; callback installed at `0x3992` | runs on `usbworkq` via CDC `cb_work` during serial recovery |
| CDC `cdc_acm_read_cb` | `0x34b0` | push `{r0,r1,r2,r4,r5,lr}`; argument slots at `sp`, `sp+4` explicitly written before `bl 0x30a4`; all locals initialized | CDC data/ring buffers; schedules `tx_work`/`cb_work` | runs in USB/USBD work context in serial recovery |
| USBD event slab / CDC ring buffers | `.noinit` buffers | 32×0x14 slab at `0x2004fc60..0x2004fee0`; two 0x400 ring buffers at `0x2004fee0..0x200502e0`, `0x200502e0..0x200506e0` | slab metadata `0x20002350` in `.data`; ringbuf metadata `.data` initialized empty; `RING_BUF_DECLARE` buffers are `__noinit` per `ring_buffer.h:99-103` | producer writes fields before consumer reads; stale bytes in buffers are not consumed (checked slab event fields and ringbuf indices) |

## 2. Exception / fault behavior

- All fault vectors enter `z_arm_fault` shell `0x47c0`: `mrs r0,MSP; mrs r1,PSP;
  push {r0,lr}; mov r2,lr; bl 0x4698; pop {r0,pc}`. `0x4698` reads
  `SCB->ICSR.VECTACTIVE`, checks EXC_RETURN prefix and thread-SPSEL validity,
  selects MSP or PSP frame pointer, and dispatches `fault-3` via TBB
  (`0x46d6`; TBB targets = table byte*2 + `0x46da`: HardFault `0x4716`,
  MemManage `0x4792` -> `0x4620`, BusFault `0x479a` -> `0x45b4`,
  UsageFault `0x478c` -> `0x4558`).
- Recoverable-return path is compiled but **false on every stock path**:
  `recoverable` byte `[sp,#7]` is zeroed at `0x46ce`; MemManage/BusFault
  helpers write 0 to `[r1]` at `0x468e`/`0x4612`; UsageFault/HardFault don't
  set it. The only check `cbnz r3, 0x4712` at `0x46e8` is therefore dead. There
  is no `CONFIG_USERSPACE` / `z_exc_handle` table in this build (only four TBB
  cases; DebugMon/SysTick/other exceptions go straight to `0x46e2`).
- Fatal path: after copying the 32-byte basic ESF into local stack (`0xd2dc`)
  and adjusting stacked IPSR bits, `0x470e bl 0xd25e` -> `0x9c24` ->
  `0xd9f2` -> `0x4834`. `0x4834` writes AIRCR `0x05FA0004` (PRIGROUP preserved,
  SYSRESETREQ) to `SCB+0x0C` and loops forever at `0x484a/0x484c`. Thus a
  fault cannot resume at the next instruction, skip validation, skip
  `fprotect_area`, or jump to attacker PC; it only resets the SoC. The
  `k_sys_fatal_error_handler`/`arch_system_halt` path is effectively
  reset-on-fatal (`0x2e0` `sys_reboot` also ends at `0x4834` + printk
  `0x1138c`); no policy returns.
- SysTick vector is also `0x47c1`; `SYST_CSR` is not enabled by the loader
  (core reset clears it); if somehow taken, `VECTACTIVE=15` takes default
  `0x46e2` fatal reset path.
- SVC `0x4940` only parses the stacked PC to pick a path then calls fatal
  `0xd262` -> reset; no user-mode syscall return path in this MCUboot config.
- NMI `0xd26a` enters `0x4534` (`wfi; b.w 0x4534`) and never reaches `0x453c`;
  NMI is a hang/DoS (until a watchdog reset), no PC/control transfer.
- Fault handler stack use is MSP (IRQ stack after `z_cstart`; main stack top
  before `0x9d70`). `esf_copy` is fully written by `0xd2dc` from the hardware
  exception frame pointed to by live MSP/PSP; the hardware frame is pushed at
  exception entry from live registers, not read from pre-sprayed memory.
  The `[sp,#7]` recoverable flag is explicitly written 0. Stack spray of
  `.noinit` below current SP cannot control the ESF, `esf_copy`, handler
  return address, or `pop {r0,pc}`. Invalid EXC_RETURN / thread-MSP case
  (`get_esf` returns NULL, r6=0) would be a NULL-deref inside a fault handler
  (escalation/lockup/reset), not a resume; hardware always supplies a valid
  EXC_RETURN and loader sets `CONTROL=2` (PSP in thread mode) at `0x481a`
  before main.

## 3. `.noinit` layout and stack-spray assessment

`.data` copy source `0x11984` -> `0x20002000` len `0x4cc`; `.bss` clear
`0x200024d0..0x2004bf20` (`0x9cd0`/`0xaba0`). The non-retained portion after
`0x2004bf20` is exactly (sum `0x47c0` = `0x200506e0 - 0x2004bf20`):

| Range | Size | Object | Evidence |
|---|---:|---|---|
| `0x2004bf20..0x2004c320` | `0x400` | `usbworkq` stack | init `0x35a8`; `K_WORK_QUEUE_START` args at `0x35d0..0x35d8`, name string `0x113d4` |
| `0x2004c320..0x2004c720` | `0x400` | `usbd_workq` stack | init `0x4d44`; literals `0x4db0/0x4db4/0x4db8` |
| `0x2004c720..0x2004cf20` | `0x800` | interrupt stack (MSP top `0x2004cf20`) | literal `0x4x4830`, `0x9d5c`, `0x9e10`; `z_cstart` `0x9d70`; early PSP top `0x47de..0x481a` |
| `0x2004cf20..0x2004d060` | `0x140` | idle thread stack | init `0x9ce8` (`stack=0x2004cf20`, size `0x140`) |
| `0x2004d060..0x2004f860` | `0x2800` | main thread stack (initial MSP `0x2004f860`) | `0x9e28`; vector word 0 |
| `0x2004f860..0x2004fc60` | `0x400` | `sysworkq` stack | init `0xb01c`, literal `0xb048` |
| `0x2004fc60..0x2004fee0` | `0x280` | `usbd_event` slab buffer (32 × 0x14) | `.data` object at `0x20002350` points at `0x2004fc60`; source `K_MEM_SLAB_DEFINE(fifo_elem_slab,...,32,4)` (`usb_dc_nrfx.c:184`) |
| `0x2004fee0..0x200502e0` | `0x400` | CDC ACM ring buffer #1 | `.data` ring_buf object contains `0x2004fee0`/size `0x400`; `RING_BUF_DECLARE` uses `__noinit` (`ring_buffer.h:99-103`) |
| `0x200502e0..0x200506e0` | `0x400` | CDC ACM ring buffer #2 | `.data` ring_buf object contains `0x200502e0`/size `0x400` |

Results of spraying this region before reset:
- **Function-pointer/global state is not retained**: timer objects (`k_timer`
  expiry_fn at `0x20002338`, etc.) are in `.data` and reloaded from flash;
  RTC/USBD/USBREG/CLOCK/GPIO workqueue, `_kernel`, serial adapter, and CDC
  context state are in `.bss` (zeroed and reinitialized before use). Pre-reset
  app writes cannot persist into any of those.
- **Async stack frames audited above have no uninitialized-local control
  consumer**: all stack reads occur after writes on every path (details in
  table). Kernel initial thread ESFs are written by `z_setup_new_thread`
  (`0x9eac`/`0x4a24`) at startup, not read from sprayed stack.
- One genuine stale-stack byte exists: USBD ISR's event struct at `sp+4` leaves
  `sp+5` unwritten for EPTRANSFER events (`0x5bf2..0x5c00`, `0x5dc8..0x5df2`,
  `0x5e96..0x5eaa`), while USBD handler `0x4fa0` reads only offsets `+0`, `+2`,
  `+3`. No propagation into the zeroed local `evt` or control data.
- CDC ring-buffer and USBD slab buffers contain stale pre-sprayed bytes, but
  their metadata in `.data` starts empty and producers write before consumers
  read; no stale-byte pointer/len use found. (This assumes normal reset, not a
  concurrent pre-lock bus master corrupting metadata.)
- Residual out of async scope: main-stack synchronous serial recovery code
  still has the previously reported uninitialized locals (`bs_upload`
  `img_chunk_data`, `bs_set` `img_hash`/`confirm`); those run on the main
  thread stack in `.noinit` and are not async ISR/work-entry issues.

## 4. Races / timing conditions

1. **PCD EXTDOMAIN vs PCD command / timer expiry (concrete race, narrow).**
   `pcd_network_core_update_initiate` at `0x79ec` writes `0x10` (Secure) to
   SPU `EXTDOMAIN[0]` (`0x50003440`) at `0x79f4` (`ldr r3,=0x50003000;
   str.w r1,[r3,#0x440]`) and only then calls `0x78f8` which sets
   `RESET.NETWORK.FORCEOFF` (`0x50005614` at `0x7904`) and writes PCD fields
   at `0x20000000` (`strd magic,data` `0x7918`, len `0x791c`, offset `0x791e`).
   Interrupts are enabled throughout. If the `network_core_finished_check_timer`
   from a previous image-3 upload is still armed and its RTC timeout expires in
   the window between `0x79f4` and `0x7918`, `network_core_finished_check_handler`
   (`0x78d8`) reads `pcd_fw_copy_status_get` (`0x78a0`); if status is not COPY
   it calls `k_timer_stop` (`0x78e2`) and clears `EXTDOMAIN` to 0 (`0x78ea`
   writes 0 to `0x50003440`). Main then writes magic=COPY and boots the net core
   with NonSecure EXTDOMAIN. Preconditions: repeated image-3 upload in the
   same serial-recovery boot (old periodic timer active), old status
   non-COPY, and interrupt landing in a ~tens-of-instructions window;
   `k_busy_wait(1s)` timing makes hitting the narrow window difficult (static
   race high confidence, practical reachability low). Impact: net-core B0N
   copy/validation runs with wrong bus attribute -> PCD failure/DoS or wrong
   domain state, **no app-core loader lock bypass/hijack**. Fix/test: mask
   interrupts around `0x79f4..0x791e`; Renode interrupt injection test.
2. **`fprotect_area` 5-store window**: `0x7864..0x7892` loops 5 times storing
   `0x115` to `0x50003600+4*page`; interrupts are enabled. An IRQ handler
   running between stores executes normal code from still-unlocked loader flash
   (or an already-hijacked callback, which is a pre-existing hijack, not a
   lock-order bypass). A fault/watchdog reset mid-sequence resets the SoC;
   reset restarts loader and re-runs validation/fprotect before `do_boot`; no
   resume. Normal boot has no PCD timer armed (`pcd_network_core_update` path
   used for image-1 copy block is synchronous, not `..._initiate`), so no
   attacker timer callback can run in this window. Negative for lock bypass.
3. **`boot_go`/state changes**: `boot_go` `0x1490` zeroes `boot_data`
   `0x20004ba4`; `context_boot_go` uses stack/RAM state; all attacker-controllable
   async callbacks reachable here (RTC tick/timeout, PendSV) use reset-initialized
   state and no shared partial main-thread globals except `_kernel` scheduler
   state. No ISR observes a partially updated `boot_rsp`/validation result.
4. **`k_timer_start`/`k_timer_stop`/expiry**: `k_timer_start 0xaf38` takes a
   BASEPRI=0x20 interrupt lock at `0xaf4c` (matching Zephyr `k_spin_lock`),
   aborts an existing timeout via `0x101b6` (`z_abort_timeout`), writes period
   `+0x28`/status `+0x30`, then `z_add_timeout 0xac60`; it unlocks only at
   `0xaf60`. `k_timer_stop 0x10278` takes the same lock via `0x101b6`, checks
   `0x10280`, calls optional `stop_fn` `[timer+0x24]` only if active, then
   unlinks. Periodic re-add in `0xae54` happens before `expiry_fn` call; IRQ
   lock serializes main vs RTC ISR on single core. No start/stop/expiry race
   found. (The only cross-context issue is the EXTDOMAIN/PCD ordering in (1)
   because main doesn't hold that lock around `0x79f4..0x791e`.)
5. **Serial recovery buffer/state updates**: `boot_uart_fifo_callback` `0x37d8`
   runs in `usbworkq` thread context (via `cdc_acm_irq_callback_work_handler`
   `0xd078`) while `boot_uart_fifo_getline`/`console_read` runs on main.
   Callback uses `avail_queue`/`lines_queue`/`cmd`/`cur` (`.bss`) without
   `irq_lock`; main getline wraps its list operations in `irq_lock()`
   (`serial_adapter.c`), which only blocks ISRs, not another preempting thread.
   With attacker-flooded USB frames, a preemption interleaving could corrupt
   sys_slist pointers; confidence low (thread priorities/scheduling not
   single-step verified), impact at most list corruption/crash/DoS since both
   sides only insert nodes from/reset to `line_bufs` addresses, not attacker
   numeric values. No `noinit` stack involvement (callback locals initialized).
   USB ISR->workqueue event passing uses slab spinlock/IRQ-safe queue and
   initialized event fields.
6. **Watchdog feed**: main feeds all 8 RR of both WDT0 (`0x50018600..61c`) and
   WDT1 (`0x50019600..61c`) with `0x6e524635` at `0x57c..0x5c4`; serial loop
   feeds the same 16 registers before each read iteration (`0x4478..0x44be`);
   `boot_copy_region` loop feeds the same 16 after each <=0x400-byte chunk
   (`0xcb8..0xd50`, WDT0/1 literals `0xd58/0xd60`). No write to WDT config/
   start/stop registers. A mid-feed IRQ only delays completion; if app left a
   very short WDT timeout, reset can occur between feeds (validation path has no
   inner feed), causing reset/DoS, never skipping lock (loader restarts and
   re-validates on every reset).
7. **`k_busy_wait(1s)` with IRQs enabled**: PCD initiate calls
   `k_timer_start(timer,1s,1s)` at `0x7a12` then `k_busy_wait(0xf4240)` at
   `0x7a18`. RTC/timer callbacks execute during the busy wait; the only
   attacker-visible effect is the PCD expiry callback in §4.1, plus normal
   kernel timeouts/scheduler wakeups. No spinlock is held across busy wait.

## 5. Retained watchdog / clock / peripheral state

- **NVIC**: reset startup (`0x4858`) disables all interrupts (`ICER0..15`) and
  clears all pending (`ICPR0..15`); priorities reset to `0x20` at `0x4af8`.
  App-left enabled/pending IRQs cannot fire early.
- **WDT0/1**: loader feeds RRs only (above), never configures/stops. App can
  leave running WDT with short timeout or interrupt mode (IRQ24/25 table entries
  are default spurious and NVIC never enables them; hardware timeout reset is
  not maskable by NVIC). Effect is reset/DoS only; no hijack/lock bypass.
- **RTC1**: init `0x7664` writes `INTENCLR/EVTENCLR=0x000f0003` at
  `0x50015308/348`, clears pending NVIC bit21 (`0x769e` writes `0x200000` to
  `0xE000E280`, ICPR0), starts counter (`0x76b2/0x76b4`), enables IRQ. Stale
  events produce at most safe no-op handler (callback null-check at `0x77a4`).
- **POWER/CLOCK**: stock enables IRQ5 only after setting clock callback
  `0x200063c8=0x647c`. It never writes `POWER_INTENSET` bits 2/5/6
  (POFWARN=bit2, SLEEPENTER=bit5, SLEEPEXIT=bit6); if an app-preconfigured
  `POWER_INTENSET` + pending `EVENTS` at `0x50005108/114/118` survives reset,
  handler `0x8ccc` executes `ldr r3,[0x200063d4]; ldr r3,[r3]; blx r3`
  (or `0x200063d0` at `0x8d08/0x8d26`). Those two `.bss` words have no
  initializing store in stock (no literal loads except `0x8d34/0x8d38`), so
  they remain 0 -> `blx 0` fault -> fatal reset loop. Requires POWER register
  retention across reset (POWER holds `RESETREAS`, so this is plausible but not
  measured); impact DoS only.
- **USBREG IRQ55**: `usb_init` level-3 order is `irq_enable(55)` at `0x4d52`,
  then `0x5960` (nrfx_usbd init), then `0x8c58` (power regulator init), then
  `0x93f8` (USBREG event init: `0x93d8` disables INTENCLR=7/irq/callback=0,
  installs callback `0x4ec4` at `0x200063fc`, clears events, enables IRQ55).
  If USBREG `INTENSET` bits 0..2 plus an event were retained across reset,
  IRQ55 could fire at `0x4d52` before `0x200063fc` is installed and execute
  `blx 0` in `0x9428` -> fatal reset. Stock only enables USBREG INTEN via
  `0x93b8` in `usb_dc_attach` after callback init (serial recovery), so normal
  boot without retained USBREG state is safe. Conditional DoS only.
- **STOP/System OFF**: app entering system-off stops execution; wake/reset
  re-enters loader from reset. No direct bypass; may require power-on reset if
  state retained. Unmeasured.
- **SPU/MPU/VTOR/limits**: `VTOR=0` written `0x49f6`; `MPU_CTRL=0` at reset
  `0x47f0`; `MSPLIM/PSPLIM=0` at `0x47e0/0x47e4`. No guard/stack-limit fault
  recovery. App MPU/FPU/VTOR state is reset/overwritten before main.

## 6. Ranked candidates and offline tests

| # | Surface | Finding | Impact | Confidence |
|---|---|---|---|---|
| C1 | RTC/timer/ISR callback pointers | All async function pointers/state are in `.data`/`.bss`, not `.noinit`: RTC timeout channel callback `0x200025f0` called `0x77b0`; `k_timer` `timeout.fn 0x20002320` called `0xadc0`; `expiry_fn 0x20002338` called `0xaeee`; `stop_fn 0x2000233c` called `0x10288`; clock `0x200063c8`, USBREG `0x200063fc`, USBD `0x200062b0`, SPIM `0x200063d8`; work handler at `work+4` called `0xa312`. | Pre-lock hijack **only with independent active pre-lock SRAM write**; pre-reset `.noinit` spray/app writes before reset cannot persist. | High static |
| C2 | POWER/USBREG retained init ordering | Uninitialized `.bss` callback words `0x200063d0/d4` (POWER branches `0x8d08/0x8d26/0x8cea`) and early IRQ55 enable before callback `0x200063fc` init (`0x4d52` vs `0x9400`); null `blx` if app-retained peripheral `INTENSET`+event survives reset. | Fault -> fatal AIRCR reset loop; DoS only. Requires hardware reset-domain retention test. | Code/order high; retention low/unknown |
| C3 | PCD timing race | `0x79f4` EXTDOMAIN=Secure before `0x7918` PCD magic=COPY; old PCD timer expiry `0x78d8` can clear EXTDOMAIN at `0x78ea` in between. | Net core copy runs with NonSecure bus attr; DoS/wrong state; no loader lock bypass. Narrow window; repeated image3 boot needed. | Race static high; reachability low |
| C4 | Fault/NMI/SVC recovery | No recoverable fault return; fatal -> `0x4834` AIRCR SYSRESETREQ + loop; NMI -> `0x4534` WFI loop; SVC -> fatal reset; SysTick dormant; invalid EXC_RETURN only NULL-deref/lockup. | No validation/lock skip or PC hijack; reset/DoS only. | High |
| C5 | `.noinit` stack spray in async paths | All audited ISR/workqueue callback stack locals written before use; hardware ESF/return frames not read from stale stack; only inert USBD event padding byte `sp+5` uninitialized and never read. `.noinit` buffers/ringbuf/slab metadata in `.data`. | No async stack-spray hijack found; known main-thread synchronous parser uninit locals remain separate. | High for audited paths |
| C6 | `fprotect_area` / `k_timer` locking | 5 SPU stores interruptible but no bypass; fault reset restarts loader; `k_timer_start`/stop BASEPRI lock serializes start/stop/expiry; no PCD timer in normal-boot fprotect path. | Negative for lock bypass/race. | High |
| C7 | Serial adapter callback/list race | USB-workqueue callback mutates `avail_queue`/`lines_queue` without irq_lock while main getline locks only IRQs. | Low-confidence list corruption/DoS; no attacker pointer value/control found. | Low-medium |
| C8 | Retained WDT/clock state | WDT fed at 3 sites only, no setup; RTC init clears INTEN/ICPR; POWER/USBREG conditional null-callback only; STOP/SysOff no bypass. | DoS/reset loops only. | High for code; retention caveat |

Offline Renode/host test ideas (use existing private harness, no device):
1. **Fault/EH matrix**: load stock loader; poison `.noinit` `0x2004bf20..0x200506e0`
   with recognizable words; trigger HardFault/MemManage/BusFault/UsageFault from
   Handler mode and Thread mode (MSP/PSP), NMI via `ICSR.NMIPENDSET`, SysTick
   vector entry, spurious IRQ; assert no PC from poison, ESF copied from live
   registers, fatal reaches `0x4834` and writes AIRCR `0x05FA0004`; NMI stays in
   `0x4534`.
2. **Async stack-spray sweep**: poison `.noinit`; instantiate direct-call tests
   for `0xdf62/0x8ccc`, `0x8994`, `0x76f4` (RTC compare + timeout path with
   `0x20002268`/`0x200025f0` initialized), `0x9428`, `0x5ad0` (all event
   branches; verify `sp+5` ignored), `0x4fa0`, `0x50bc`, `0xa298`, `0x2f48`,
   `0x33b8`, `0xd078`, `0x37d8`; compare clean vs poisoned runs; assert no
   indirect branch to poison and identical control-flow traces.
3. **PCD race injection**: in Renode/harness, arm PCD timer, set PCD magic to
   DONE/FAIL, force an RTC interrupt/step at `0x79f4..0x7918` during
   `pcd_network_core_update_initiate`; observe `0x50003440` cleared after main
   wrote `0x10`; assert PCD COPY starts with EXTDOMAIN=0; repeat with IRQs
   masked as proposed fix.
4. **Retained peripheral reset test**: if Renode reset model or future hardware
   test supports it, pre-set POWER `INTENSET` bits 5/6 + event and USBREG
   `INTENSET` bits 0..2 + event before reset; step loader through level-1/level-3
   init and watch for `0x8ccc`/`0x9428` null `blx` -> reset; otherwise document
   as hardware-measured gap.
5. **Serial callback race stress**: synthetic USB RX frames flooding
   `cdc_acm_read_cb`->cb_work while main calls `console_read`; inject preemption
   points around `sys_slist_get/append`; check list invariants and whether only
   crash/lost data is reachable.
6. **Watchdog timing**: configure simulated WDT timeout shorter than validation
   gap; verify loader feeds only at `0x57c`, `0x4478`, `0xcb8+` and resets,
   never reaches `do_boot` unlocked.

## 7. Bottom line

- **No pre-lock lock-order/validation bypass via exceptions or async
  interrupts** found in stock: fault/SVC/NMI all end in reset or hang; none
  resumes or jumps; `fprotect_area` is always on the only path to `do_boot`
  and faults cannot skip it.
- **No pre-reset `.noinit` stack-spray hijack of async handlers/workqueues**
  found: all audited async entry points initialize stack locals before use;
  only a non-read padding byte exists in USBD ISR event construction; globals
  and callbacks are reset-initialized `.data`/`.bss`, not `.noinit`.
- **Async hijack remains possible only if an independent pre-lock SRAM writer
  exists**: the known timer `expiry_fn 0x20002338` target plus the RTC timeout
  channel callback `0x200025f0` (called at `0x77b0`) and other ISR/workqueue
  callbacks are live `.data`/`.bss` indirect-call targets before
  `fprotect_area`.
- **Retained peripheral state can at worst cause reset/DoS**: WDT feed gaps,
  POWER/USBREG retained `INTENSET` null-callback windows (conditional on
  reset-domain retention), and the narrow PCD EXTDOMAIN/magic timing race
  (requires repeated image-3 upload; DoS/misconfigured net update, not
  app-core loader lock bypass).
