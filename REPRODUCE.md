# REPRODUCE — build, flash, test, recover owned Pendant firmware

Owner's desk unit, local USB only; **no SWD probe or hardware modification**.
See [GOAL.md](GOAL.md) for verified status and
[docs/README.md](docs/README.md) for the full doc map. Last updated 2026-12-19.

> Safety: destructive shell/NAND/flash/settings actions require explicit owner
> approval and a private backup first. Never touch the loader unless planned
> with a recovery path. `refs/`, `dumps/`, `build/` are gitignored; never
> publish vendor binaries/dumps/keys.

## 0. Device, toolchain and preserved images

- Device: `/dev/cu.usbmodem*` (path can change; check `ls /dev/cu.usbmodem*`).
  Current clean `moment` app USB `2FE3:0113`; loader recovery `2FE3:0110`;
  frozen recovery images use `2FE3:0111` (full app) and `2FE3:0112` (power).
- Toolchain: NCS v3.4.0 at `~/ncs/v3.4.0`; toolchain bin
  `/opt/nordic/ncs/toolchains/ccc010f809/bin`; host venv `.venv` (`pyserial`,
  `bleak`, protobuf, etc.).
- Preserved artifacts (gitignored `build/`):
  - own loader: `53,672 B`, sha256 `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010` (unchanged)
  - normal gap-free moment: `build/moment-fw/moment.signed.bin` — **511,008 B**
    signed / 510,856 B raw, digest `7ea79dd5…c73ad`
  - UX-test: `build/moment-ux-test-fw/moment.signed.bin` (518,204 B signed)
  - combined UX+IMU test: `build/moment-imu-test-fw/moment.signed.bin`
    (531,259 B signed / 531,108 B raw, FLASH 64.20% / RAM 88.63%)
  - frozen full-app recovery: `build/custom-fw/build/src/zephyr/zephyr.signed.bin` (824,588 B)
  - power-monitor recovery: `build/power-fw/build/src/zephyr/zephyr.signed.bin` (264,943 B)
  - keys: `build/custom-fw/keys/` (never leave local tree).

## 1. Build firmware

### 1a. Normal clean moment image (current product base)

```sh
cd /Users/zeus/hub/pendant
PATH=/opt/nordic/ncs/toolchains/ccc010f809/bin:$PATH \
ZEPHYR_BASE=/Users/zeus/ncs/v3.4.0/zephyr \
ZEPHYR_SDK_INSTALL_DIR=/opt/nordic/ncs/toolchains/ccc010f809/opt/zephyr-sdk \
  tools/build-moment-fw.sh
```

`tools/build-moment-fw.sh` runs sysbuild/west, verifies the signed image with
`imgtool.py verify`, prints sizes/hashes and copies `moment.signed.bin` /
`moment.bin` into `build/moment-fw/`. Current normal image footprint: signed
511,008 B / raw 510,856 B (61.76% flash, 88.11% RAM).

### 1b. Optional test images (compile-time gated, keep separate)

```sh
# UX test: gestures/LED patterns/ambient/preview; no IMU
OUT_DIR=build/moment-ux-test-fw BUILD=build/moment-ux-test-fw/build \
PENDANT_UX_TEST=1 tools/build-moment-fw.sh

# Combined UX + IMU test (IMU shell + gradient + button-triggered gradient demo)
OUT_DIR=build/moment-imu-test-fw BUILD=build/moment-imu-test-fw/build \
PENDANT_UX_TEST=1 PENDANT_IMU_TEST=1 tools/build-moment-fw.sh
```

Test gates: `PENDANT_UX_TEST` (`firmware/moment/src/ux_test.c`),
`PENDANT_IMU_TEST` (`firmware/moment/src/imu_test.c` + `app_imu.overlay`).
Test builds are not the product image; the normal image is preserved. See
[docs/evidence/ux-imu-test-firmware-2026-12-19.md](docs/evidence/ux-imu-test-firmware-2026-12-19.md).

## 2. Flash via loader recovery (unchanged loader)

From the running app shell, trigger `recovery` (or hold the side button at
reset after a backup plan), wait for loader `2FE3:0110`, then upload a signed
image:

```sh
.venv/bin/python - <<'PY'
import sys
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem101') as s:
    try: s.raw('recovery', wait=1.0)
    except Exception as e: print('recovery reset:', type(e).__name__)
PY
sleep 3
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  build/custom-fw/upload_app.py --port /dev/cu.usbmodem101 \
  --file build/moment-fw/moment.signed.bin --reset 2>&1 \
  | tee build/moment-fw/upload-$(date +%F).log
```

Expected: `upload complete` in ~43–45 s and reset response `rc: 0`. For full-app
or power recovery images use the same uploader with their signed files; restore
the normal moment image the same way. Loader stays untouched.

## 3. Moment shell sanity checks

One serialized client at a time. Clean moment commands include `state`, `fsm`,
`hwprobe`, `sealed list|read`, `marks list`, `ownerkey`, `battery [read]`,
`led [r g b|off]`, `recovery`, `reboot`, `nandprobe`, `nandread`.

```sh
.venv/bin/python - <<'PY'
import sys
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem101') as s:
    for c in ('state', 'hwprobe', 'sealed list', 'marks list', 'battery', 'led'):
        print('---', c); print(s.cmd(c, wait=8))
PY
```

Expected idle: `STATE capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF ...`;
`hwprobe` reports button/RGB ready; `sealed list` shows ring records with
`crc_ok=1`; `marks list` durable markers; `led` readback `0,0,0` when idle.

## 4. Capture / audio verification

- **Physical button:** single tap starts `MOMENT_REC`; tap while recording adds
  durable star (`MOMENT_MARK`/`MOMENT_STAR`, `STAR_FLASH`); hold ≥1500 ms saves
  and returns IDLE with LED off. Logs: `build/moment-fw/button-test-*.log`,
  evidence [docs/evidence/button-physical-test-2026-12-19.md](docs/evidence/button-physical-test-2026-12-19.md).
- **Gap-free 60-min bench (software/bench harness):**
  `tools/audio/moment_bench.py --port /dev/cu.usbmodem101 --seconds 3600 --star-every 60 --state-every 300 --log build/moment-fw/bench-...log`.
  Final verified PASS: 1,801 sealed segments, 3,601.8 s audio over 3,601.913 s,
  0 faults/drops/plaintext; evidence
  [docs/evidence/gapfree-continuous-capture-2026-12-18.md](docs/evidence/gapfree-continuous-capture-2026-12-18.md).
- **Pull/decrypt/decode a record:**
  `tools/audio/sealed_read.py --port /dev/cu.usbmodem101 --seq N --out-wav ...`
  (owner key from pairing/`ownerkey`; never commit keys or plaintext audio).
- **Optional test commands (test images only):** `uxtest info|pattern|theme|ambient|button push ...|reset [clear]`;
  `imu info|reset|on|off|read [n] [ms]|regs|rr|wr|fifo [ms]|record [sec]|gradient [sec]|monitor|pinscan|tap|wake|d6d|tilt`.
  Test-image idle tap starts 120 s gradient mode; press again exits. See
  [docs/ux-contract.md](docs/ux-contract.md) and
  [docs/evidence/ux-imu-test-firmware-2026-12-19.md](docs/evidence/ux-imu-test-firmware-2026-12-19.md).

## 5. NAND read-only checks / scratch gate

- Read-only probe: `nandprobe` (one-shot ID/unique-ID, no erase/program).
- Read a raw page/row and back up privately (full-block backup recommended):
  `nandread <cs> <row> [dump]`; host manifest/tool
  `tools/usb/nand_read_backup.py --port /dev/cu.usbmodem101 --cs <1|3> --row <row>`
  (private output under gitignored `dumps/nand-readonly/`).
- **Gated scratch test (not run):** requires private full 64-page backup
  manifest + exact token; `PENDANT_NAND_SCRATCH_BLOCK=<0..2047>`,
  `PENDANT_NAND_SCRATCH_CS=<1|3>`, host `tools/usb/nand_scratch_run.py`.
  **Do not flash/run without explicit owner approval.** Plan:
  [docs/design/nand-storage-plan.md](docs/design/nand-storage-plan.md).

## 6. Legacy frozen full-app / power images (reference only)

Frozen recovery images and their verified details are preserved in
`build/custom-fw/build/src/zephyr/zephyr.signed.bin` (full app, 824,588 B,
USB `2FE3:0111`) and `build/power-fw/build/src/zephyr/zephyr.signed.bin` (power
monitor, 264,943 B, `2FE3:0112`). Flash with the same uploader
(`build/custom-fw/upload_app.py --file <signed.bin> --reset`). Their detailed
verified history (BLE GATT/stock protobuf audio, nRF7002 Wi-Fi patch/STA/UDP,
power telemetry, host tools) is retained in
[docs/evidence/README.md](docs/evidence/README.md) and
[docs/archive/history/](docs/archive/history/). The full app's shell and
development tests are historical, not the current product base.

## 7. Recovery / safe shutdown notes

- Loader recovery (`recovery` shell command → `2FE3:0110`) is the restore path
  for any experimental image. Hold-button-at-boot also enters loader recovery
  (`PENDANT_BUTTON`/GPIO entrance); avoid depending on long holds as a product
  gesture (can trigger reset-pin/loader entry).
- Cold reset via `reboot`; before unplugging idle confirm no active capture/
  transfer (`state` shows `capture=IDLE storage=IDLE audio_busy=0`).
- Never erase/modify the loader or NAND without a private backup and explicit
  owner go-ahead. Full host tests: `firmware/tests/run_host_tests.sh`,
  `run_sim_tests.sh`, NAND tests (offline, no device).
