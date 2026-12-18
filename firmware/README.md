# Pendant firmware profiles (tracked clean codebase)

Tracked modular firmware source for the owner-controlled Limitless Pendant.
The full 99%-flash pendant app remains frozen in gitignored `build/custom-fw/`
as the reference/recovery image; new product work grows from clean profiles here.

```text
firmware/
├── power-monitor/     # clean BLE-only telemetry + RGB LED profile (verified base)
├── moment/            # clean wired profile: capture/storage/power/UX FSMs + hwprobe
├── common/            # hardware-agnostic state machines: capture, storage/seal,
│                      # power/battery/thermal, LED/button UX, feature flags
└── tests/             # optional compact host state-machine check (no device)
```

`moment` is the current hardware-verified clean profile (USB `2FE3:0113`, see
`moment/README.md`). Firmware stays C/Zephyr with static fixed-size FSMs (no
dynamic allocation); no Rust/FFI transition now because NCS 3.4/Zephyr 3.5 has
no Rust integration and the FFI/toolchain risk outweighs benefit for this small
logic core.

Run the host state-machine check (no hardware): `firmware/tests/run_host_tests.sh`.
The verified `power-monitor` profile is intentionally unchanged until new profile
wiring is tested; loader geometry/recovery stays untouched.

## `power-monitor` profile

Verified clean base (`build/power-fw/src` source migrated here without behavior
changes): BLE-only, no Wi-Fi/RPU auto-start, read-only BQ27427 sampling on I2C1,
CPU-load + net-core heartbeat telemetry, RGB PWM LED (`led` shell + BLE control
`632de012`), own net-core image embedded via PCD recovery, USB CDC shell.

Local inputs (never committed):
- app signing key: `build/custom-fw/keys/custom-app-ec256.pem`
- signed net-core image: `build/custom-ble-net/signed_by_b0_ble.bin`
- board definition checkout: `refs/COREkunas__RePendant/independent_firmware`

Build + verify (no device access):

```sh
tools/build-power-fw.sh
# overrides:
#   BUILD=... PENDANT_APP_KEY=... PENDANT_NET_IMAGE_BIN=... PENDANT_BOARD_ROOT=...
```

The script renders `sysbuild.conf.in` with the local key path into gitignored
`build/power-fw/tracked-sysbuild.conf`, configures the net-image `.incbin` from
`.S.in`, builds with `--sysbuild`, and runs `imgtool.py verify`.

Candidate image: `build/power-fw/tracked-build/power-monitor/zephyr/zephyr.signed.bin`
(loader unchanged: `build/power-fw/tracked-build/mcuboot/zephyr/zephyr.bin`).

`sysbuild.conf.in` holds the single-slot MCUboot geometry; overlays under
`sysbuild/` pin the Pendant loader layout (`0x0..0x14000` loader, app from
`0x14000`, audio/RPU partitions documented in the overlays).
