# RPC mailbox proof (probe-free) — 2026-12-17

**Result: a host-issued RPC called a stock-firmware function and returned the correct value.** A second resident thread we wrote, named `rpc`, polls a RAM mailbox; the host writes an opcode over the USB shell, the thread calls one of a fixed allowlist of read-only firmware functions, and writes the result back. The clearest proof: the RPC battery read is **byte-for-byte identical** to what `battery info` prints.

Builds on [resident-thread-proof.md](resident-thread-proof.md). RAM-only, no probe, no reboot (uptime continuous 72,353,022 → 72,391,082 ms across the run; the earlier `ours` thread kept its heartbeat ticking, 1675 → 1713). Owner-approved.

Transcript: `dumps/unit-state/rpc-mailbox-2026-12-17.txt` (gitignored). Payload: `tools/usb/payload/mailbox.S`; host side: `tools/usb/payload/loader.py {spawn-rpc, rpc}`.

## The allowlist (safe by construction)
The dispatch is a fixed `cmp opcode`/`beq` chain compiled into the payload — **not** a call-any-address primitive. Every target is side-effect-free and justified against a stock shell command whose output we can compare:

| op | firmware function | addr | evidence | mirrors shell cmd |
|---|---|---|---|---|
| 1 | `k_uptime_ticks()` → u64 | `0x74570` | called by the `kernel uptime` handler at `0x16644` (result ×1000 ≫15 → ms) | `kernel uptime` |
| 2 | `k_cycle_get_32()` → u32 | `0x711EE` | called by the `kernel cycles` handler at `0x318A4` | `kernel cycles` |
| 3 | `battery_get(buf, 1)` → 8-byte record | `0x1B10C` | the `battery info` handler (`0x1B1C8`) calls it, then formats `mV/mA/C/%/mAh` | `battery info` |
| other | — | — | returns status `0xBAD0C0DE` | — |

None touches NVMC, UICR, NAND, flash, recording state, pairing, or reset. `battery_get` only reads the bq27427 fuel gauge over I²C (exactly what the shell command does).

## Round-trips (from the transcript)
| call | RPC result | stock shell, same moment | match |
|---|---|---|---|
| uptime #1 | 72,385,316 ms (ticks 2,371,922,061) | `Uptime: 72385502 ms` | ✓ (186 ms apart) |
| uptime #2 | 72,387,956 ms | `Uptime: 72388156 ms` | ✓; RPC delta **2,640 ms** over the 2 s sleep + call overhead |
| cycles #1 | 2,372,030,291 | `cycles: 2372036895 hw cycles` | ✓ (both advancing) |
| cycles #2 | 2,372,050,530 | — | ✓ (> #1) |
| **battery** | **4291 mV, 32 mA, 31 C, 100 %, 222 mAh** | `4291 mV  32 mA  31 C  100%  222 mAh` | ✓ **exact** |
| op 7 (unknown) | status `0xBAD0C0DE` | — | ✓ rejected |

Each round-trip: ~0.15 s (battery 0.24 s). The protocol writes `arg0/arg1` first, then `opcode` last; the thread clears `opcode` on completion and bumps a `seq` counter, so the host can't read a stale result (every reply had `echo == op` and `seq == seq0+1`).

## Mechanism
- **Thread "rpc"** created the same way as "ours": IRQ 32 → RAM vector table → `isr2` (handler mode) → ISR-safe `k_work_submit` → sysworkq runs `work_handler2` → `k_thread_create` (prio 14, 4 KiB RAM stack at `0x2006A000`) + `k_thread_name_set`. `kernel threads` lists `0x20068A00 rpc`, entry `0x2006854B`; `kernel stacks` shows it using 964/4096 B.
- **Mailbox RAM:** REQ `0x20068430` (opcode, arg0, arg1), RES `0x20068440` (status, lo, hi, seq, echo). Payload code at `0x20068500` (240 B), thread object `0x20068A00`. All inside the static `0x20068000–0x2006AFFF` window (never touched by the vendor image).
- **Poll loop:** `k_msleep(50)` between polls, so the thread idles (total execution cycles stayed near 0, usbd_workq/audio threads unaffected, watchdog still fed by the firmware's own threads).

## State / undo
Two resident threads now (`ours`, `rpc`), both harmless pollers. VTOR `0x14200`, ISER1 `0xC00542` restored to baseline; MPU XN left off for the RAM threads. Everything clears on reboot/power-cycle. Nothing persistent written. `dev ver` 1.1.5, mcuboot primary magic good.

## Next
The dispatch allowlist is the safety boundary. Widening it (still read-only) is the natural follow-up: IMU sample (`lsm6dsm`), a config/settings getter, FTL/NAND *status*, or a BLE host query. A write-capable op (PDM capture to a RAM ring, NAND read via the FTL API) would need its own owner go, since it drives real peripherals.
