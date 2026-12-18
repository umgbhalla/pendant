# Read-only NAND ID probe build + resolved pin map (2026-12-18)

Status: **built and compiled offline; hardware run pending closure of the
60-minute capture bench** (device shell lock held by bench; no device flash yet).

## Authoritative pin map (COREkunas RePendant driver + hardware docs)

- Bus: external SPI NAND on **SPIM4 `spi@a000` @ `0x5000a000`**, mode 0,
  MSB-first, 125 kHz, direct HAL (no Zephyr SPI driver; `CONFIG_SPI=n`,
  `CONFIG_NRFX_SPIM4=n`, `spi@a000` disabled).
- SCK `P1.08` (40), MOSI `P1.09` (41), MISO `P1.10` (42).
- Aux `P1.07` (39): **output HIGH only, never LOW**; preload latch high before
  direction; keep high through teardown. Role unresolved (likely rail enable).
- CS array index 0..3 = **P1.13 (45), P1.15 (47), P1.11 (43), P1.12 (44)**;
  inferred chip 01=P1.13 (bad), 02=P1.15 (good), 03=P1.11 (bad), 04=P1.12
  (good), matching stock `01/03 Err -3`, `02/04 Good`.
- Rejected guesses: SCK P1.07/MISO P1.08; "IMU IRQ P1.13"/"IMU enable P1.12"
  are actually NAND CS0/CS3; old "I2C SDA P1.15" is NAND CS1. Real I2C1 =
  P1.06/P1.14; moment active pins (button P1.05, RGB P0.26/27/25, PDM P0.04/05
  + P1.01, Wi-Fi P0.12-18/23/31) do not overlap.

## Probe implementation (`firmware/moment/src/nand_probe.{h,c}`)

- Shell `nandprobe`: one-shot latch; checks NAND pins are reset-idle inputs
  first; preloads all CS high then output; preloads aux P1.07 high then output
  and waits 5 ms; direct SPIM4 EasyDMA with erratum-135 workaround.
- **Only command in binary/source: `READ ID 0x9F 00 00 00`** on each CS, 3
  confirmations; reports raw 4-byte ID per CS, consistency, and
  `matched_micron_2c35`. No WREN/WRDI/SET FEATURE/PROGRAM/LOAD/ERASE/ARRAY
  READ/RESET commands exist.
- Teardown: all CS high, SPIM STOP + bounded STOPPED check, disable/verify
  disable, disconnect pins/buffers, erase RX DMA buffer, restore bus pins default;
  aux stays HIGH; STOP fault leaves pins isolated with CS high and no blind retry.
- Offline build with moment clean profile: raw 504,208 B / signed 504,358 B,
  FLASH 60.95% / RAM 317,916 B (70.56%), `imgtool verify` OK digest
  `26910db231abb0e6aee7c1c6008244dbc87d00a27c387033c0411f3aff130cd6`;
  build log `build/moment-fw/build-nandprobe-2026-12-18.log`; artifact preserved
  at `build/moment-fw/moment.signed.bin`.
- Later offline rebuild (after simulator/review fixes to power FSM/main):
  raw 504,556 B / signed 504,706 B, FLASH 60.99% / RAM 317,916 B (70.56%),
  digest `2f9510fe8a37c9a89c93fad59412aee9ab9b1003cb94bea512378d836413013f`;
  preserved `build/moment-fw/moment.signed.bin`.
- Next: after 60-minute bench finishes, flash this signed moment app through
  unchanged loader recovery, run `nandprobe` once, record per-CS ID results
  (expected 02/04 `.. 2C 35`), then plan owner-approved raw backup before any
  scratch erase/program.
