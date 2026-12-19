# Evidence — UX-test firmware, IMU bring-up and orientation gradient (2026-12-19)

Scope: owner's desk unit, clean moment firmware family, local USB only (no SWD,
no cloud, loader unchanged). This record materializes the UX/IMU experiments
that followed the 60-min gap-free and physical-button passes. Raw build logs,
CSV streams and images stay under gitignored `build/`.

## 1. Build artifacts and gates

| Image | Gate | Signed / raw | Footprint |
|---|---|---|---|
| Normal moment image | default | **511,008 B / 510,856 B** | preserved `build/moment-fw/moment.signed.bin`, digest `7ea79dd5…c73ad` |
| UX-test image | `PENDANT_UX_TEST=1` | **518,204 B / 518,052 B** | `build/moment-ux-test-fw/moment.signed.bin` |
| IMU/UX test image (current) | `PENDANT_UX_TEST=1 PENDANT_IMU_TEST=1` | **531,259 B / 531,108 B** | `build/moment-imu-test-fw/moment.signed.bin`; FLASH 64.20% (531,108/827,226 B), RAM 88.63% (399,332/450,560 B); signed sha256 `997412d7…b0fd2`, digest `544f32a8…f961` |

Loader unchanged: 53,672 B sha256 `fee2b4dc…d010`. All test features are
compile-time gated; the normal image is unchanged and preserved. The test image
was flashed through loader recovery (`recovery` shell command → USB loader
`2FE3:0110`) using `build/custom-fw/upload_app.py --reset` (~45 s).

Pitfall recorded: an earlier test build created the gradient worker thread at
priority **15**; valid preempt priorities are **0–14**, so the assertion fired
before `usb_enable()` and the unit reset-looped invisibly on USB. Fixed by
priority **13** and re-uploaded through loader recovery. No audio/NAND data was
written by the failed build.

## 2. UX-test firmware results (`PENDANT_UX_TEST`)

Implemented in `firmware/moment/src/ux_test.{h,c}` and wired in `main.c`:
timer-driven RGB pattern engine (50 ms tick, auto-restoring timed overrides;
official/legacy themes), ambient state patterns, gesture recognizer with
tap-confirm window, and shell `uxtest` diagnostic commands.

### Synthetic smoke and gesture tests — PASS
Logs: `build/moment-fw/uxtest-smoke-2026-12-19.log`,
`build/moment-fw/uxtest-gestures-2026-12-19.log`.
- `uxtest info`, `uxtest pattern white` readback `LED r=255 g=255 b=255` then
  restored off; theme switch official/legacy.
- Synthetic tap started `MOMENT_REC`; second tap wrote a durable star marker
  (`MOMENT_MARK`); synthetic hold saved/stopped to IDLE.
- Synthetic double tap preview only (`sync_cyan_blink` 1 s, no capture change);
  synthetic tap-then-hold dry-run (`reset_purple` 2 s, no erase/unpair).
- Ambient enable → `AMBIENT_ARMED` with `audio_busy=1`, blue breath animation;
  pause/resume/disable paths return correctly.
- Fault injection `fsm fault` → `FAULT` + red 3-blink pattern; synthetic
  very-long recovery returns IDLE while `RESETREAS` stays `0x0`.

### Physical button tests — PASS
Logs: `build/moment-fw/button-uxtest-tap1-2026-12-19.log`,
`button-uxtest-double-2026-12-19.log`,
`button-uxtest-ambient-pause-resume-2026-12-19.log`,
`button-uxtest-taphold-2026-12-19.log`,
`button-uxtest-fault-shorthold-2026-12-19.log`.
- Physical short tap started recording (session `MOMENT_REC`); taps while
  recording added stars; hold saved/stopped (as in the normal-image test).
- Physical double tap: `held_ms=141 gesture=DOUBLE_TAP synthetic=0` → cyan
  preview only, no capture state change; recording white restored.
- Ambient breathing visible on device and in LED readbacks
  `b=96→108→56→5→46`; physical hold paused (`PAUSED` amber `255,128,0`,
  audio stopped/final partial sealed); next hold resumed `AMBIENT_ARMED`
  breathing with audio resumed; final `capture=PAUSED storage=IDLE
  audio_busy=0 committed=113 stars=14 fault=0`, then disabled to IDLE.
- Physical tap-then-hold: `held_ms=2123 gesture=TAP_THEN_HOLD synthetic=0`,
  `dry_run=1 no_erase_no_unpair=1`, purple 2 s preview, LED restored to
  `rec_white` (capture remained recording).
- Fault + short hold: injected `fsm fault` gave `capture=FAULT
  storage=FAULT ux=FAULT_RED_BLINK`, LED `r=255 g=0 b=0`; physical hold
  `MOMENT_BUTTON: released held_ms=2314 gesture=HOLD synthetic=0` →
  `MOMENT_UXTEST: hold_in_fault recover=1` → capture/storage IDLE, LED off,
  `UXTEST_RESET raw=0x00000000` (no reset).
- Earlier unexpected reset into loader during a **very-long hold** (≥10 s) in
  FAULT produced `RESETREAS=0x1 resetpin=1` (hardware reset-pin, not watchdog/
  lockup); loader then caught the held button. Root cause: loader
  `BOOT_SERIAL_ENTRANCE_GPIO=y` + this unit's long-hold reset behavior. Product
  recovery therefore uses **short hold**; very-long hold is not a required
  product gesture.

## 3. IMU bring-up and recordings (`PENDANT_IMU_TEST`)

Implemented in `firmware/moment/src/imu_test.{h,c}` + `sysbuild/app_imu.overlay`
(raw I2C1 0x6A, no Zephyr sensor driver) with shell `imu ...` commands. Logs:
`build/moment-fw/imu-bringup-2026-12-19.log`,
`imu-fifo-burst-probe-2026-12-19.log`,
`imu-record-30s-2026-12-19.{log,csv}`, `imu-motion-30s-2026-12-19.*`,
`imu-motion-30s-run2-2026-12-19.*`, `imu-gradient-smoke-2026-12-19.log`,
`button-imu-gradient-test-2026-12-19.log`.

### Hardware identity and basic streaming — PASS
- `I2C1 addr=0x6A bus_ready=1`, `WHO_AM_I=0x6A` (LSM6DSM/LSM6DSL-family),
  register reads/writes and soft reset `rc=0`.
- 104 Hz accel ±2 g / gyro ±250 dps / temp streaming; static snapshot:
  `ax≈-30 mg, ay≈+5 mg, az≈+1030 mg` (~1 g Z), die temp ~28.1 °C;
  gyro bias ~`-2.4 dps` on Y.
- `imu read 5 200`: 5 consecutive samples, status `0x07`, clean values.

### FIFO — PASS
- `imu fifo 1000`: `FIFO_STATUS1=0x70`, `STATUS2=0x02` → `words=624 = 104`
  complete sets in 1000 ms (104 Hz exact), `empty=0`, `overrun=0`, all words
  drained, final status empty.
- `imu rr 0x3E 12` burst read returns six little-endian 16-bit words in order
  `GX, GY, GZ, AX, AY, AZ`; firmware uses one 12-byte burst per set (verified
  against single-word reads).

### 30 s recordings — PASS
- Command `imu record 30` (FIFO continuous `ODR_FIFO=104 Hz`, 100 ms drains,
  compact batch stream + 300 LED updates):
  - Run 1 (stationary): **3,104 samples**, 408 batches, seq contiguous,
    `elapsed_ms=30022`, `overrun=0`, `leftover_words=0`, `led_rows=300`,
    `distinct_rgb=1`; accel/gyro static baseline as above; die temp 28.04 °C
    ±0.02 °C.
  - Run 2 (physical motion): **3,104 samples**, 300 LED updates,
    `distinct_rgb=216`; 1,818/3,104 samples flagged moving; accel range
    ±1,998.6 mg and gyro ±286,685 mdps (sensor clipped at ±2 g / ±250 dps on
    vigorous shaking: 37 accel / 101 gyro near full-scale samples); static
    start/end intervals visible; LED followed tilt direction hue, face-down
    dimming and motion brightness.
- Records are parsed by the host into CSV (`imu-motion-30s-run2-2026-12-19.csv`)
  with per-sample `ax/ay/az` mg and `gx/gy/gz` mdps.

### Interrupt pin scan — no GPIO found
- `imu pinscan 1000` (DRDY pulsed on INT1, 25 µs sampling of P0/P1 input
  registers): transitions only on P1.06/P1.14 (shared I2C bus activity from
  battery polling). No GPIO pin saw 104 Hz DRDY pulses; INT1/INT2 are unverified
  on this unit. Do not drive guessed pins.

### Orientation → LED gradient — PASS (prototype)
- `imu gradient 2`: 25 Hz update (50 ticks / 2 s), 10 telemetry prints, rest
  state gradient `rgb=(29,32,31)` soft white, LED restored off; no audio state
  change.
- Combined UX+IMU firmware: idle single tap starts a **120 s** live gradient
  mode (no audio capture); synthetic button verification: tap 1 → gradient LED
  `r=34 g=34 b=42`, capture state still `IDLE`; tap 2 → LED `0,0,0`, still
  `IDLE`. Any gesture exits; worker refuses while audio is busy; auto-restore.
- Mapping detail and caveats in [../ux-contract.md](../ux-contract.md) §4.

## 4. State after tests

Device left on the combined UX+IMU test image, `capture=IDLE storage=IDLE
power=BATTERY_OK ux=OFF stars=0 fault=0 audio_busy=0`, LED restored off (test
RAM counters; star marks/NAND persisted). The normal moment image and frozen
recovery images remain preserved under `build/`.
