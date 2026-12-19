# Hardware capabilities and pin truth

Status: **verified hardware baseline** (2026-12-19). `[VERIFIED]` means observed
on the owned desk unit; `[UNVERIFIED]` means not yet proven. Evidence links are
in [evidence/README.md](evidence/README.md).

## 1. Silicon and peripherals

| Subsystem | Hardware / connection | Status |
|---|---|---|
| SoC | Nordic **nRF5340** QKAA aQFN94: app Cortex-M33 128 MHz (~1 MB flash, 512 KB RAM), net Cortex-M33 64 MHz (256 KB flash, 64 KB RAM), Zephyr 3.5.99 / NCS 3.4.0 | `[VERIFIED]` |
| Wi-Fi combo | **nRF7002** present over QSPI (power/QSPI/RPU verified in full & power images) | `[VERIFIED]` component; not integrated in clean moment firmware |
| BLE | nRF5340 net-core BLE 5.4 HCI; our B0N-signed controller image 126,244 B | `[VERIFIED]` in full/power images; not in clean moment image |
| Mic | PDM single data path: CLK **P0.04**, DIN **P0.05**, enable **P1.01**; 16 kHz/16-bit mono; fixed-point Opus CELT 24 kbit/s, 20 ms frames | `[VERIFIED]`; second mic/I²S unverified |
| RGB LED | PWM0: R **P0.26** (CH0), G **P0.27** (CH1), B **P0.25** (CH2), 500 µs period | `[VERIFIED]` |
| Button | **P1.05** active-low, input + pull-up; also MCUboot recovery entrance (`io_detect_pin`) | `[VERIFIED]` |
| IMU | **LSM6DSM/LSM6DSL-family**, I²C1 addr **0x6A**, WHO_AM_I `0x6A`; SDA **P1.06** / SCL **P1.14** shared with gauge | `[VERIFIED]` identity + streaming; exact variant unconfirmed |
| Fuel gauge | **BQ27427** @ I²C1 **0x55**, read-only register access; 245 mAh Grepow 373026 cell (3.8 V nominal) | `[VERIFIED]` read-only; charger IC/VBUS GPIO mapping unverified |
| External NAND | **2 × 512 MiB Micron 2C35** SPI NAND dies: CS1 **P1.15**, CS3 **P1.12**; SCK P1.08, MOSI P1.09, MISO P1.10, aux P1.07 HIGH only; 4 KB page, 64 pages/block, 2048 blocks/die | `[VERIFIED]` IDs/UIDs/selected rows; scratch/ring not written |
| USB | USB-C: power + CDC-ACM shell; own loader USB ID `2FE3:0110`, clean moment app `2FE3:0113` | `[VERIFIED]` |
| Shell/SPIM/I²C debug | Stock shell had `devmem`, `flash`, `ftl`, `imu`, etc.; clean moment has only product/test shell commands | `[REFERENCE]` / see `reference/` |
| Haptic / speaker / RTC | **P0.25 is blue LED, not haptic**; no verified speaker, haptic motor or battery-backed RTC | `[UNVERIFIED]` — do not drive guessed pins |

Internal-flash layout: loader `0x0..0x14000` (own MCUboot, **53,672 B**, sha256
`fee2b4dc…d010`), app slot `0x14000..0xDE000` (single slot), audio/marks/etc.
as recorded in build scripts; frozen recovery full-app image
`build/custom-fw/build/src/zephyr/zephyr.signed.bin` (824,588 B signed) and
power image `build/power-fw/build/src/zephyr/zephyr.signed.bin` (264,943 B
signed). Clean moment image is **511,008 B signed / 510,856 B raw** (digest
`7ea79dd5…c73ad`), RAM 396,996 B (88.11%); test images:
`build/moment-ux-test-fw/moment.signed.bin` (518,204 B signed) and combined
UX+IMU `build/moment-imu-test-fw/moment.signed.bin` (531,259 B signed; FLASH
64.20% / RAM 88.63%). Never publish vendor binaries; `build/` gitignored.

## 2. IMU verification summary (2026-12-19)

- I²C write/read/soft reset verified; registers reset to defaults; 104 Hz
  accel ±2 g / gyro ±250 dps / temperature works. Temperature ~28.1 °C.
- FIFO data: FIFO continuous mode with gyro+accel at 104 Hz produced 624
  words = **104 sets in 1000 ms**; multi-byte FIFO read (12 bytes from 0x3E)
  returns six little-endian words in order **GX, GY, GZ, AX, AY, AZ**;
  `imu rr 0x3E 12` confirmed the burst layout.
- `imu record 30` (FIFO batch, 100 ms drains, 300 LED updates): **3,104
  samples, 0 overruns**, sequence contiguous; static baseline ~(`-30, +5,
  +1031`) mg, |a| ≈ 1031 mg, die temp 28.04 °C ±0.02 °C.
- Motion 30 s recording: 1,818/3,104 samples flagged moving; accel/gyro peak
  clipped at ±2 g / ±250 dps (37 accel, 101 gyro near full-scale); 216 distinct
  LED colours tracked orientation.
- Static gyro bias measured ≈ **−2.4 dps on Y**, small X/Z offsets; needs
  zero-rate calibration before gyro-derived maths.
- Embedded tap/wake/6D/tilt register configuration and monitor commands exist
  in test firmware; hardware validation incomplete (thresholds still to tune).
- **No IMU interrupt GPIO found**: 1 s DRDY pulse scan saw transitions only on
  I2C pins P1.06/P1.14 (from battery polling); INT1/INT2 are unverified/not
  readable via GPIO. Low-power wake must use verified wiring or bounded polling.
- I²C bus is shared with BQ27427 at 100 kHz standard; IMU supports up to
  400 kHz Fast Mode (test before changing bus speed).

## 3. NAND / storage truth

- Read-only one-shot ID probe: CS1 P1.15 and CS3 P1.12 return Micron `2C35`
  (`00 00 2c 35`), CS0 P1.13/CS2 P1.11 return zeros; unique-ID OTP pages read on
  both with distinct UIDs; feature B0 restored/verified.
- Selected raw pages (rows 0, 63, 64, 65536, 131071) backed up twice via
  `nandread`/`nand_read_backup.py` into private gitignored `dumps/nand-readonly/`
  (status=0x00 ecc=0 config=0x10 clean=1; CS1 non-blank, CS3 sampled rows blank).
- `nand_ring` and bounded single-block driver are host-sim verified; gated
  `nandscratch` command is compile-checked only (CS3 block 0 build signed
  517,083 B / RAM 91.99%), **not flashed/executed; no erase/program on device**.
- Full 2×512 MiB dump needs higher SPIM4 clock + binary USB CDC bulk (planned).

## 4. Power / battery + limits

- BQ27427 read-only poll (voltage/flags/current/SoC/temp); charging measured
  ~+88–89 mA at 33–34 °C; clean power profile 264,943 B signed, 32.01% flash /
  38.57% RAM; LED full green adds no measurable slope beyond noise.
- 245 mAh cell is small: continuous 24 kbit/s audio runtime is not yet measured
  to a verified target; 8 h/24 h are goals until bench data exists.
- Stock loader/pin reality: holding the button during reset enters loader
  recovery (`CONFIG_BOOT_SERIAL_ENTRANCE_GPIO=y`), blocking true System-OFF
  button wake; `RESETREAS` showed `resetpin=1` after a very-long physical hold,
  confirming hardware reset-pin behaviour.
- Exact stock charger IC/VBUS-detect GPIO unverified; USB `usb_enable()` policy
  and battery thresholds remain planned work.

## 5. Related evidence

- [evidence/ux-imu-test-firmware-2026-12-19.md](evidence/ux-imu-test-firmware-2026-12-19.md)
- [evidence/gapfree-continuous-capture-2026-12-18.md](evidence/gapfree-continuous-capture-2026-12-18.md)
- [evidence/button-physical-test-2026-12-19.md](evidence/button-physical-test-2026-12-19.md)
- [evidence/nand-readonly-probe-2026-12-18.md](evidence/nand-readonly-probe-2026-12-18.md),
  [evidence/nand-readonly-backup-2026-12-18.md](evidence/nand-readonly-backup-2026-12-18.md),
  [evidence/nand-ring-sim-2026-12-18.md](evidence/nand-ring-sim-2026-12-18.md),
  [evidence/nand-bounded-driver-sim-2026-12-18.md](evidence/nand-bounded-driver-sim-2026-12-18.md)
- Original hardware research is preserved as a dated reference in
  [archive/history/hardware-research-2026-12-18.md](archive/history/hardware-research-2026-12-18.md);
  verified IMU additions are in this document and the evidence above.
