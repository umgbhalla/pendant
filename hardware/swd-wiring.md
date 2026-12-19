# SWD wiring + flash readiness (our unit, board open 2026-12-17)

Board photo: owner's opened unit, rev FDB568 / CI-X0 MainV. nRF5340 (shielded) + nRF7002 (N7002) wifi, 40 MHz xtal. SWD pads exposed and identified.

## Readiness verdict
Client-level (BLE record/sync/transcribe/Lifelog): WORKING NOW, no hardware, zero risk — proven 2026-12-17.
Own firmware via SWD: GOOD position. The only missing piece is a 1.8 V SWD probe.
- APPROTECT/SECUREAPPROTECT = 0x50FA50FA → debug OPEN (no ERASEALL unlock needed). Rare; most units locked.
- app_secondary (NAND) holds a valid 1.1.5 fallback; full SWD dump is the real brick-insurance.
- Reference fw (COREkunas/RePendant) proven on this exact board.
- One irreversible risk: stock NET-CORE fw is not preserved anywhere → back up both cores + UICR over SWD BEFORE any write.

## Probe
- Best: SEGGER J-Link, or nRF5340-DK as debugger (VTref tracks 1.8 V).
- RePendant used: NXP MCU-Link (CMSIS-DAP), target J6, 10-pin 1.27 mm.
- Budget: Raspberry Pi Pico picoprobe (1.8 V level handling needs care).

## Wiring (from the photo)
```
pendant pad     probe (1.8 V target)
 GND   ───────────── GND
 1.8V  ───────────── VTref     # reference only, NEVER feed voltage in
 SWDIO ──[1kΩ]────── SWDIO
 SWCLK ──[1kΩ]────── SWCLK
 RESET ── x          leave DISCONNECTED (RePendant verified)
```
- Start 125 kHz. DP-IDR read 0x6BA02477 = connected.
- Power probe over USB BEFORE powering target; power pendant from its battery; confirm VTref≈1.8 V (if 3.3 V or unstable, STOP).

## Flash sequence (once wired)
1. tools/swd/backup.py — dump app core 0x0..0x100000, net core 0x01000000+, UICR, FICR → dumps/swd/ + sha256 manifest.
2. Renode sim-check of our image (sim/).
3. Flash own-key MCUboot + app, net-core first per RePendant order (APPROTECT open → read-and-preserve, no recover/erase).
4. Verify readback, confirm USB app + MCUboot recovery enumerate, then remove SWD.
5. Recovery path: docs/archive/history/flashing-runbook.md.
