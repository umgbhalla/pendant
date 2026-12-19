# Hardware + tooling research notes (2026-12-18)

> **Historical research (2026-12-18).** Hardware truth has been updated by device probes and IMU bring-up; use [hardware-capabilities.md](../../hardware-capabilities.md) and [evidence/README.md](../../evidence/README.md) for verified current facts.

> Quick verify note: `build/` contains only our own artifacts; no vendor
> binaries/dumps committed. External facts below are research leads, not
> claims of our unit until probed.

Read-only local + web research via local subagent (`opencode-go/deepseek-v4.1-flash`);
no hardware touched. Labels: **[HIGH]** primary/local evidence, **[CLAIM]**
community/field-reported, **[SPEC]** inference/unresolved. Verify on our unit
before using for destructive work.

## External SPI NAND
- **[HIGH]** ID `2C35` = Micron **MT29F4G01ABBFD / MT29F4G01ABBFD12**, M70A
  family, SLC SPI NAND, **4 Gbit = 512 MiB**, 1.8 V, 4352 B page (4096+256
  spare), 64 pages/block, 2048 blocks, 8-bit/512 B ECC; single-die part.
  Sources: https://spiflash.readthedocs.io/en/latest/chips/2c35-nand.html ,
  https://www.farnell.com/datasheets/3151594.pdf .
- **[HIGH]** Stock FTL reports `num_blocks=2048`, 4 KiB page, 64 pages/block =
  **512 MiB** — matches one device, not four 4 Gb packages. RePendant qualifies
  only chip 02 / CS **P1.15** with ID `2C35` (512 MiB, 170 MiB region enabled).
- **[SPEC]** Stock "chip 01..04" are four CS/probe slots; 01/03 `Err -3`, 02/04
  good. Most likely only populated/usable die(s) on some CS (or footprints/variant
  selects); exact fitted suffix/package and whether chip 04 is a real second
  device remain unverified until our read-only `nandprobe`.
- **[HIGH]** Resolved pin map (RePendant driver+docs): SPIM4 `0x5000a000`, SCK
  `P1.08`, MOSI `P1.09`, MISO `P1.10`; aux `P1.07` output **HIGH only**; CS array
  `{P1.13, P1.15, P1.11, P1.12}` = chip 01..04; chip 02 = P1.15 active/good.
- **[SPEC]** P1.07 role unresolved (likely rail/load-switch enable/supply gate);
  never drive LOW.

## IMU / haptic / LEDs / button / power
- **[HIGH]** IMU is on **I2C1 SDA P1.06 / SCL P1.14, addr 0x6A**, WHO_AM_I
  `0x0F` returns `0x6A` (LSM6DSM/LSM6DSL family; exact variant unconfirmed);
  RePendant only does one-shot ID probe, no motion qualification. No verified
  IMU interrupt/enable pin; “IMU IRQ P1.13 / enable P1.12” guesses are NAND CS0/CS3.
- **[HIGH]** RGB LED = red `P0.26`, green `P0.27`, blue `P0.25` (PWM0 CH0/1/2,
  500 µs period); button `P1.05` active-low; PDM mic CLK `P0.04`, DIN `P0.05`,
  enable `P1.01` high: `refs/COREkunas__RePendant/docs/HARDWARE.md`,
  board DTS.
- **[HIGH]** **P0.25 is blue LED, not haptic.** No public/original hardware
  proof of a haptic motor or verified pin; Limitless Pendant 2 (newer product)
  advertises linear haptic — do not assume original unit has one.
- **[HIGH]** Gauge BQ27427 @ I2C 0x55; **245 mAh** cell, FCC filing
  `2BL99-LSPT01` lists battery **Grepow 373026, 3.8 V nominal, 245 mAh**, USB-C
  charged: https://fccid.io/2BL99-LSPT01 , https://fcc.report/FCC-ID/2BL99-LSPT01 .
- **[SPEC]** External charger IC/PMIC model, charger-status GPIO, VBUS-detect
  GPIO, any hardware rail control pins are not publicly identified; Omi guesses
  (`PWR=P0.05`, `BatADC=P0.06`, `Charge=P0.07`) conflict/unverified. Local note:
  possible `USBREGSTATUS.VBUSDET` or gauge charging state; untested.
- **[CLAIM]** PCB revisions observed: AD-Board V3.2, Main Board V3.2 (24-0827),
  V3.7 (24-0927); RePendant warns wiring may vary by revision.
- **[HIGH]** No coin cell / battery-backed RTC; time is host/BLE-set + uptime
  RTC domain. Stock shell has `date get`, `time uptime`, `time synced`; BLE
  `SetCurrentTime`.

## Button wake / loader / tooling
- **[HIGH]** Our custom loader enables button-entered recovery
  (`CONFIG_BOOT_SERIAL_ENTRANCE_GPIO=y`, alias button P1.05 active-low) plus
  retention `GPREGRET1` boot mode for shell `recovery`; held button at reset
  enters loader `2FE3:0110`, blocking true System-OFF button wake-to-app.
- **[CLAIM]** RePendant implements only System-ON low-power standby with GPIO
  wake, not full System-OFF; stock field report button recovery gesture short
  press then long hold until red LED (timing needs reproduction).
- **[HIGH]** Community/local simulation: local Renode 1.17.1 nRF5340 app-core
  platform (`sim/`) does CPU/flash/RAM/vector boot only (no NAND/CryptoCell/
  gauge/IMU/PDM/net/Wi-Fi/regulators); local Unicorn loaders, pure-C host
  `nand_ring`/FSM tests; RePendant runs host-fake C/Python tests (does not prove
  radio/durability/scheduling); no public full Pendant firmware emulator found
  (essedev phone-side fake only). Zephyr `native_sim` and MCUboot `sim/`
  simflash are reusable upstream options.
- **[HIGH]** nRF5340 anomaly 135 “No output from SPIM4” workaround:
  `*(volatile uint32_t*)0x5000AC04 = 1` before enable, clear after disable;
  anomaly 106 GPIO `PIN_CNF.MCUSEL=AppMCU`. Our `nandprobe` implements 135.
  Sources: Nordic errata `anomaly_340_135`, `hal_nordic/nrfx/drivers/src/nrfx_spim.c`.
- **[HIGH]** Zephyr DMIC/PDM API, NCS nrf_security PSA Crypto (CryptoCell-312
  at `0x50844000` + Oberon/TF-PSA-Crypto software), MCUboot serial recovery
  `io_detect_pin()` / single-slot vs dual-slot docs are upstream references for
  future wiring; our deployed loader is single-slot CDC recovery, no rollback.
