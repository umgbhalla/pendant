# Read-only NAND ID probe build + resolved pin map (2026-12-18)

Status: **DONE — read-only hardware probe + unique-ID content/distinctness
check executed 2026-12-18 — no array erase/program/load/write commands issued.**
Unique-ID page access switches feature register B0 to `0x40` (`SET FEATURE`)
and restores the exact original B0 value with readback verification (`restored=1`).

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
## Hardware run (2026-12-18, after 60-min bench completion)

- First combined build (ID-only probe + fixes) raw 504,556 B / signed 504,706 B
  digest `2f9510fe…013f` uploaded 42.8 s; executed ID probe (logs below).
- Then UID-enabled probe build raw **505,496 B** / signed **505,646 B**,
  `imgtool verify` OK digest
  `d397f617bd50924dcde3b5ab411882db5d5537209051b968e95a257c4f6e60cb`;
  flashed through unchanged loader `2FE3:0110` in 43.0 s, re-enumerated USB
  `2FE3:0113` “Pendant Moment”; artifact preserved
  `build/moment-fw/moment.signed.bin`. Loader unchanged `fee2b4dc…d010`.

```text
$ nandprobe
NANDPROBE_BEGIN mode=read_only id=0x9F unique_id_otp; no array erase/program/load/write; feature B0 restored+verified; one-shot
NANDPROBE cs=0 pin=P1.13 rc=0 id=00 00 00 00 consistent=1 matched_micron_2c35=0
NANDPROBE cs=1 pin=P1.15 rc=0 id=00 00 2c 35 consistent=1 matched_micron_2c35=1
NANDPROBE cs=2 pin=P1.11 rc=0 id=00 00 00 00 consistent=1 matched_micron_2c35=0
NANDPROBE cs=3 pin=P1.12 rc=0 id=00 00 2c 35 consistent=1 matched_micron_2c35=1
NANDPROBE_UID cs=1 pin=P1.15 rc=0 copy=0 restored=1 uid=665793926269a003ff00ff00ff00ff00
NANDPROBE_UID cs=3 pin=P1.12 rc=0 copy=0 restored=1 uid=66579312226aa063ff00ff00ff00ff00
NANDPROBE_DONE rc=0 entered_bus=1 stopped=1 aux_high=1 bus_released=1 unique_distinct_cs1_cs3=1 one_shot=1
$ state → capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF ...
$ hwprobe → button P1.05 ready=1 pressed=0 active_low=1; rgb pwm0_ready=1
$ netstatus → net ipc magic=0x4e455431 (NET1) count=33
```

- Result: **CS1 P1.15 (chip 02) and CS3 P1.12 (chip 04) both respond
  consistently with Micron `2C35`**; CS0 P1.13 / CS2 P1.11 return all-zero,
  matching stock chip 02/04 good vs 01/03 failed pattern.
- **Unique-content check passed:** both UID pages yielded valid complement
  copies (`0x04/0x00` first bytes; XOR of first/second 16 bytes = all FF) with
  **different unique IDs** (`unique_distinct_cs1_cs3=1`), so CS1 and CS3 are two
  distinct addressable 512 MiB Micron devices (not aliases); each ID `2C35` is
  4 Gbit/512 MiB per datasheet, giving two distinct good dies accessible
  (raw capacity check still needs array backup/ownership before writes).
- Feature register restored and readback-verified on both (`restored=1`); no
  array erase/program/load/write issued; teardown clean
  (`stopped=1 aux_high=1 bus_released=1`), app healthy and idle.
- Raw logs: `build/moment-fw/nandprobe-hardware-2026-12-18.log` (ID-only build),
  `build/moment-fw/nandprobe-uid-hardware-2026-12-18.log` (UID build).
- Remaining before any scratch erase/program: read-only raw array backup (full
  512 MiB dies need a faster binary USB bulk path than shell hex; sample
  metadata/page backup + host verifier can precede full dump), bounded raw
  driver with range guard `[SCRATCH_BASE,+LEN)` only, then single-block scratch
  test. No NAND erase/program has been issued; loader untouched.
