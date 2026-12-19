# Our unit — live state (read 2026-12-17 over USB shell devmem, read-only)

> **Historical stock snapshot (2026-12-17).** Values describe the as-received stock 1.1.5 unit before replacement; current state is in [GOAL.md](../../GOAL.md).

Device CEEC651DF709FDA6, fw 1.1.5, nRF5340. All values read with `devmem <addr> 32` on the Zephyr shell.

## App-core MCUboot image (internal flash)
| addr | value | meaning |
|---|---|---|
| 0x14000 | 0x96f3b83d | MCUboot image magic (IMAGE_MAGIC) — app slot starts here |
| 0x14004 | 0x00000000 | load_addr 0 |
| 0x14008 | 0x00000200 | header size 512 → vector table at 0x14200 |
| 0x1400c | 0x0007faac | ~image size (523948) |
| 0x14200 | 0x200359e0 | initial SP (RAM) |
| 0x14204 | 0x00035011 | reset vector (entry 0x35010, thumb) |

## Debug protection — UNLOCKED on this unit  ⬅ key finding
| addr | value | meaning |
|---|---|---|
| UICR.APPROTECT 0x00FF8000 | 0x50FA50FA | **HwDisabled → SWD debug OPEN** |
| UICR.SECUREAPPROTECT 0x00FF801C | 0x50FA50FA | **HwDisabled → secure debug OPEN** |
| 0x00FF8004 / 0x00FF8020 | 0xFFFFFFFF | erased UICR words |

0x50FA50FA is Nordic's documented "unprotected" token (nRF5340 Product Spec; nRF Connect SDK device-protection guide). axAilotl's archived units had APPROTECT *armed* and needed CTRL-AP ERASEALL (wipes flash/RAM/UICR) to open debug. **Ours is already open** — a probe attaches and programs directly, no erase, data preserved. Likely a dev/engineering unit (also explains the wide-open shell: flash/ftl/crypto/devmem).

## FICR
| addr | value |
|---|---|
| FICR base 0x00FF0000 | 0xfba0f82c |
| FICR.DEVICEID[0] 0x00FF0204 | 0xf709fda6 |
| FICR.DEVICEID[1] 0x00FF0208 | 0xceec651d → device id CEEC651DF709FDA6 ✓ |

## Backups captured (dumps/unit-state/, gitignored)
- mcuboot slots: app_primary(id5)=1.1.5+0 522924 magic good; **app_secondary(id3)=1.1.5+0 522924 (valid fallback copy on NAND)**; net_secondary(id9)=76.118.7+489036 size 0 (empty).
- crypto device pubkey (P-256): BI1dH964J4UCAYdbNsqF7KfNAFKTO8k9z3V+PwARxbAUc4Pa6y7eiZY/fOse7USAJ2lR/VJp0GhzyU+7N/l2kHQ= ; no server key (audio encryption off → plaintext).
- config list (vad 5000ms, led 78, allow_recording_on_usb false, sync_mode 0, …), bt keys, FTL journal (2048 blocks, log2_ppb=6), flash status (chips 02+04 good, 01+03 Err -3).
- Full flash image backup still pending a SWD probe (proper brick-insurance) — see docs/archive/history/flashing-runbook.md.

## Side note
The BLE verify test (set_time + get_status) started a recording session (log: "Recording state set to RECORDING", session 255) and bonded this Mac (FC:B2:14:3C:E3:A9, level 2, bonded:1). Harmless — records to flash as normal.

## Flashing mechanism (this unit)
1. **Stock boot:** App core MCUboot @0x0 verifies app @0x14000 against vendor ECDSA-P256 key → boots. Net core B0N → net app (SHA-256 only).
2. **Custom firmware via SWD (full control, works here):** attach probe to SWD pads (APPROTECT disabled → direct access, no ERASEALL). Program our own-key MCUboot at 0x0 (or our app directly). Then our-signed/unsigned apps boot. Reference: refs/axAilotl.../bootloader/ours (overlay, mcuboot-rev2.conf, install-ours.tcl, our EC256 key).
3. **Custom firmware without a probe (limited):** mcumgr/SMP over USB (recovery 2fe3:0100) or BLE (SMP service 8d53dc1d) uploads images, but app core rejects non-vendor-signed → only vendor-signed app downgrades or net-core code (hash-only). No arbitrary own-app without SWD.
4. **Dump for Ghidra:** devmem word reads of 0x14000..0x100000 (slow over shell; fast with the probe once attached). 1.1.5 image also in refs/axAilotl.../usb-shell-dumps.

## Hardware to get
SWD debugger: SEGGER J-Link, an nRF5340-DK used as debugger, or a ~$4 Raspberry Pi Pico flashed with picoprobe/CMSIS-DAP. Wire SWDIO, SWCLK, GND, VTref(1.8V) to the pendant SWD pads (AD-board, see refs/axAilotl.../hardware/f939-pcb photos). Tools: pyocd / nrfutil / OpenOCD. Build: NCS ~v2.6.x (Zephyr 3.5.99).
