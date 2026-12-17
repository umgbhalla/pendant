# Resident-thread proof (probe-free) — 2026-12-17

**Result: a Zephyr thread we wrote, named `ours`, is resident and scheduling on our stock 1.1.5 unit.** It was created through the firmware's own kernel (`k_work_submit` → `k_thread_create` → `k_thread_name_set`) from code loaded into RAM over the USB shell. No probe, no flash, UICR, NVMC or NAND write, and no reboot. Owner-approved.

Transcript: `dumps/unit-state/resident-thread-2026-12-17.txt` (gitignored). Tools: `tools/usb/payload/` (`spawn_thread.S`, `build.sh`, `loader.py`, `fw115_symbols.py`). Plan and addresses: [payload-loader-plan.md](payload-loader-plan.md).

## Evidence
| check | result |
|---|---|
| STATUS `0x20068414` | tid **`0x20068800`**, `k_work_submit` rc **1** (queued), ISR hits **1** |
| `kernel threads` | `0x20068800 ours`, priority 14, entry `0x2006824B` (our `thread_entry`), state *suspended* = sleeping in `k_msleep` (timeout ticks counting down) |
| `kernel stacks` | `0x20068800 ours (real size 4096): unused 3996, usage 100 / 4096 (2 %)` |
| HEARTBEAT `0x20068410` | 3 right after spawn → **17 → 19 over 2.1 s → 22 three seconds later** (~1/s, i.e. `k_msleep(1000)` working) |
| health | `dev ver` 1.1.5 0e21a768aec0; battery 91 %; uptime 70,686,091 ms (continuous since the RAM-exec proof's 69,785,915: **no reboot**); mcuboot primary 1.1.5 magic good |
| registers after | VTOR `0x14200` (baseline), NVIC ISER1 `0xC00542` (baseline), MPU_CTRL `0x5`; MPU region 1 RBAR `0x20002000` (**XN deliberately left off**: the thread executes from RAM, so restoring XN would fault it and reboot. A reboot restores it anyway.) |

## What ran
1. Word-loaded (verified by readback) into `0x20068000–0x20069FFF`: the 140-B payload at `0x20068200`, `struct k_work` at `0x20068400`, STATUS/HEARTBEAT, the name "ours", a zeroed `struct k_thread` at `0x20068800`, and a RAM vector table at `0x20068000` (IRQ 32 → `isr_stub`).
2. MPU region 1 XN off; VTOR → RAM; IRQ 32 enabled and pended via STIR. `isr_stub` (handler mode) called the ISR-safe `k_work_submit` (`0x50288`); then ICER1 and VTOR were restored.
3. sysworkq ran `work_handler` in thread context: `k_thread_create` (`0x4F0BC`) with a 4 KiB RAM stack and prio 14, then `k_thread_name_set` (`0x4EB84`). The ISR never creates threads, which matters because `CONFIG_ASSERT=y`.
4. `thread_entry`: `HEARTBEAT++; k_msleep(1000)` (`0x67220`), forever.

## Learned on the way
- **`devmem load` is unusable for bulk loads on 1.1.5.** In bypass mode the shell consumes about one character per poll: 64-char writes landed 1 char, single chars at 2–4 ms landed about half, and 20 ms/char was exact (about 25 B/s). Plain `devmem <a> 32 <v>` writes (about 74 B/s, verified by readback) are faster, so `loader.py` now uses them. The first attempt aborted cleanly on the byte-count check before anything was fired.
- The kernel accepts a thread object and stack in arbitrary free RAM. There's no MPU stack guard on this build.

## State now / undo
The `ours` thread keeps running until reboot (sleeps 1 s and bumps a counter, harmless). To remove it, along with the XN change: reboot or power-cycle. Nothing persistent was written.

## Next
Replace `thread_entry` with a RAM mailbox loop (the host writes a request word over devmem, the thread calls 1.1.5 functions and writes results back). That gives a general tethered RPC into the vendor firmware: mic/PDM, NAND via the FTL API, BLE host calls.
