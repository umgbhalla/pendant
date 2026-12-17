# Payload loader + resident thread: plan (NOT executed; needs a separate greenlight)

Builds on [ram-exec-proof.md](ram-exec-proof.md): RAM execution is proven on our stock 1.1.5 unit. This plan covers (1) bulk RAM loading and (2) a payload that uses the firmware's own kernel to start a **thread we control that stays resident until reboot**. Everything is RAM and SCB/NVIC/MPU registers. No flash, UICR, NVMC or NAND. Undo = reboot.

Scaffold: `tools/usb/payload/`
- `fw115_symbols.py`: addresses and the evidence for each.
- `spawn_thread.S` + `build.sh`: the payload. It builds offline: 140 B, linked at `0x20068200`.
- `loader.py`: `--plan` by default, prints every shell line. `--execute` requires `--i-mean-it`. Writes are allowlisted to `0x20068000–0x20069FFF` plus VTOR/RBAR/ISER1/ICER1/STIR and two getopt words. Flash/FICR/UICR/net/NVMC/SPU are refused.

## 1. Addresses needed (stock 1.1.5 `0e21a768aec0`, from our own slot dump)

`firmware-re-static.md` maps the BLE command, storage and crypto paths but no kernel symbols. These were recovered this session with objdump over `dumps/flash` (`0x14000–0x94000`). Call with `|1` (Thumb).

| symbol | address | how identified |
|---|---|---|
| `k_thread_create` | `0x4F0BC` | BT TX init `0x3984C`: r0=thread, r1=stack, r2=1024, r3=entry; sp+0..8 p1–p3, **sp+12 prio = −9** (matches "BT TX" prio −9 in `kernel threads`), sp+16 options, sp+24/28 `K_NO_WAIT` |
| `k_thread_name_set` | `0x4EB84` | called next with (thread, "BT TX" `0x8B59B`) and (rx queue, "BT RX" `0x8B5A1`) |
| `k_work_submit` | `0x50288` | `mov r1,r0; ldr r0,=0x200084D0; b.w 0x744CA` |
| `k_work_submit_to_queue` | `0x744CA` | `z_work_submit_to_queue` `0x501B4` + BASEPRI-locked reschedule |
| `k_sys_work_q` | `0x200084D0` | literal above; same address as the "sysworkq" thread |
| `k_work_queue_init/start` | `0x50484` / `0x504B8` | BT RX workqueue init `0x3985A/0x3986C` (stack 2200, prio −8) |
| `k_msleep(ms)` | `0x67220` | ResetDevice `0x2044C` (`r0=1000`); converts at 32768 ticks/s, tail-calls `z_impl_k_sleep` `0x51CD0` |
| `getopt` / `getopt_state_get` | `0x2BB64` / `0x2BCC8` | `devmem dump` (`0x31D44`) calls getopt with "a:s:w:" (`0x88D78`); state getter returns `0x200023A0` |
| getopt state | `0x200023A0` | `{opterr, +4 optind, +8 optopt, +12 optreset, +16 optarg, +20 place}`; `place` idle = EMSG `0x8D20D` |
| global `optind` | `0x200023B8` | `devmem dump` writes it to 1 on entry, but `getopt` reads the state struct. That's the one-shot bug. |
| `sizeof(struct k_thread)` | ≈ `0x108` | BT TX→BT RX and poll→storage thread objects are `0x108` apart; reserve `0x200` |

Kernel facts that shape the design:
- **`CONFIG_ASSERT=y`**: `kernel/work.c` asserts are compiled in (calls at `0x50716`, lines 958/994). Creating a thread from an ISR would assert → panic → reboot. So the ISR only calls ISR-safe `k_work_submit`, and the thread is created from the system workqueue (thread context).
- No MPU stack guard (MPU regions 2–3 empty while the shell thread runs) and no userspace, so a plain RAM stack is fine.
- Tick rate is 32768 Hz, and the watchdog (`watchdog@18000`) is fed by the firmware. A thread that sleeps doesn't starve it.

## 2. Bulk loader

> **Measured 2026-12-17 (see [resident-thread-proof.md](resident-thread-proof.md)): `devmem load` bypass consumes about 1 char per shell poll on 1.1.5 (exact only at ≥20 ms/char ≈ 25 B/s; faster pacing silently drops chars). `loader.py` therefore uses verified `devmem <a> 32 <v>` word writes (≈74 B/s). The section below is kept as the protocol reference.**

### `devmem load` protocol (reference)

`devmem load` **does not use getopt**: it parses `-e` by hand. So it is unaffected by the stale-`optind` bug, and the stock strings "Loading... press ctrl-x ctrl-q to escape" / "Number of bytes read: %d" are present.

Protocol (Zephyr `devmem_service.c`, same code in 1.1.5):
1. `devmem load -e <addr>` puts the shell in **bypass mode**. `-e` = little-endian: bytes are stored in the order sent, so we send the raw image bytes as hex.
2. Stream hex digits. Only `[0-9a-fA-F]` are consumed; every 2 digits = 1 byte written with a plain store to `addr++`. Anything else (CR/LF) is ignored.
3. `0x18 0x11` (Ctrl-X Ctrl-Q) ends the transfer. It prints "Number of bytes read: N" and leaves bypass.
4. Verify: read back words (or use the re-armed `devmem dump`, below) and compare.

Pacing: the shell RX ring overflows at about 128 B, so send ≤64 hex chars per write with a short gap (`CHUNK_HEX`/`CHUNK_PAUSE` in `loader.py`). Expect roughly 0.5–2 KB/s versus about 80 B/s for `devmem <a> 32 <v>`. Measure on the first run. The risk is a stuck bypass if the escape is lost; resend `^X^Q`. Because the shell is in bypass during the load, nothing else can talk to the port.

**Optional: re-arm `devmem dump`** (RAM only, two writes): `0x200023A4 = 1` (optind) and `0x200023B4 = 0x0008D20D` (place = EMSG). After that, `devmem dump -a <addr> -s <size>` works once more, giving a fast hexdump for load verification. Re-arm before each dump (`loader.py rearm-dump`). The same trick could also finish the flash backup much faster than the 240 B/s word reads.

## 3. Resident thread: `spawn_thread.S`

RAM layout (inside the page already proven static/unused; window `0x20068000–0x20069FFF`):

| address | content |
|---|---|
| `0x20068000` | RAM vector table copy (85 words from `0x14200`; IRQ32 → `isr_stub`) |
| `0x20068200` | payload code: `isr_stub` `0x20068200`, `work_handler` `0x20068214`, `thread_entry` `0x2006824A` + literal pool |
| `0x20068400` | `struct k_work` = `{node 0, handler work_handler|1, queue 0, flags 0}` |
| `0x20068410` | HEARTBEAT counter |
| `0x20068414` | STATUS: `+0` tid, `+4` `k_work_submit` rc, `+8` ISR hit count |
| `0x20068420` | thread name "ours" |
| `0x20068800` | `struct k_thread` (zeroed, 0x200 reserved) |
| `0x20069000–0x20069FFF` | thread stack (4 KiB) |

Flow:
1. **Load** code, k_work + STATUS + name, a zeroed thread object, and the RAM vector table with `devmem load -e`. Verify each.
2. **MPU region 1 XN off:** `RBAR 0xE000ED9C = 0x20002000`. It stays off until reboot, because the thread's code lives in RAM.
3. **Fire:** `VTOR = 0x20068000`, `ISER1 = 1`, `STIR = 32`. `isr_stub` (handler mode) counts the hit and calls `k_work_submit(&work)` (ISR-safe) → returns.
4. **Restore** right away: `ICER1 = 1`, `VTOR = 0x14200`. The vector-table hijack is over; only the work item remains.
5. **sysworkq** runs `work_handler` in thread context: `k_thread_create(0x20068800, 0x20069000, 0x1000, thread_entry, 0,0,0, prio 14, 0, K_NO_WAIT)`, stores the tid, then `k_thread_name_set(tid, "ours")`.
6. **thread_entry:** `HEARTBEAT++`; `k_msleep(1000)`; loop. It is a real Zephyr thread: scheduled, preemptible, visible in `kernel threads`/`kernel stacks`.
7. **Verify:** STATUS = {tid `0x20068800`, submit rc 1, hits 1}; HEARTBEAT rises about 1/s; `kernel threads` lists "ours" at prio 14.
8. **Undo:** reboot. There's no persistence: flash is untouched, and VTOR/MPU/RAM all reset.

From here, `thread_entry` becomes whatever we want: a command mailbox in RAM polled by the thread (the host writes a request word over devmem and the thread executes it), direct mic/PDM, NAND reads via the firmware's own API, live RAM patching of vendor state. All of it calls 1.1.5 functions by address, and all of it is tethered and non-persistent.

## 4. Risks and guards
| risk | effect | guard |
|---|---|---|
| Wrong function address/ABI | fault or assert → reboot | addresses taken from call sites with matching argument patterns; first run is the heartbeat-only payload |
| Thread object overlaps live data | kernel list corruption → fault → reboot | page proven static over 30 s and unreferenced by the image; zeroed before use |
| ISR context misuse | assert → reboot | ISR only calls `k_work_submit` |
| `devmem load` stuck in bypass | shell unresponsive | resend `^X^Q`; worst case reboot |
| Watchdog | reset | thread sleeps 1 s; no busy loops |
| Accidental persistent write | **brick risk** | loader refuses NVMC/UICR/flash/SPU addresses; the payload contains no NVMC access |

## 5. Execution checklist (for the greenlight)
1. Pause the flash dump (port lock), run `tools/usb/payload/build.sh`, then `loader.py spawn` (plan), and review.
2. `loader.py spawn --execute --i-mean-it` and capture the transcript to `dumps/unit-state/`.
3. Confirm "ours" in `kernel threads` and a rising HEARTBEAT. Leave it running or reboot to remove it.
