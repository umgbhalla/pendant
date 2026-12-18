# Tracked clean firmware foundation — power-monitor profile (2026-12-18)

First P0 step after rebuilding `GOAL.md`: migrate the verified clean power-monitor
source from gitignored `build/power-fw/src` into tracked `firmware/power-monitor/`
with configurable local input paths and a reproducible build/verify wrapper.

## What moved

- `firmware/power-monitor/` — `prj.conf`, `app.overlay`, `sysbuild.cmake`,
  `sysbuild.conf.in`, `src/{main,battery,ble_telemetry,led,net_update}.c` + headers,
  `sysbuild/` overlays and `mcuboot` config.
- `src/net_image.S` became tracked `src/net_image.S.in`; CMake renders
  `net_image.S` in the build dir from `PENDANT_NET_IMAGE_BIN` (default:
  `build/custom-ble-net/signed_by_b0_ble.bin`, local/untracked).
- `CMakeLists.txt` and `sysbuild/CMakeLists.txt` take configurable
  `PENDANT_BOARD_ROOT` (default: gitignored `refs/COREkunas__RePendant/independent_firmware`).
- `sysbuild.conf.in` holds the local key placeholder `@PENDANT_APP_KEY@`; wrapper
  renders a gitignored `build/power-fw/tracked-sysbuild.conf` with the local key.
- `tools/build-power-fw.sh` renders the configs, builds with `--sysbuild`, and runs
  `imgtool.py verify`; no device access.

## Verification

```text
$ tools/build-power-fw.sh
Memory region         Used Size  Region Size  %age Used
           FLASH:      264792 B     827226 B     32.01%
             RAM:      173768 B       440 KB     38.57%
Image was correctly validated
Image version: 0.0.0+0
Image digest: 2df82f105b927cd9a19c941a98878f717a5f7403eea918c4b94505e56f4b779b
-rwxr-xr-x  264792  build/power-fw/tracked-build/power-monitor/zephyr/zephyr.bin
-rw-r--r--  264943  build/power-fw/tracked-build/power-monitor/zephyr/zephyr.signed.bin
sha256(zephyr.bin) = 64920f1a7a30cfcee04a62b6ce8cb5ec6a861e109ee0016f0e4b73e411bab7c6
```

- Unsigned raw binary hash is **bit-identical** to the previously flashed clean
  power-monitor build (`build/power-fw/build/src/zephyr/zephyr.bin`, sha256
  `64920f1a…b7c6`), proving the tracked source/config/overlays preserve exact code
  and behavior; signed digest matches `2df82f10…779b` (264,943 B signed / 264,792 B
  raw / 32.01% flash / 38.57% RAM). The rebuilt loader is also bit-identical to the
  unchanged loader (`fee2b4dc…d010`, 53,672 B).
- Build log: `build/power-fw/tracked-build-2026-12-18.log` (gitignored); no keys or
  binary images are committed.

Next P0 step: add shared behavior/state-machine modules and Kconfig profile
scaffolding under tracked `firmware/` (capture/UX/storage/seal/sync/power states)
with host unit tests, then read-only hardware pin truth probe.
