# `moment` clean profile

Tracked product-base firmware: wires the shared pure-C behavior state machines
(`firmware/common/state/`) with real hardware glue (button `P1.05`, BQ27427
read-only gauge, RGB LED, PDM→Opus→HPKE sealed capture, star markers, NAND
read-only diagnostics, own loader recovery). No BLE/Wi-Fi stack in this profile
yet; BLE/Wi-Fi components were verified separately in the full/power images.

## Current image

- Signed image: `build/moment-fw/moment.signed.bin` — **511,008 B signed /
  510,856 B raw**, digest `7ea79dd5…c73ad`, RAM 396,996 B (88.11%).
- USB `2FE3:0113` "Pendant Moment"; loader unchanged (`53,672 B`, sha256
  `fee2b4dc…d010`); recovery `2FE3:0110`.
- Final normal-image 60-min gap-free bench PASS (2026-12-19): 1,801 sealed
  segments, 3,601.8 s audio over 3,601.913 s, `dropped=0`, `fault=0`,
  `plaintext_committed=0`, 59 new stars; physical button PASS (tap start, tap
  star, hold save/stop). Evidence:
  `docs/evidence/gapfree-continuous-capture-2026-12-18.md`,
  `docs/evidence/button-physical-test-2026-12-19.md`.

## Shell commands (normal image)

- `state` — capture/storage/power/UX FSM states, stars/sessions, dropped/
  committed counts, plaintext/sealed/plaintext_committed invariants.
- `fsm` — `fsm tap|hold|fault|recover`; real capture worker streams PDM→Opus
  CELT 2 s segments, seals HPKE in RAM, commits only encrypted OPNDES1
  containers. `fsm storage ...` manual test path when no audio active.
- `hwprobe` — read-only button/RGB check; reports unverified pins as none.
- `sealed list` / `sealed read <seq>` — inspect/dump sealed records (host
  `tools/audio/sealed_read.py` HPKE-opens/decodes locally).
- `marks list` — durable star markers in 8 KiB `pendant_marks` partition
  (`0xFE000..0x100000`, CRC/readback, reboot-verified).
- `ownerkey [130-hex]` — show/set RAM-only HPKE recipient public key (lab
  default matches local host test key; private key never in firmware).
- `nandprobe` — one-shot read-only NAND ID + unique-ID OTP probe (CS1 P1.15 /
  CS3 P1.12 verified Micron 2C35 distinct dies; no array writes).
- `nandread <cs 0..3> <row 0..131071> [dump]` — repeatable read-only raw page
  reader; host `tools/usb/nand_read_backup.py` verifies/stores private backups.
- `battery [read]`, `led [r g b|off]`, `recovery`, `reboot`.
- `recovery` — proven path to loader USB serial recovery `2FE3:0110`.

## Build

```sh
tools/build-moment-fw.sh
```

Configurable local inputs: `PENDANT_APP_KEY`, `PENDANT_NET_IMAGE_BIN`,
`PENDANT_BOARD_ROOT`, `OUT_DIR`, `BUILD`; loader geometry/overlays are shared
from the power-monitor profile. The script renders `sysbuild.conf.in` into
gitignored `<OUT_DIR>/moment-sysbuild.conf`, runs sysbuild/west, verifies the
signed image (`imgtool.py verify`), prints sizes/hashes and preserves
`moment.signed.bin` in `<OUT_DIR>`. Current product base uses the default
`build/moment-fw`; artifact layout is internal flash app slot
`0x14000..0xDE000` with audio/OTA regions shared from the power profile.

## Compile-time-gated test features (separate test images)

- `PENDANT_UX_TEST=1` — adds `firmware/moment/src/ux_test.{h,c}`: timer-driven
  RGB pattern engine (official/legacy themes), gesture recognizer
  (double-tap preview, tap-then-hold dry run, very-long fault-only) and
  `uxtest ...` shell diagnostics; separate OUT_DIR `build/moment-ux-test-fw`.
- `PENDANT_IMU_TEST=1` — adds `firmware/moment/src/imu_test.{h,c}` +
  `sysbuild/app_imu.overlay`: raw I2C1 LSM6DSM-family at `0x6A`, `imu` shell
  commands (info/reset/read/regs/fifo/record/gradient/monitor/tap/wake/d6d/
  tilt/pinscan), 104 Hz FIFO 30 s recordings, orientation→LED gradient, and
  (with UX test) idle single-tap 120 s gradient demo. Current combined test
  image: `build/moment-imu-test-fw/moment.signed.bin` (531,259 B signed,
  FLASH 64.20% / RAM 88.63%). Test-only; never ship in product image.

Test details/evidence: `docs/evidence/ux-imu-test-firmware-2026-12-19.md`;
contracts: `docs/ux-contract.md`, `docs/hardware-capabilities.md`; active
runbook: `REPRODUCE.md`. Firmware stays C/Zephyr (fixed static FSMs, no heap;
no NCS Rust integration). Full app and power-monitor recovery images remain in
`build/custom-fw/` and `build/power-fw/` for restore via loader upload.
