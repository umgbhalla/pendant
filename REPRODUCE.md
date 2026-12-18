# REPRODUCE — build, flash, test, recover owned Limitless Pendant firmware

Owner's own desk unit. Everything here runs locally on the owner's laptop over
USB, **no SWD probe or hardware modification**. Status: **win state 3 achieved**
(2026-12-18). See `GOAL.md`, `README.md`, and
`docs/project-summary-2026-12-18.md` for full details/evidence.

> Safety: destructive shell commands require explicit owner approval; dump/back
> up first. Never touch the loader unless you have a verified reason and recovery
> path. `refs/`, `dumps/`, `build/` are gitignored; never publish vendor
> binaries/dumps.

## 0. Current device and toolchain

- Device: `/dev/cu.usbmodem1101`, serial `CEEC651DF709FDA6`.
  - App: USB `2FE3:0111` “Pendant Own App”, Zephyr CDC shell at 115200.
  - Loader recovery: USB `2FE3:0110` “Pendant Bootloader recovery”.
- Toolchain: NCS v3.4.0 at `~/ncs/v3.4.0`; toolchain bin at
  `/opt/nordic/ncs/toolchains/ccc010f809/bin`; Python there for `imgtool`.
- Local host venv `.venv` has `bleak`, `google.protobuf`, `pyserial` (used by
  host BLE/protobuf/audio tests and `tools/usb` scripts).
- Private keys and generated build trees live in gitignored `build/`:
  - app key `build/custom-fw/keys/custom-app-ec256.pem`
  - net key/artifacts `build/custom-ble-net/`, `build/custom-net/`
  - app source/build `build/custom-fw/src`, `build/custom-fw/build`
- Vendor nRF70 firmware patches are read from local NCS
  `~/ncs/v3.4.0/...`; they are never committed.

## 1. Build the app

```sh
cd /Users/zeus/hub/pendant
PATH=/opt/nordic/ncs/toolchains/ccc010f809/bin:$PATH \
ZEPHYR_BASE=/Users/zeus/ncs/v3.4.0/zephyr \
/opt/nordic/ncs/toolchains/ccc010f809/bin/west build \
  -b open_pendant/nrf5340/cpuapp --sysbuild \
  -s build/custom-fw/src -d build/custom-fw/build
```

Expected final footprint: raw **824,436 B**, signed **824,588 B**; linker
FLASH 824,436 / 827,226 B (99.66%), RAM 448,544 / 450,560 B (99.55%).
Verify the signature:

```sh
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  /Users/zeus/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py verify \
  --key build/custom-fw/keys/custom-app-ec256.pem \
  build/custom-fw/build/src/zephyr/zephyr.signed.bin
```

Loader stays unchanged: 53,672 B sha256
`fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`.

## 2. Flash app via loader recovery

1. Trigger recovery from the running app shell (or use the button path):

```sh
.venv/bin/python - <<'PY'
import sys
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem1101') as s:
    try:
        s.raw('recovery', wait=1.0)
    except Exception as e:
        print('recovery reset:', type(e).__name__)
PY
sleep 2
```

2. Upload the signed app and reset back into the app:

```sh
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  build/custom-fw/upload_app.py --port /dev/cu.usbmodem1101 --reset \
  2>&1 | tee build/custom-fw/update-app-$(date +%F).log
```

Expected `upload complete` (~70 s) and reset response with `rc: 0`. The known-good
app can always be restored this way if an experimental app fails to boot.

## 3. Boot / shell sanity checks

Use `PendantShell` (`tools/usb/pendant_shell.py`) for serialized scripted shell
access; open one client at a time. Basic checks:

```sh
.venv/bin/python - <<'PY'
import sys
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem1101') as s:
    for cmd in ('netstatus', 'blestatus', 'wlanpatch info', 'wlanstatus',
                'micsegment list', 'micsync 1'):
        print('---', cmd)
        print(s.cmd(cmd, wait=10))
PY
```

Expected:
- `netstatus`: `NET1` heartbeat count increments; `pcd=0x00000000` or
  `0xf103ce5d` after PCD recovery.
- `blestatus`: `addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0`.
- `wlanpatch info`: `off=0xe8000 size=98304 sig=0xdead1eaf ... len=87470
  hash=589d3a74`.
- `micsegment list`: stored seq record with `crc_ok=1`; `micsync 1` produces
  `MICSYNC_PAGE 1 1 1164 16` and `MICSYNC_DONE ... rc=0`.

If `micsync` has no stored segment, capture one first with `micsegment 300`
(or `micsegment 1000`) and then `micsegment list` / `micsync 1`.

## 4. Audio subsystem tests

- Raw PDM capture: `micaudio 200`
- Opus encode diagnostic: `micaudio_opus 200 celt` / `micaudio_opus 200 celt dump`
- Store segment: `micsegment 300`; inspect: `micsegment list`,
  `micsegment read 1`, `micsegment read 1 dump`
- HPKE seal/open: `micsegment seal <seq> <pubkey_hex>`; host open procedure and
  vectors are in `docs/evidence/device-audio-hpke-encryption-2026-12-18.md`.
  Never paste real recipient private keys into logs/repo.
- Live USB protobuf: `micstream 1000` emits `PendantAllMsg.real_time_audio_data`
  hex lines (capture/parse details in
  `docs/evidence/device-audio-stream-protobuf-2026-12-18.md`).
- Stored USB sync: `micsync 1` (or no arg for all stored plaintext segments).

## 5. nRF7002 RPU patch + Wi-Fi tests

The 87,522 B system-mode RPU patch lives in internal partition
`0xE8000..0x100000`; re-upload (only if erased/replacing) with:

```sh
.venv/bin/python build/custom-fw/upload_wlan_patch.py \
  --port /dev/cu.usbmodem1101
```

It writes 64-byte chunks via `wlanpatch`, verifies raw CRC `0x18a75d64`, and
checks header `sig=0xdead1eaf len=87470`. On a normal already-provisioned device
you do not need to re-upload; check with `wlanpatch info`.

Scan and STA/DHCP/UDP test (use your own AP/SSID/passphrase; do not commit
credentials):

```sh
.venv/bin/python - <<'PY'
import sys, socket, threading
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem1101') as s:
    print(s.cmd('wlanscan', wait=12).splitlines()[-1])
    print(s.cmd('wlansta <SSID> <PASSPHRASE>', wait=35))
    print(s.cmd('wlanstatus'))
PY
```

For UDP echo, run a host responder on the same LAN (e.g.
`build/custom-fw/udp_echo_test.py 39000 45`, or any UDP socket that replies
`ECHO:<data>`), then on device:

```text
wlanudp <host_lan_ipv4> 39000 pendant-wifi-udp-echo
```

Expected: `HOST_UDP_RX ... pendant-wifi-udp-echo`, device line
`WLANUDP ... sent=... poll_rc=1 recv=... reply=ECHO:pendant-wifi-udp-echo rc=0`.
`wlansta` polls real `WIFI_IFACE_STATUS` + IPv4 and reports
`WLANSTA_DONE ok=1 stage=dhcp ... ip=<ip>`. Credentials are not persisted
across reboot.

## 6. BLE GATT + stock audio envelope test

The net core runs our B0N-signed HCI IPC controller; if `NET1` is missing the app
auto-flashes it via PCD on boot. For manual reflash: `netupdate` (destructive to
net core image; normally not needed).

With the device advertising `Pendant` (`blestatus ready=1 adv_rc=0`) and at
least one stored audio segment present:

```sh
.venv/bin/python build/custom-fw/ble-proto-bleak-test.py \
  2>&1 | tee build/custom-fw/ble-proto-bleak-test-$(date +%F).log
```

Expected:
- host finds `Pendant` (`6145FE8C-D5D1-A51B-A2B1-A68ED7961235`), MTU 247;
- 2-fragment `SetDeviceName(300 B)` reassembled;
- batch page `STORAGE ... ingest=2 session=1 run=1 seq=1 index=1 ... chunks=18
  audio=16 packets=16 ... toc_celt=16`, `BATCH_OK= True`;
- live `RT_MSGS >= 13` with `stream=1`, `opus_len=60`, `toc=0xb8`,
  `sizes=[320]`, `RT_OK= True`, `RT_AFTER_STOP_MSGS= 0`;
- shell `blestatus` after disconnect: `rx_errors=0 mode=0`, `FINAL_RC= 0`.

The test file is local under gitignored `build/custom-fw/`; it uses generated
protobuf bindings from `refs/jonathan-tipper__pendant-local/src`.

## 7. Cold reboot regression

```sh
.venv/bin/python - <<'PY'
import sys, time
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem1101') as s:
    try: s.raw('kernel reboot cold', wait=1.0)
    except Exception as e: print('reboot:', type(e).__name__)
time.sleep(3)
with PendantShell('/dev/cu.usbmodem1101') as s:
    for cmd in ('netstatus', 'blestatus', 'wlanpatch info', 'wlanstatus',
                'micsegment list', 'wlanscan', 'micsync 1'):
        print('---', cmd)
        print(s.cmd(cmd, wait=12))
PY
```

Then optionally rerun the BLE test above to confirm BLE envelope/audio after
reboot. Final-app evidence: `build/custom-fw/wifi-udp-reboot-regression-2026-12-18.log`
and `build/custom-fw/ble-proto-bleak-test-final-2026-12-18.log`.

## 8. Net-core / offline tools reference

- Net-core source/build: `build/custom-ble-net` (HCI IPC controller, net
  overlay shrinks shared SRAM to `0xF000`). Signed image:
  `build/custom-ble-net/signed_by_b0_ble.bin` (126,244 B). App embeds it via
  `build/custom-fw/src/src/net_image.S`; `CMakeLists.txt` has an
  `OBJECT_DEPENDS` on the signed binary so `.incbin` updates relink.
- Offline B0N emulator evidence: `build/custom-ble-net/b0n-verify.log`.
- Pre-lock exploit/offline proof artifacts: see `docs/zcbor-idle-hijack-exploit.md`,
  `docs/adversarial-verify-idle-frame-exploit-2026-12-18.md`,
  `docs/prelock-exploit-payload-plan.md`, `sim/`, `build/b0n-harness/`.
- Host audio decoder: `tools/audio/decode.py` (README in `tools/audio/`).

## 9. Safe shutdown / recovery notes

- There is currently no software System-OFF/shipping-mode shell command in the
  owned app. A cold reset (`kernel reboot cold`) or unplugging USB while idle is
  safe; on battery the app keeps running idle and advertising BLE.
- Before unplugging after tests, confirm no active stream/write: `blestatus`
  shows `connected=0 mode=0`; `wlanstatus` shows idle or complete with no test
  traffic; no `micstream`/`micsync` command is running.
- Loader recovery (`recovery` from shell → `2FE3:0110`) is the restore path for
  any experimental app. Do not erase/overwrite the loader unless explicitly
  planned with an offline proof and recovery path.
