# Shared state-machine core + cache cleanup (2026-12-18)

P0 tracked clean-codebase progress after `firmware-foundation-2026-12-18.md`.
All work for this slice was host-only: **no device flashing, serial, or
hardware operations**; device remains on the full recovery app, loader untouched.
Two local read-only subagents (`opencode-go/deepseek-v4.1-flash`) were used:
one reviewed the state modules, one audited build-cache cleanup.

## Added tracked code (`firmware/common/`)

Pure C11, no Zephyr/hardware dependencies; profiles wire events/actions to
drivers later. `firmware/power-monitor/` and its verified build inputs are
unchanged.

- `include/pendant/features.h` — opt-in profile flags/invariants. Defaults:
  moment capture / durable stars / seal-before-commit on; **ambient, NAND ring,
  OTA shim, haptic, IMU wake, macOS virtual mic, USB HID off**; no-covert-ambient
  and loader-recovery invariants always on. Capture FSM consults
  `PENDANT_FEATURE_AMBIENT_CAPTURE` / `DURABLE_STARS` / `MOMENT_CAPTURE`.
- `capture_fsm.{h,c}` — `IDLE → MOMENT_REC → IDLE`; explicit opt-in
  `IDLE → AMBIENT_ARMED ⇄ PAUSED`; tap during session emits `WRITE_STAR` without
  pausing; fault latches until recovery.
- `storage_fsm.{h,c}` — `IDLE → ACQUIRING → SEALING → COMMITTING → IDLE`;
  `sealed_present` tracks the sealed candidate; plaintext is dropped on seal
  fail/abort/fault; `plaintext_committed` is never true. Review fixes applied:
  SEAL_FAIL now drops plaintext and counts dropped segment; COMMIT_OK requires
  `sealed_present && !plaintext_present`.
- `power_fsm.{h,c}` — battery charging/low/critical/thermal-latch/standby;
  low/critical requests auto-save, critical/thermal/standby stop capture;
  invalid gauge samples ignored; read-only policy (no charger writes).
- `ux_fsm.{h,c}` — deterministic LED pattern priority (`fault > low battery >
  storage full > star flash > syncing > capture state > charging > off`), RGB
  default mapping, button gesture `TAP < 1500 ms ≤ HOLD`.
- `CMakeLists.txt` exposes reusable source/include lists for profiles;
  `README.md` documents transitions and priorities.
- `firmware/tests/{test_state_machines.c,run_host_tests.sh}` — optional compact
  host check (default flags + `-DPENDANT_FEATURE_AMBIENT_CAPTURE=1`).

## Verification

```text
$ firmware/tests/run_host_tests.sh
PENDANT_STATE_MACHINES_OK capture=ok storage=ok power=ok ux=ok
PENDANT_STATE_MACHINES_OK capture=ok storage=ok power=ok ux=ok
```

Compiled with `cc -std=c11 -Wall -Wextra -Werror`; first compile caught/fixed a
missing `<stddef.h>`; storage test caught the SEAL_FAIL plaintext leak before
commit. No build cache or test output remains in tracked tree.

## Build-cache cleanup (safe, regenerable only)

`build/` reduced **541 MiB → 417 MiB** (~124 MiB freed), deleting only
regenerable intermediates: duplicate `build/power-fw/tracked-build/`, transient
`build/custom-ble-net/build/`, `build/custom-net/build/`, fuzz build outputs
(`build/fuzz-mcuboot/{out,validate_audit}`, `build/nand-audit/host_fuzz/fuzz_dhara*`),
`tools/` + top-level `build/` `__pycache__`, `tools/usb/payload/out/`, and
`build/firmware-tests/`.

Preserved and re-checked after cleanup: signing key
`build/custom-fw/keys/custom-app-ec256.pem`, recovery signed app
`build/custom-fw/build/src/zephyr/zephyr.signed.bin`, power image
`build/power-fw/build/src/zephyr/zephyr.signed.bin`, net image
`build/custom-ble-net/signed_by_b0_ble.bin`, `dumps/`, `refs/`, `.venv/`,
source trees and logs.

Owner priorities recorded in `GOAL.md`: auth/security is **not** a priority now;
focus on capture/storage/power/UX behavior + non-bricking; tests optional.
Next safe step: wire these state machines into a separate clean profile (or add
the read-only pin probe) without modifying the verified power-monitor image or
loader.
