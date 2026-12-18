# `moment` clean profile

Wires the shared pure-C behavior state machines (`firmware/common/state/`) into
a small product-oriented firmware profile with real hardware glue, without
audio/Wi-Fi/BLE stacks yet and without touching the loader.

## Shell commands

- `hwprobe` — read-only hardware truth: button `P1.05` (input + pull-up,
  active-low, logical pressed state), RGB PWM0 readiness/current RGB, and
  explicitly unverified IMU/NAND/haptic (no guessed pins driven).
- `state` — capture/storage/power/UX FSM states, stars/sessions, dropped/
  committed counts, plaintext/sealed/plaintext_committed invariants, policy flags.
- `fsm` — `fsm tap|hold|fault|recover` for capture/UX path; `fsm storage
  begin|ready|seal_ok|seal_fail|commit_ok|commit_fail|abort|fault|recover` for
  seal-before-commit storage. Real button thread emits the same tap/hold events.
- `battery [read]`, `led [r g b|off]`, `netstatus`, `recovery`, `reboot`.
- `recovery` retains the proven path to loader USB serial recovery `2FE3:0110`.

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
