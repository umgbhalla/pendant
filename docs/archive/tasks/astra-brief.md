# astra task — 1.1.5 parity + own-firmware build/flash plan

> **Historical task brief (archive).** Superseded by current trackers in [GOAL.md](../../../GOAL.md) and [docs/README.md](../../README.md).

Owner umgbhalla, legit RE of owner's own Limitless Pendant (nRF5340/Zephyr/MCUboot). You plan + statically analyze; another agent owns the live device + simulation.

Read first: CLAUDE.md, docs/reference/our-unit-state.md, docs/archive/exploit/prior-art-flashing.md, docs/reference/firmware-re.md, docs/reference/ble-protocol.md.

Verified facts (owner's unit): fw 1.1.5; UICR.APPROTECT=SECUREAPPROTECT=0x50FA50FA (SWD debug OPEN → no ERASEALL); MCUboot app slot @0x14000 (magic 0x96f3b83d, hdr 0x200, reset 0x35011); app_secondary on NAND = valid 1.1.5 fallback; net_secondary empty. Reference custom fw: COREkunas/RePendant (OpenPendant, Apache-2.0, NCS v3.4.0) — verified SWD proc + pin map. BLE field numbers in docs are from 1.1.20; our unit is 1.1.5, confirm parity.

## Deliver → docs/archive/history/astra-firmware-plan.md, then open a PR to umgbhalla/pendant from a branch

1. **1.1.5 parity**: statically analyze the 1.1.5 app image — github axAilotl/limitless-pendant-firmware, file usb-shell-dumps/pendant-1.1.5-signed-app-0x14000-0x93D43.bin. Confirm BLE command numbers (6 set-time, 7 delete, 8 mode, 14 device-info, 21 status, 17/18 rec, 26 led, 15 unpair) + GATT handler table vs the 1.1.20-derived docs. Note deltas. Tools: strings, arm-none-eabi objdump, Ghidra headless if present; else give the exact recipe. UUIDs 632de001/e002/e003 appear as Zephyr 128-bit structs near 0x93255.

2. **Own-firmware build+flash plan for OUR unit**: exact ordered steps to build own-key MCUboot + app on NCS v3.4.0 (board defs from RePendant independent_firmware/boards/openpendant), partition layout (single internal app slot @0x14000 + NAND secondary), net-core handling, and the SWD flash sequence exploiting APPROTECT-open (read-and-preserve, NO recover/erase; DPIDR 0x6BA02477 @125kHz). Extend docs/archive/history/flashing-runbook.md (written in parallel — don't duplicate).

Concrete: addresses, offsets, paths, commands. No filler. End final message: REPORT: <2-3 lines + PR url>.