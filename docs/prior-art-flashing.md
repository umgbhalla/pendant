# Prior art + flashing mechanism (research 2026-12-17: web, repos, axAilotl gist)

What the community has already done, and the concrete route for OUR unit.

## Projects (ranked by usefulness to us)
| Project | What it is | Use to us |
|---|---|---|
| **COREkunas/RePendant** ("OpenPendant") | Working Apache-2.0 **custom firmware** for this exact pendant (nRF5340, Zephyr, NCS v3.4.0) + Android app. fw 0.4.63, app 0.6.62. Local Opus recording to encrypted NAND, BLE to Android, custom recovery, own-key signed USB updates, whisper.cpp. Dev preview. | **The reference build + verified flashing procedure + verified pin map.** Our firmware base. |
| axAilotl/limitless-pendant-firmware + [route gist](https://gist.github.com/axAilotl/04cb12148f6c697e7720d77ef87fbc9e) | Stock fw dumps (1.1.0 slot, 1.1.9/1.1.20 OTA, net-core, bootloader) + a ranked catalog of every route to open firmware. | Ground-truth dumps + the analysis of why SWD is the only reliable route. |
| shade-familiar/limitless-libre | Early open-fw plan, no code yet. "Do not flash." | Low; planning only. |
| andreibondarev/limitful (we forked → umgbhalla/limitful) | Local BLE client (our working client). | Already in use. |

## The "wall" (why you can't just OTA your own app) — axAilotl gist
- App-core MCUboot (80 KiB, 0x0–0x14000, single-bank) **re-validates the app's ECDSA-P256 signature every boot** (MCUBOOT_VALIDATE_SLOT=ON).
- **One vendor key only** (SPKI hash 95126e31…), no dev-key slot, private key never on device.
- Bootloader region is **SPU write-locked** before jumping to the app.
- Serial recovery (red-LED, USB 2fe3:0100, unauthenticated) + the swap path both run *before* the SPU lock → a write primitive there = permanent key rewrite. That's the software attack surface (swap-path/TLV fuzzing, serial-recovery SMP audit, USB fuzzing). Medium odds, not proven.
- Net core (radio) updated via PCD, hash-only → own net-core code boots without SWD, but app stays locked.
- Glitching ECDSA-verify = permanent win but needs ~$300 glitcher + sacrificial units.
- **Conclusion: the only reliable route to arbitrary own-app is SWD** — which needs APPROTECT open.

## Our unit's shortcut
We already read **UICR.APPROTECT = UICR.SECUREAPPROTECT = 0x50FA50FA (debug OPEN)** (docs/our-unit-state.md). So we skip the whole "find a boot bug / glitch / ERASEALL-recover" problem. SWD attaches and programs directly, data preserved. RePendant proves SWD flashing works on this hardware.

## Flashing mechanism (verified by RePendant FIRST_FLASH.md)
**Probe:** NXP MCU-Link in CMSIS-DAP mode (target J6, 10-pin 1.27 mm), or any CMSIS-DAP/J-Link that honors a **1.8 V** target reference. (A ~$4 Pi Pico/picoprobe also works if level-correct.)

**Pads → probe (confirmed on their opened board):**
| Pendant pad | Probe 10-pin | note |
|---|---|---|
| GND | 3 GND | direct |
| 1.8 V | 1 Vref | reference only, **never feed 3.3 V** |
| SWDIO | 2 SWDIO | through 1 kΩ |
| SWCLK | 4 SWCLK | through 1 kΩ |
| RESET | 10 nRESET | left disconnected in their verified setup |

- Start at **125 kHz**. Success = DP IDR read **0x6BA02477** (nRF5340).
- Sequence: verify target + both APs → (we SKIP the destructive recover, APPROTECT is open) → program net boot/provision + signed radio first → program app bootloader + signed app → readback/compare → verify USB app + MCUboot recovery enumeration → power down → remove SWD.
- probe-rs 0.32.0 failed at net core for them; expect to use nrfjprog/nrfutil or OpenOCD/pyocd per-core.

## Build (RePendant BUILDING.md)
- **nRF Connect SDK v3.4.0** + matching toolchain (note: newer than stock's ~v2.6/Zephyr 3.5.99). Own MCUboot signing keys. Board defs: `independent_firmware/boards/openpendant/open_pendant`.
- Android: JDK17, SDK35, NDK 30.0.14904198, CMake 4.2.1, Gradle 8.9; your own debug signing key.

## Verified hardware pin map (RePendant HARDWARE.md — supersedes our Omi-derived guess)
Button P1.05 (active low) · LED R P0.26 G P0.27 B P0.25 (PWM 500µs) · PDM mic CLK P0.04 DIN P0.05 en P1.01 · I²C SDA P1.06 SCL P1.14 · gauge BQ27427 @0x55 · IMU @0x6A (LSM6DSM-family) · NAND SPI SCK P1.08 MOSI P1.09 MISO P1.10 CS P1.15 aux P1.07 · NAND Micron 2C35, 4 Gbit/512 MiB (layout uses ~170 MiB).

## Status / gaps
- Full stock restore is **unproven** by anyone (net-core firmware not preserved). Keep a backup, keep SWD recovery available.
- grok live-search pass for X/Discord intel appended below.

## grok live search (2026-12-17)

Error: Internal error: {
  "message": "API error (status 402 Payment Required): Grok Build usage balance exhausted",
  "http_status": 402
}
[exit 1]
