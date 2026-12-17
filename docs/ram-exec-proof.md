# RAM code execution proof (probe-free) — 2026-12-17

**Result: our own code executed on the app core of our stock 1.1.5 unit, from SRAM, over the USB shell only. The device did not reboot, and every register touched was restored.** No flash, UICR, NVMC or NAND was written.

Owner-greenlit test. Reproduce with `tools/usb/ram_exec_proof.py`. Full transcript: `dumps/unit-state/ram-exec-test-2026-12-17.txt` (gitignored).

## What ran
A 16-byte Thumb stub at `0x20068200` (assembled with arm-zephyr-eabi-as, cortex-m33):
```
4801      ldr  r0, [pc,#4]   ; r0 = 0x20068300 (marker)
4902      ldr  r1, [pc,#8]   ; r1 = 0xC0DE1234
6001      str  r1, [r0]
4770      bx   lr            ; exception return
20068300  .word marker
c0de1234  .word magic
```

## Steps (all `devmem` from the shell; the shell thread is secure + privileged)
| step | write | check |
|---|---|---|
| pick RAM | page `0x20068000`: static across three samples 10 s apart, random power-up contents, no aligned literal refs from the 1.1.5 image within ~12 KiB. The image's live buffers end around `0x2004F5FF`. | – |
| stub + marker | 4 words @ `0x20068200`, marker `0x20068300` = 0 | readback ok |
| RAM vector table | 85 words (16 + 69 IRQs) copied from flash `0x14200` to `0x20068000`; entry 16+32 (IRQ 32 = EGU5, NVIC-disabled) = `0x20068201` | all 85 verified, and the flash table matched live |
| MPU | region 1 RBAR `0xE000ED9C`: `0x20002001` → `0x20002000` (XN off; RNR was already 1) | readback ok |
| VTOR | `0xE000ED08`: `0x14200` → `0x20068000` | readback ok |
| trigger | NVIC_ISER1 `0xE000E104` = 1, STIR `0xE000EF00` = 32 | – |
| **marker** | – | **`0x20068300` = `0xC0DE1234` → CODE RAN** |
| restore | ICER1 = 1, VTOR = `0x14200`, RBAR = `0x20002001` | VTOR/RBAR/ISER1 back to baseline |
| health | – | uptime 69775716 → 69785915 ms (**no reboot**), `dev ver` 1.1.5, battery 84 %, mcuboot primary good, all threads present |

## Why it works (from `dumps/unit-state/spu-mpu-probe-2026-12-17.txt`)
SPU RAMREGION[1..63] = `0x17` (secure RWX, unlocked). The only execute gate was Zephyr's MPU region 1 XN bit, and Zephyr doesn't reprogram the MPU at runtime on this build (regions 2–3 are empty). See [probe-free-control.md §4](probe-free-control.md).

## What this means
- We can run arbitrary app-core code while tethered over USB, with no probe, no key and no flash write. Undo = reboot.
- Next: a real payload loader (bulk RAM write; `devmem load` once `optind` is reset), a payload calling 1.1.5 functions at known addresses (e.g. `k_thread_create`) to run a persistent-until-reboot thread, and the watchdog (`watchdog@18000`) kicked by long-running payloads.
- Still impossible this way: persistence across reboot (the loader verifies the vendor signature; loader flash is SPU-locked) and net-core flash access.
