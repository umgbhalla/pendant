# pendant

Reverse engineering the Limitless Pendant (nRF5340 + nRF7002, Zephyr) and
building owner-controlled, local-only firmware. Private repository; see
`CLAUDE.md`, `GOAL.md`, and `docs/`.

## Current status — WIN STATE 3 ACHIEVED (2026-12-18)

The device runs our own signed firmware persistently, with our own loader/trust
root, our own net-core image, local audio pipeline, BLE GATT + stock audio
protobufs, and nRF7002 full system/STA + WPA2 association + DHCPv4 + UDP
transport. No SWD probe, flashing adapter, glitcher, or PCB/voltage mods were
used.

```text
1. Persistent custom app-core control              [✓ ACHIEVED]
2. Own loader / trust root                         [✓ ACHIEVED]
3. Own rest of device: net/audio/BLE/Wi-Fi         [✓ ACHIEVED]

Final app:  824,588 B signed / 824,436 B raw  ·  imgtool verify OK
Loader:     53,672 B unchanged (sha256 fee2b4dc…d010)
Flash:      824,436 / 827,226 B (99.66%, 2,790 B free)
RAM:        448,544 / 450,560 B (99.55%, 2,016 B free)
Device:     /dev/cu.usbmodem1101 · serial CEEC651DF709FDA6
USB:        app 2FE3:0111 “Pendant Own App” · recovery 2FE3:0110
```

Full details: `GOAL.md` (goal tracker) and
`docs/project-summary-2026-12-18.md` (complete work summary).
Evidence index: `docs/evidence/README.md`.
Build/flash/test runbook: `REPRODUCE.md`.

## Device and ownership

- **Hardware**: Limitless Pendant desk unit, nRF5340 app + net cores, nRF7002
  Wi-Fi, PDM microphone, SPI NAND, bq27427 fuel gauge @0x55, lsm6dsm IMU @0x6a.
- **Stock baseline**: firmware 1.1.5 (`0e21a768aec0`), Zephyr 3.5.99 / NCS
  `3758bcbfa5cd`, MCUboot; original app 522,924 B.
- **Ownership path**: software-only pre-lock exploit:
  `zcbor recursion → idle exception-frame hijack → SRAM shellcode → NVMC loader
  rewrite`, proven offline then executed over USB serial recovery.
- **Trust root**: our overwrite-only single-slot MCUboot loader at
  `0x0–0x13FFF`, built with our local EC-P256 key; validates and boots our
  signed app at `0x14000`.
- **Net core**: our B0N-signed HCI IPC controller (built from NCS `hci_ipc`,
  raw 126,068 B / signed 126,244 B) embedded in the app and auto-flashed via
  stock B0N PCD when the `NET1` heartbeat is missing. Offline B0N emulator and
  on-device recovery verified.
- **Recovery**: app shell `recovery` sets nRF GPREGRET boot mode and resets into
  our loader CDC recovery `2FE3:0110`; `upload_app.py` writes a signed app to
  the app slot and resets. Any signed app variant can be tested and the known-good
  app restored without hardware debuggers.

## Final internal-flash layout (1 MiB)

```text
0x00000 ┌────────────────────────────────────────────┐
        │ Loader (our MCUboot, 53,672 B / 80 KiB)    │ 0x0..0x13FFF
0x14000 ├────────────────────────────────────────────┤
        │ App slot (own app + embedded 126 KiB BLE   │ 0x14000..0xDDFFF
        │ controller; raw 824,436 B, signed 824,588 B)│ 0xCA000 = 827,392 B span
0xDE000 ├────────────────────────────────────────────┤
        │ Audio segment store: 5 × 8 KiB slots       │ 0xDE000..0xE7FFF
        │ (64-B CRC commit header + 8,128-B payload) │
0xE8000 ├────────────────────────────────────────────┤
        │ nRF7002 RPU patch partition (96 KiB)       │ 0xE8000..0xFFFFF
        │ holds 87,522 B system-mode nrf70.bin       │
0x100000└────────────────────────────────────────────┘
```

The RPU patch is never embedded in the app; `build/custom-fw/upload_wlan_patch.py`
writes it over the USB shell with on-device CRC verification.

## Implemented subsystems (hardware-verified)

| Area | What works | Key evidence |
|---|---|---|
| Loader / recovery | App boots from flash; `recovery` → CDC `2FE3:0110`; signed app upload/reset/logs | `docs/evidence/device-owned-2026-12-18.md`, `device-recovery-trigger-2026-12-18.md` |
| Net core | Own B0N-signed 126,244 B HCI controller; PCD auto-recovery; `NET1` heartbeat | `docs/evidence/device-net-core-owned-2026-12-18.md`, `device-ble-gatt-nrf5340-2026-12-18.md` |
| PDM audio | `micaudio` captures 16 kHz mono PDM with safe rail/clock stop; real nonzero data verified | `docs/evidence/device-local-audio-2026-12-18.md` |
| Opus | `micaudio_opus` fixed-point Opus 1.6.1 CELT low-delay, 16 kHz mono, 24 kbit/s CBR, 60-B packets, ~13.8 ms/frame | `docs/evidence/device-audio-opus-2026-12-18.md` |
| Segment store | `micsegment` builds OPNDOP1 v1 segments + lookahead flush and stores them in 5 internal-flash slots with CRC/readback verification | `docs/evidence/device-audio-segment-store-2026-12-18.md` |
| HPKE | `micsegment seal` seals segments with RFC 9180 base P-256/HKDF-SHA256/AES-256-GCM via PSA into OPNDES1 kind=2 records; host HPKE open matches payload | `docs/evidence/device-audio-hpke-encryption-2026-12-18.md` |
| USB live stream | `micstream` emits stock `PendantAllMsg.real_time_audio_data` frames; generated protobuf + libopus decode verified | `docs/evidence/device-audio-stream-protobuf-2026-12-18.md` |
| USB stored sync | `micsync` emits stock `PendantAllMsg.storage_buffer` / `StorageBufferMsg` / `FlashPage` pages | `docs/evidence/device-audio-flashpage-sync-2026-12-18.md` |
| nRF7002 probe/patch | `wlanprobe` validates power/QSPI/RPU registers; `wlanpatch` upload/CRC/persist of 87,522 B system-mode patch | `docs/evidence/device-wifi-nrf7002-probe-2026-12-18.md`, `device-wifi-nrf7002-scan-2026-12-18.md` |
| Wi-Fi scan/STA | Full `nrf_wifi` system/STA + WPA2-Personal supplicant; `wlanscan` real 2.4/5 GHz BSSes; `wlanstatus` | `docs/evidence/device-wifi-nrf7002-scan-2026-12-18.md`, `device-wifi-nrf7002-sta-2026-12-18.md` |
| Wi-Fi WPA2/DHCP/UDP | `wlansta` state 9 (`WIFI_STATE_COMPLETED`), DHCPv4 IP `192.168.1.36`, `wlanudp` bidirectional host echo `sent=23 recv=28 rc=0` | `docs/evidence/device-wifi-sta-udp-2026-12-18.md` |
| BLE GATT | Own net controller; stock UUIDs `632de001/2/3`; name `Pendant`; address `F6:CE:36:12:34:56`; MTU 247; write/notify | `docs/evidence/device-ble-gatt-nrf5340-2026-12-18.md` |
| BLE stock audio | `BLEMessageFromNative/PendantToNative` envelope; `DownloadFlashPages` batch → `StorageBufferMsg`, live → `RealTimeAudioData`; clean stop | `docs/evidence/device-ble-proto-audio-2026-12-18.md` |
| Reboot regression | Final app survives `kernel reboot cold`: NET1, RPU patch, Wi-Fi scan, stored seq1 audio + `micsync`, BLE batch/live | `docs/evidence/device-wifi-sta-udp-2026-12-18.md` |

## Current app shell commands

Custom commands retained in the final app (generic Zephyr `device`/`date`/
`devmem`/thread shell commands were disabled to fit BLE):

- `recovery` — reboot into loader CDC recovery (`2FE3:0110`)
- `kernel reboot cold` — cold reboot
- `netstatus` — show `NET1` heartbeat / PCD / SPU EXTDOMAIN state
- `netupdate` — reflash embedded own net-core image via PCD
- `micaudio [ms]` — raw PDM capture diagnostic
- `micaudio_opus [ms] [celt|voip] [dump]` — live PDM → Opus encode diagnostic
- `micsegment [ms] | list | read <seq> [dump] | seal <seq> <pubkey_hex>` — OPNDOP1 store + HPKE sealing
- `micstream [ms]` — live USB protobuf `RealTimeAudioData`
- `micsync [seq]` — stored USB protobuf `StorageBufferMsg`/`FlashPage`
- `wlanpatch info|erase|write <off> <hex>|crc <len>` — inspect/upload nRF7002 RPU patch partition
- `wlanscan` — real nRF7002 scan
- `wlansta <ssid> [psk]` — WPA2 STA connect + DHCPv4 (polls actual Wi-Fi state)
- `wlanstatus` — STA state/SSID/channel/RSSI/security/IPv4
- `wlanudp <ipv4> <port> <payload>` — UDP datagram + reply wait (3 s)
- `blestatus` — BLE state/MTU/counters/envelope/stream counters
- `blesend <text>` — raw notification on stock notify characteristic
- `bleadv` — restart BLE connectable advertising

Example:

```sh
.venv/bin/python - <<'PY'
import sys
sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem1101') as s:
    print(s.cmd('blestatus'))
PY
```

Host verification tools (local, gitignored `build/custom-fw/`):

- `build/custom-fw/upload_app.py` — signed app uploader via loader recovery
- `build/custom-fw/upload_wlan_patch.py` — RPU patch uploader via `wlanpatch`
- `build/custom-fw/ble-proto-bleak-test.py` — `bleak` stock BLE envelope/audio test
- `build/custom-fw/udp_echo_test.py` — local UDP echo responder for `wlanudp`
- Hardware logs: `build/custom-fw/*2026-12-18.log`

## Build / flash / test

See **`REPRODUCE.md`** for the exact current commands. Summary:

```sh
# App build (NCS v3.4.0 toolchain)
PATH=/opt/nordic/ncs/toolchains/ccc010f809/bin:$PATH \
ZEPHYR_BASE=/Users/zeus/ncs/v3.4.0/zephyr \
west build -b open_pendant/nrf5340/cpuapp --sysbuild \
  -s build/custom-fw/src -d build/custom-fw/build

# Verify signature
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  /Users/zeus/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py verify \
  --key build/custom-fw/keys/custom-app-ec256.pem \
  build/custom-fw/build/src/zephyr/zephyr.signed.bin

# Enter loader recovery from the app shell, then upload + reset
# (send `recovery` through PendantShell, wait for 2FE3:0110)
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  build/custom-fw/upload_app.py --port /dev/cu.usbmodem1101 --reset
```

Source trees are local in `build/custom-fw/src` (app/shared overlays/config)
and `build/custom-ble-net` (net-core HCI controller + signing artifacts). Keys
are local under `build/custom-fw/keys` and `build/custom-net/keys` and are not
committed. NCS vendor RPU firmware is local under `~/ncs/v3.4.0/...` and not
committed.

## Repository layout

- `GOAL.md` — live goal tracker, win-state checklist, subsystem status
- `docs/project-summary-2026-12-18.md` — complete closeout of work, architecture,
  final artifacts, evidence map, dead ends, optional hardening
- `docs/evidence/` — hardware evidence documents + index (`docs/evidence/README.md`)
- `docs/` — reverse-engineering notes, protocol maps, audits, BLE/FW analysis
- `REPRODUCE.md` — current build/flash/test/recovery runbook
- `tools/usb/` — probe-free shell/BLE/ram-exec/payload tools
- `tools/audio/` — local FlashPage → WAV decoder
- `sim/` — Renode pre-lock harnesses
- `vendor/limitful` — vendored MIT local client engine
- `refs/`, `dumps/`, `build/` — gitignored local reference/dump/build data

## Constraints

- No hardware: no SWD probe, flashing adapter, glitcher, or PCB/voltage mods.
- Local only: all RE, builds, emulators, fuzzers, and tooling run on this laptop;
  no cloud/remote agents for this project.
- One device client at a time: `PendantShell` serializes serial access; only the
  main session operates hardware.
- Destructive shell commands require explicit owner approval; dump/back up first.
- Never publish vendor binaries/dumps: `refs/`, `dumps/`, `build/` stay
  gitignored; the repository is private.
- New subagents must use `opencode-go/deepseek-v4.1-flash` and never touch
  hardware.

## Current device state / optional future work

- Device is currently booted on the final app after a cold reboot, BLE
  advertising as `Pendant`, Wi-Fi STA idle (`state=0`; association/credentials
  not persisted across reboot — run `wlansta` to reconnect).
- Optional hardening (not required for win state 3): Wi-Fi credential
  persistence, BLE SMP bonding/encryption, recipient-key enrollment UX,
  HPKE→stock `EncryptedBytes` mapping, non-destructive `DeleteFlashPage` erase,
  plus future app variants/debug tooling (e.g., USB/BLE HID keyboard, live host
  UI, IMU/fuel-gauge drivers, profiling/power tuning).
- All child subagent research sessions are finished/idle and their outputs are
  integrated into `docs/` and `GOAL.md`; no active background subagent remains.
