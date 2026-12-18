# `moment` clean profile

Wires the shared pure-C behavior state machines (`firmware/common/state/`) into
a small product-oriented firmware profile with real hardware glue, without
audio/Wi-Fi/BLE stacks yet and without touching the loader.

## Shell commands

- `hwprobe` — read-only hardware truth: button `P1.05` (input + pull-up,
  active-low, logical pressed state), RGB PWM0 readiness/current RGB, and
  explicitly unverified IMU/NAND/haptic (no guessed pins driven).
- `nandprobe` — one-shot **read-only** NAND probe (SPIM4 P1.08/09/10, aux
  P1.07 high-only, CS {P1.13,P1.15,P1.11,P1.12}; READ ID 0x9F ×3 per CS +
  unique-ID OTP page with feature B0 temporary switch restored/verified; no
  array erase/program/load/write opcodes; one-shot latch; bounded SPIM4
  STOP/teardown). Hardware result: CS1 P1.15 + CS3 P1.12 match Micron
  `00 00 2c 35`, CS0/CS2 zeros; unique IDs valid and **distinct** between
  CS1/CS3 (`unique_distinct_cs1_cs3=1`), `restored=1` both; teardown
  stopped/aux_high/bus_released all 1; no array erase/program issued.
- `state` — capture/storage/power/UX FSM states, stars/sessions, dropped/
  committed counts, plaintext/sealed/plaintext_committed invariants, policy flags.
- `fsm` — `fsm tap|hold|fault|recover` for capture/UX path; a real capture worker
  streams native PDM→Opus CELT 2 s segments, seals each in RAM, and commits only
  encrypted OPNDES1 containers. `fsm storage ...` manual path remains for tests
  when no audio session is active.
- `sealed list` / `sealed read <seq>` — inspect/dump sealed containers over USB
  (host `tools/audio/sealed_read.py` HPKE-opens and decodes them locally).
- `ownerkey [130-hex]` — show/set RAM-only HPKE recipient public key (lab default
  matches local host test key; private key never in firmware).
- `nandread <cs 0..3> <row 0..131071> [dump]` — repeatable read-only raw NAND
  page reader (4352 B main+spare, ECC-enabled config 0x10 check, no feature
  write/erase/program); host `tools/usb/nand_read_backup.py` double-reads,
  CRC/sha verifies, and stores private selected-page backups.
- `marks list` — list durable star markers from the dedicated 8 KiB
  `pendant_marks` partition (`0xFE000..0x100000`, CRC32/readback, survives
  reboot); `fsm tap` during recording writes a marker with session/star/frame/
  uptime/nearest-seq.
- `battery [read]`, `led [r g b|off]`, `netstatus`, `recovery`, `reboot`.
- `recovery` retains the proven path to loader USB serial recovery `2FE3:0110`.
- Native capture path: nRF PDM DMIC + Opus 1.6.1 fixed-point CELT on-device
  (24 kbit/s, 60 B/20 ms, 2 s segments, 7,160 B sealed stored per segment);
  plaintext is RAM-only and never committed as plaintext. Current footprint:
  507,356 B raw / 507,507 B signed, `imgtool verify` OK digest
  `60abed9b…efbf`; board storage overlay adds 8 KiB `pendant_marks` (nRF70
  patch region reduced to 0x16000; unused by this profile); artifact
  `build/moment-fw/moment.signed.bin`;
  evidence `docs/evidence/firmware-moment-audio-2026-12-18.md`,
  `docs/evidence/star-markers-and-bench-2026-12-18.md`,
  `docs/evidence/nand-readonly-probe-2026-12-18.md`.
- Continuous bench harness: `tools/audio/moment_bench.py` — 60-min run completed
  (3606.1 s, 1463 sealed 2 s segments, 0 faults/dropped, 59 new stars/total 60
  marks; cadence ~2.465 s/segment => ~19% inter-segment gap, not gap-free yet).

## Build

```sh
tools/build-moment-fw.sh
```

Configurable local inputs: `PENDANT_APP_KEY`, `PENDANT_NET_IMAGE_BIN`,
`PENDANT_BOARD_ROOT`, `BUILD`. Loader geometry/overlays are shared from the
power-monitor profile; the script renders `sysbuild.conf.in` into gitignored
`build/moment-fw/moment-sysbuild.conf`. Current verified image: 257,536 B raw /
257,687 B signed, 31.13% flash / 38.76% RAM, `imgtool verify` OK (digest
`f84f6e61…8455`); script preserves a copy at `build/moment-fw/moment.signed.bin`
and the transient build cache was purged.

Device currently runs this profile as USB `2FE3:0113` “Pendant Moment” (port can
renumber; use `/dev/cu.usbmodem*`). Full app and power-monitor images remain in
`build/custom-fw/` and `build/power-fw/` for recovery/restore via loader upload.

Architecture note: firmware stays C/Zephyr (no NCS Rust integration; fixed
static FSMs, no heap). Rust/FFI is not used for firmware now; see
`docs/evidence/firmware-moment-profile-2026-12-18.md`.
