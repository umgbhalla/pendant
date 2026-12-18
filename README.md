# pendant

Reverse engineering the Limitless Pendant (nRF5340 + nRF7002, Zephyr) and
building owner-controlled, local-first firmware. Private repository; see
`CLAUDE.md`, `GOAL.md`, and `docs/`.

## Status — WIN STATE 3 ACHIEVED (2026-12-18)

The device runs our own signed firmware persistently with our loader/trust root,
our net-core image, local audio, BLE GATT + stock audio protobufs, and nRF7002
Wi-Fi STA/DHCP/UDP. No SWD probe, flashing adapter, glitcher, or PCB/voltage
modification was used.

```text
stock serial recovery
  └─ zcbor idle-frame exploit ──▶ our loader (EC-P256 trust root) ──▶ our app
                                                                        │
                        ┌───────────────────────────────────────────────┘
                        ▼
   recovery · USB shell · BLE GATT · Wi-Fi STA · audio/Opus · flash · HPKE
```

```text
final pendant app:  824,588 B signed / 824,436 B raw   imgtool verify OK
loader:             53,672 B  sha256 fee2b4dc…d010     unchanged
http://device:      /dev/cu.usbmodem1101 · CEEC651DF709FDA6 (renumbers on boot)
USB:                app 2FE3:0111 “Pendant Own App” · recovery 2FE3:0110
power build:        264,943 B signed · 2FE3:0112 “Pendant Power Monitor” · BLE :58 · LED control + telemetry
```

- Goal tracker: [`GOAL.md`](GOAL.md)
- Complete work summary: [`docs/project-summary-2026-12-18.md`](docs/project-summary-2026-12-18.md)
- Evidence index: [`docs/evidence/README.md`](docs/evidence/README.md)
- Architecture, apps, OTA & roadmap: [`docs/architecture-and-roadmap-2026-12-18.md`](docs/architecture-and-roadmap-2026-12-18.md)
- Swarm synthesis (product thesis, UX pins, host PLP/1, OTA shim, power plan): [`docs/swarm-synthesis-2026-12-18.md`](docs/swarm-synthesis-2026-12-18.md)
- Host quick wins (pendantctl, MQTT/HA, live USB mic, memo transcript, baseline): [`docs/evidence/host-quickwins-2026-12-18.md`](docs/evidence/host-quickwins-2026-12-18.md)
- Build/flash/test runbook: [`REPRODUCE.md`](REPRODUCE.md)

## Internal flash (1 MiB)

```text
0x00000  loader             80 KiB   our MCUboot · EC-P256 verifies app
0x14000  app slot          808 KiB   own app + embedded 126 KiB BLE controller
0xDE000  audio store        40 KiB   5 × 8 KiB OPNDOP1 slots
0xE8000  nRF70 RPU patch    96 KiB   87,522 B system-mode nRF70.bin
0x100000
```

The RPU patch is never embedded in the app; `build/custom-fw/upload_wlan_patch.py`
writes it over the USB shell with on-device CRC verification.

## System map

```text
PDM mic ──▶ Opus CELT ──▶ OPNDOP1 ──▶ flash slots ──▶ USB / BLE protobuf sync
                                          │
                                          └─▶ HPKE seal (OPNDES1, kind=2)

BLE host ──HCI IPC──▶ net-core controller (126,244 B B0N-signed)
nRF7002  ──QSPI─────▶ RPU patch 0xE8000..0x100000 ──▶ STA + WPA2 + DHCP/UDP

running app ──recovery──▶ loader CDC 2FE3:0110 ──signed image──▶ app slot
                                                                    │ reset
                                                                    ▼
                                                                 boots app
```

## Hardware-verified subsystems

| Area | Verified capability | Evidence |
|---|---|---|
| Ownership | loader replacement, signed app boot, recovery trigger | `device-owned`, `device-recovery-trigger` |
| Net core | own B0N-signed HCI controller, PCD auto-recovery, `NET1` heartbeat | `device-net-core-owned`, `device-ble-gatt-nrf5340` |
| PDM / Opus | 16 kHz mono PDM capture; Opus 1.6.1 fixed-point CELT, 24 kbit/s, 60-B packets | `device-local-audio`, `device-audio-opus` |
| Storage | OPNDOP1 durable 5-slot flash store; CRC/readback; reboot persistence | `device-audio-segment-store` |
| HPKE | RFC 9180 P-256/HKDF-SHA256/AES-256-GCM sealing; host open exact payload | `device-audio-hpke-encryption` |
| USB proto | live `RealTimeAudioData`; stored `StorageBufferMsg`/`FlashPage`; libopus decode | `device-audio-stream-protobuf`, `device-audio-flashpage-sync` |
| Wi-Fi | nRF7002 probe; RPU patch persist; real scans; WPA2 association + DHCP + UDP echo | `device-wifi-nrf7002-*`, `device-wifi-sta-udp` |
| BLE | stock UUIDs `632de001/2/3`; MTU 247; stock envelope; batch/live audio; reboot | `device-ble-gatt-nrf5340`, `device-ble-proto-audio` |
| Power probe | clean BLE-only build; BQ27427 battery/CPU telemetry; RGB LED + BLE control; cool idle baseline + LED A/B | `device-power-telemetry-2026-12-18` |
| Host quick wins | `pendantctl` JSON/watch/RPC; MQTT/HA BLE bridge; live USB mic bridge; memo Ogg/WAV + local transcript; power baseline gate | `host-quickwins-2026-12-18` |

## Two firmware builds on the same loader

```text
full pendant app  (2FE3:0111, BLE :56)   power monitor app  (2FE3:0112, BLE :58)
  audio · HPKE · BLE · Wi-Fi STA           BLE-only · BQ27427 · CPU load ·
  stock protobuf transports                 net heartbeat · RGB LED control
  app slot 99.66% flash (frozen reference)  32.01% flash · 38.57% RAM
```

Both are signed with the same local EC-P256 key and flash through the same loader
recovery path. The power monitor was built to isolate heat/current causes:
charging drew ~88 mA at ~33–34 °C; on battery idle CPU load was 0–0.1% and
temperature fell toward room temperature. Controlled off→green→off A/B showed no
measurable green-LED battery-slope increase beyond noise (CPU ≤0.1%).

## Current shell commands

**Full app:** `recovery`, `kernel reboot cold`, `netstatus`, `netupdate`,
`micaudio`, `micaudio_opus`, `micsegment`, `micstream`, `micsync`, `wlanpatch`,
`wlanscan`, `wlansta`, `wlanstatus`, `wlanudp`, `blestatus`, `blesend`, `bleadv`.

**Power monitor:** `battery [read]`, `telemetry`, `led [r g b|off]`,
`blestatus`, `bleadv`, `recovery`, `reboot`, `netstatus`, `netupdate`.

```sh
.venv/bin/python - <<'PY'
import sys; sys.path.insert(0, 'tools/usb')
from pendant_shell import PendantShell
with PendantShell('/dev/cu.usbmodem101') as s:
    print(s.cmd('blestatus'))
PY
```

Host log for power-monitor telemetry over BLE:

```sh
.venv/bin/python build/power-fw/ble_battery_log.py --seconds 180
```

## Build & flash

```sh
# app build (NCS v3.4.0 toolchain)
PATH=/opt/nordic/ncs/toolchains/ccc010f809/bin:$PATH \
ZEPHYR_BASE=/Users/zeus/ncs/v3.4.0/zephyr \
ZEPHYR_TOOLCHAIN_VARIANT=zephyr \
ZEPHYR_SDK_INSTALL_DIR=/opt/nordic/ncs/toolchains/ccc010f809/opt/zephyr-sdk \
west build -b open_pendant/nrf5340/cpuapp --sysbuild \
  -s build/custom-fw/src -d build/custom-fw/build

/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  /Users/zeus/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py verify \
  --key build/custom-fw/keys/custom-app-ec256.pem \
  build/custom-fw/build/src/zephyr/zephyr.signed.bin

# enter loader recovery from the app shell, then upload + reset
/opt/nordic/ncs/toolchains/ccc010f809/bin/python \
  build/custom-fw/upload_app.py --port /dev/cu.usbmodem101 --reset
```

See [`REPRODUCE.md`](REPRODUCE.md) for full audio, Wi-Fi, BLE, net-core, and
reboot regression steps.

## Layout

- `GOAL.md` — win-state tracker and evidence links
- `docs/architecture-and-roadmap-2026-12-18.md` — apps, integrations, feature
  control, OTA design, unlocks and clean-firmware roadmap
- `docs/project-summary-2026-12-18.md` — complete closeout of phase 2
- `docs/evidence/` — per-milestone hardware logs and evidence index
- `docs/` — protocol maps, audits, RE notes, design material
- `REPRODUCE.md` — current build/flash/test runbook
- `tools/usb/` — probe-free shell/BLE/RAM/exec/payload tools
- `tools/host/` — `pendantctl` USB status/watch/JSON-RPC, MQTT/HA BLE bridge, low-power baseline gate
- `tools/audio/` — local FlashPage → WAV decoder, live USB mic bridge, memo export + local transcript
- `sim/` — Renode pre-lock harnesses
- `vendor/limitful` — git submodule of our fork [`umgbhalla/limitful`](https://github.com/umgbhalla/limitful) (MIT local client engine; parent `andreibondarev/limitful`)
- `refs/`, `dumps/`, `build/` — gitignored local reference/dump/build data

## Constraints

- No SWD probe, flashing adapter, glitcher, or PCB/voltage modifications.
- All RE, builds, emulators, fuzzers and tooling run locally on this laptop.
- One device client at a time through `PendantShell`; only main session touches
  hardware; destructive commands need explicit owner approval.
- Never publish vendor binaries/dumps; `refs/`, `dumps/`, `build/` stay gitignored.
- New subagents must use `opencode-go/deepseek-v4.1-flash` and never touch
  hardware.

## Current device state

- Device currently runs the **full Pendant Own App** (restored via loader
  recovery for quick-win audio tests; BLE `F6:CE:36:12:34:56`, USB `2FE3:0111`,
  test segments seq=1..3 in flash). The power-monitor build remains at
  `build/power-fw/build/src/zephyr/zephyr.signed.bin` (`2FE3:0112`, BLE
  `F6:CE:36:12:34:58`, RGB LED/control + telemetry).
- Both images flash through the unchanged loader recovery (`2FE3:0110`).
- Next product work (per rebuilt `GOAL.md`): P0 tracked clean firmware
  foundation, read-only pin/hardware truth probe, NAND scratch gate, then P1
  Private Moment Loop MVP. A true macOS virtual-mic loopback driver is paused
  by owner preference; use the USB live bridge/UDP/FIFO/CoreAudio path.
- Optional hardening: Wi-Fi credential persistence, BLE SMP bonding/encryption,
  recipient-key enrollment UX, in-field OTA staging/apply, button/haptic/IMU
  drivers, and clean modular feature profiles.
