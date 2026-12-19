# Limitless Pendant — complete project summary and closeout (2026-12-18)

> **Historical closeout snapshot (2026-12-18).** Current live status/priorities: [GOAL.md](../../../GOAL.md); docs map: [docs/README.md](../../README.md); evidence index: [docs/evidence/README.md](../../evidence/README.md).

Owner's own desk unit. Goal: understand the stock firmware end to end, own the
device persistently through software only, and replace it with local-first
firmware. **Result: all three win states achieved; no hardware probe, flashing
adapter, glitcher, or PCB/voltage modification was used.**

Authoritative live tracker: `GOAL.md`.
Current runbook: `REPRODUCE.md`.
Evidence index: `docs/evidence/README.md`.

## 1. Final status

```text
Win state 1 — persistent custom app-core control          ACHIEVED 2026-12-18
Win state 2 — own loader / trust root                     ACHIEVED 2026-12-18
Win state 3 — own rest of device                          ACHIEVED 2026-12-18
  · own net-core image + PCD recovery                     hardware verified
  · local PDM → Opus → OPNDOP1 storage pipeline           hardware verified
  · HPKE sealing of stored segments                       hardware verified
  · USB local protobuf streaming + stored-page sync       hardware verified
  · nRF7002 nRF70 FW patch + full system/STA + scan       hardware verified
  · WPA2 association + DHCPv4 + IPv4/UDP transport        hardware verified
  · BLE GATT + stock envelope + audio protobufs           hardware verified
  · cold-reboot persistence/regression                    hardware verified
```

Final device state: booted on the final signed app, BLE advertising as
`Pendant`, Wi-Fi STA idle (`state=0`; credentials are not persisted across
reboot). Safe to leave idle/unplug after flash operations complete.

## 2. Device and original problem

- **SoC / stacks**: nRF5340 app + net cores, nRF7002 Wi-Fi companion, Zephyr
  3.5.99 / NCS `3758bcbfa5cd`, MCUboot, SPI NAND, PDM mic, bq27427 fuel gauge
  @0x55, lsm6dsm IMU @0x6a, opus codec/beamformer in stock image.
- **Stock baseline**: fw 1.1.5 (`0e21a768aec0`), app image 522,924 B; primary
  app slot area 5 at `0x14000`, secondary area 3 on NAND.
- **Device identifiers**: app USB `2FE3:0111` “Pendant Own App” on
  `/dev/cu.usbmodem1101`; serial `CEEC651DF709FDA6`.
- **Problem**: stock firmware was proprietary, cloud-tied, and vendor was
  winding down. We wanted full local ownership and the ability to reflash and
  extend the device without a debug probe.

## 3. Ownership chain (software-only pre-lock exploit)

1. **Reverse engineering and offline proofs**
   - Decoded stock SPU flash/region locks (`FLASHREGION[0..4]=0x115`,
     `RAMREGION[0]=0x104`) and MCUboot loader geometry.
   - Found the pre-lock window before `fprotect_area(0, 0x14000)`.
   - Built Renode harnesses, Unicorn RAM/loader simulators, zcbor recursive-skip
     model, and B0N PCD-copy emulator.
2. **Exploit primitive**
   - Crafted stock serial image-upload CBOR to recursively skip a deeply nested
     value, overwriting the idle exception frame/context.
   - Redirected execution into SRAM shellcode that verified CRCs, erased
     `0x0–0x13FFF` via NVMC, wrote our loader, verified readback, and reset.
3. **Hardware execution**
   - Replaced stock MCUboot with our overwrite-only single-slot loader
     (**53,672 B**, `0x0–0x13FFF`) built with our EC-P256 key.
   - Our signed app boots at `0x14000`; stock recovery is gone; our loader
     validates the signature at every boot.
   - Shell `recovery` sets nRF GPREGRET boot mode and resets into loader CDC
     recovery `2FE3:0110`; signed app upload/reset cycle is repeatable
     (`upload_app.py`).

Key evidence:
`docs/evidence/device-owned-2026-12-18.md`,
`docs/evidence/device-recovery-trigger-2026-12-18.md`,
`docs/evidence/device-recovery-state-2026-12-18.md`,
`docs/archive/exploit/zcbor-idle-hijack-exploit.md`,
`docs/archive/exploit/adversarial-verify-idle-frame-exploit-2026-12-18.md`,
`docs/archive/exploit/prelock-exploit-payload-plan.md`.

## 4. Final firmware architecture

### 4.1 Internal-flash layout (1 MiB)

| Region | Range | Size | Contents |
|---|---|---|---|
| Loader | `0x00000–0x13FFF` | 80 KiB | our MCUboot / trust root (53,672 B used) |
| App slot | `0x14000–0xDDFFF` | 808 KiB (`0xCA000`) | own app + embedded BLE net-core controller; max raw image 824,436 B currently, signed 824,588 B; linker region 827,226 B |
| Audio store | `0xDE000–0xE7FFF` | 40 KiB | 5 × 8 KiB OPNDOP1 slots (`pendant_storage`); 64-B CRC commit header + up to 8,128 B payload |
| nRF70 patch | `0xE8000–0xFFFFF` | 96 KiB | 87,522 B vendor system-mode `nrf70.bin`, loaded in 4 KiB chunks with SHA-256 check |

### 4.2 Loader / app / recovery

- **Loader**: 53,672 B, sha256 `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`
  (unchanged throughout phase-2 work), our local EC-P256 key.
- **Final app**:
  - raw **824,436 B** (`0xC95BC`), CRC32 `0x69395116`,
    sha256 `c5fe16a5ecd8999596e4d59f93e493bb4d9689e2411b71f8c79cdc86876ef981`
  - signed **824,588 B** (`0xC950C`), CRC32 `0xbdb1c870`,
    sha256 `2624530432e1880a116140152e67b4156e043f831f4a0050dfe86fd11fdc617a`
  - `imgtool verify` digest
    `b81f5a5c5fa3ca98304e364a28745a3d08894f25bd9f93387ecdf8c2f6aa1105`
  - linker: **FLASH 824,436 / 827,226 B (99.66%, 2,790 B free)**,
    **RAM 448,544 / 450,560 B (99.55%, 2,016 B free)**
  - uploaded via loader recovery in 69.8 s
    (`build/custom-fw/update-app-wifi-udp-2026-12-18.log`), reset rc=0.
- **Local source**: `build/custom-fw/src` (gitignored build tree; key/config
  overlays under `build/custom-fw/src/sysbuild/`). Generic Zephyr `device`,
  `date`, `devmem`, and thread shell commands were disabled to fit BLE; custom
  commands remain.

### 4.3 Net core

- Our net-core HCI IPC controller built from NCS `zephyr/samples/bluetooth/hci_ipc`
  in `build/custom-ble-net`, target `open_pendant/nrf5340/cpunet`:
  - raw 126,068 B, sha256 `c32917dc…34cf9`;
  - B0N-signed 126,244 B, sha256 `cf380f23…780802`, using our local net key;
  - offline B0N PCD-copy emulator passed (`spin_copy_success`, PCD DONE,
    flash matches; `build/custom-ble-net/b0n-verify.log`).
- App embeds the signed image via `src/net_image.S`; app startup checks shared
  SRAM `NET1` heartbeat at `0x2007EFF0`/`0x2007EFF4` and auto-flashes the
  embedded image via stock B0N PCD (offset `0x8800`) if missing.
- Both cores shrink `sram0_shared` to `0xF000` so the heartbeat word sits
  outside OpenAMP vrings.
- `netstatus` reports heartbeat/PCD/SPU state; `netupdate` manually reflashes
  the embedded controller. `NET1` count increments across two reads and across
  `kernel reboot cold`; `pcd=0xf103ce5d` verified after PCD recovery.

Evidence:
`docs/evidence/device-net-core-owned-2026-12-18.md`,
`docs/evidence/device-ble-gatt-nrf5340-2026-12-18.md`.

### 4.4 Local audio pipeline

1. **PDM capture (`micaudio`)**: app-core PDM peripheral on CLK P0.04 / DIN
   P0.05 / power-enable P1.01, PCLK32M 1.280 MHz, 16 kHz/16-bit mono; safe
   rail/clock stop + scrub; hardware verified nonzero samples/RMS.
2. **Opus encode (`micaudio_opus`)**: vendored Opus 1.6.1 fixed-point,
   CELT low-delay profile (default), 16 kHz mono, 24 kbit/s CBR, 60-byte
   packets, 320-sample/20 ms frames, ~13.8 ms/frame, encoder worker on dedicated
   64 KiB stack. Host libopus decoded captured packets.
3. **OPNDOP1 segment store (`micsegment`)**: 80-byte header + 68-byte per-packet
   records (60 B Opus + flush flag/index), appended lookahead flush packet;
   durable `pendant_storage` partition, CRC-protected header written only after
   payload verify/readback; `micsegment list`, `read <seq> [dump]`.
4. **HPKE sealing (`micsegment seal`)**: RFC 9180 base mode P-256 /
   HKDF-SHA256 / AES-256-GCM via PSA; `OPNDES1` header/container + 161-byte
   info; stored as `kind=2` encrypted records with binding metadata; host HPKE
   open recovered exact original OPNDOP1 bytes and libopus decoded trimmed PCM.
5. **USB live protobuf (`micstream [ms]`)**: stock-schema
   `PendantAllMsg.real_time_audio_data` (`stream_id=1`, `first_frame_index`,
   `ts_ms`, 60-B `opus_packet`, packed `frame_sizes=[320]`); worker→shell queue;
   hardware verified 50/50 frames for 1000 ms with generated protobuf + libopus
   decode.
6. **USB stored sync (`micsync [seq]`)**: stock `PendantAllMsg.storage_buffer` →
   `StorageBufferMsg{ingest_type=2, session=1, run=1, seq, index, flash_page}`
   → `FlashPage` with storage-session start/stop chunks and one
   `PendantAudioData{codec_beamforming_data, num_frames=1}` chunk per stored
   packet; parsed with generated bindings and decoded by host libopus.

Evidence:
`docs/evidence/device-local-audio-2026-12-18.md`,
`device-audio-opus-2026-12-18.md`,
`device-audio-segment-store-2026-12-18.md`,
`device-audio-hpke-encryption-2026-12-18.md`,
`device-audio-stream-protobuf-2026-12-18.md`,
`device-audio-flashpage-sync-2026-12-18.md`.

Note: earlier audio docs/experiments used older partition layouts (56/18 slots
at `0x90000` etc.); the final layout has 5 slots at `0xDE000..0xE8000`.
Current seq1 hardware record verified at `0xDE000`.

### 4.5 nRF7002 Wi-Fi

- App-only WLAN overlay wires the nRF7002 DK-standard bus/control pins:
  SCK P0.17, IO0–3 P0.13–16, CSN P0.18, BUCKEN P0.12, IOVDD P0.31, HOST_IRQ
  P0.23.
- `wlanprobe` validated NCS `NRF70_BUSLIB` power → QSPI → RPU wake → register
  reads (`init=0 qspi=0 enable=0`, `rdsr0=0x42`, six sysbus registers match
  defaults, clean power-off).
- Initially scan-only `nrf_wifi` driver + `scan_only/nrf70.bin` patch verified
  real BSSes; upgraded to **full system/STA mode** with
  `SB_CONFIG_WIFI_NRF70_SYSTEM_MODE=y` and
  `SB_CONFIG_WIFI_PATCHES_EXT_FLASH_STORE=y`.
- WPA2-Personal hostap supplicant (PSA/external crypto; WPA3/legacy/WEP/debug
  stripped), native IPv4/UDP/DHCP/sockets.
- 87,522 B system-mode `default/nrf70.bin` stored in dedicated internal
  `nrf70_fw_partition` (`0xE8000..0x100000`), loaded in 4 KiB chunks with
  SHA-256 check; uploaded by `upload_wlan_patch.py` via `wlanpatch`; on-device
  CRC `0x18a75d64`, header `sig=0xdead1eaf images=4 version=0x01020e09 len=87470
  hash=589d3a74`; persists across reboot.
- Local NCS Kconfig fix in `~/ncs/v3.4.0/nrf/sysbuild/Kconfig.mcuboot` avoids
  forcing 2 updateable images with `MCUBOOT_MODE_SINGLE_APP` +
  `EXT_FLASH_STORE`; loader stayed unchanged.
- `wlanscan` returns real 2.4/5 GHz BSSes (`scan_status=0 scan_done=1 wait_rc=0
  rc=0`); `wlanstatus probe_rc=0`.
- `wlansta <ssid> [psk]` now polls `NET_REQUEST_WIFI_IFACE_STATUS` +
  preferred IPv4 instead of relying on an unobserved hostap connect-result
  event. With owner-provided test AP:
  - `WLANSTA_CONNECT_RESULT wait_rc=0 done=1 status=9 connected=1`
    (`WIFI_STATE_COMPLETED`, chan 40, RSSI ~-54, sec=1)
  - `WLANSTA_DHCP wait_rc=0 bound=1 ip=192.168.1.36`
  - `WLANSTA_DONE ok=1 stage=dhcp ssid=Airtel_kush_8093 ip=192.168.1.36`
- `wlanudp <ipv4> <port> <payload>` verified bidirectional IPv4/UDP through the
  offloaded STA interface: host responder at `192.168.1.15:39000` received
  `pendant-wifi-udp-echo-2` from `192.168.1.36:60815`; device got
  `WLANUDP ... sent=23 poll_rc=1 recv=28 reply=ECHO:pendant-wifi-udp-echo-2 rc=0`.
- Credentials/association are not persisted across reboot (owner can re-run
  `wlansta`; optional future persistence).

Evidence:
`docs/evidence/device-wifi-nrf7002-probe-2026-12-18.md`,
`device-wifi-nrf7002-scan-2026-12-18.md`,
`device-wifi-nrf7002-sta-2026-12-18.md`,
`docs/evidence/device-wifi-sta-udp-2026-12-18.md`.

### 4.6 BLE GATT + stock BLE audio transport

- Net-core HCI controller (above) gives BLE 5.4 peripheral with our own app host.
- GATT service exposes stock Limitless UUIDs:
  - service `632de001-604c-446b-a80f-7963e950f3fb` (advertised)
  - write `632de002-604c-446b-a80f-7963e950f3fb` (write/write-without-response)
  - notify `632de003-604c-446b-a80f-7963e950f3fb` + CCC
  - advertised name `Pendant`; fixed locally-administered static random address
    `F6:CE:36:12:34:56` (`bt_id_create` before `bt_enable`) for stable host
    identity; SMP/bonding currently off (open GATT).
- MAC CoreBluetooth UUID `6145FE8C-D5D1-A51B-A2B1-A68ED7961235`; ATT MTU 247.
- Incoming writes are parsed as `BLEMessageFromNativeToPendant`
  (`index=1`, `ble_fragment_seq=2`, `num_fragments=3`, `payload=4`) and
  reassembled into `ServerCommandMsg` (512-B buffer). Parsed commands:
  `RequestData`, `SetCurrentTime`, `DeleteFlashPage` (ack only), and
  `DownloadFlashPages`; unknown commands skipped without error.
- Outgoing `PendantAllMsg` messages are fragmented into
  `BLEMessageFromPendantToNative` envelopes with MTU-derived chunking and
  `-ENOMEM/-EAGAIN` retries.
- `DownloadFlashPages{batch=1,realtime=0}` wakes dedicated `ble_tx` worker
  (2560-B stack) to stream stored plaintext segments using the same
  `micsync_build_segment()` builder as USB: stock `StorageBufferMsg`/`FlashPage`.
- `DownloadFlashPages{batch=0,realtime=1}` streams live Opus frames using
  `micstream_build_realtime_message()`: stock `RealTimeAudioData`
  (`stream_id=1`, `first_frame_index`, `ts_ms`, 60-B packet, `frame_sizes=[320]`)
  in 1 s bounded jobs; `{0,0}` or disconnect stops.
- `blestatus` reports `rx_frags/rx_cmds/rx_errors/mode/tx_index/tx_frags/pages/rt_frames/last_ack/last_rid/time_ms`.
- Host `bleak` final test (`build/custom-fw/ble-proto-bleak-test-final-2026-12-18.log`):
  - MTU 247; 2-fragment `SetDeviceName(300 B)` command reassembled
  - stored page: 6 envelope fragments, raw_len=1164, ingest=2, session=1,
    run=1, seq=1, index=1, 18 chunks (start + 16 audio + stop), 16 valid 60-B
    CELT `b8` packets, `num_frames=1`
  - live: 13+ `RealTimeAudioData` frames, stream_id=1, first_frame_index 0..12,
    ~20 ms ts spacing, opus_len=60, toc=b8, frame_sizes=[320]
  - after stop: 0 messages; shell `rx_frags=8 rx_cmds=7 rx_errors=0 mode=0
    pages=1 rt_frames=18`; `FINAL_RC=0`
- Reboot persistence verified: reconnect after `kernel reboot cold` still passes
  batch/live envelope test.

Evidence:
`docs/evidence/device-ble-gatt-nrf5340-2026-12-18.md`,
`docs/evidence/device-ble-proto-audio-2026-12-18.md`.

## 5. Host tools and verification logs

Local helper/test scripts (under gitignored `build/custom-fw/` unless noted):

- `upload_app.py` — loader recovery app uploader (NLIP/SMP serial framing,
  image 0 → app slot; chunk 48 B; `--reset` sends OS reset).
- `upload_wlan_patch.py` — uploads 87,522 B vendor nrf70 system patch via shell
  `wlanpatch`, verifies CRC/header.
- `ble-proto-bleak-test.py` — local `.venv` `bleak` + generated protobuf
  bindings test of envelope, batch `StorageBufferMsg`, live `RealTimeAudioData`,
  stop and shell counters.
- `udp_echo_test.py` — local UDP echo responder for `wlanudp`.
- Logs:
  - `wifi-sta-udp-final-2026-12-18.log`
  - `wifi-udp-reboot-regression-2026-12-18.log`
  - `ble-proto-bleak-test-2026-12-18.log`
  - `ble-proto-bleak-test-reboot-2026-12-18.log`
  - `ble-proto-bleak-test-final-2026-12-18.log`
  - `update-app-wifi-udp-2026-12-18.log`
  - plus per-subsystem build/update logs in the same directory.
- Tracked helpers: `tools/usb/pendant_shell.py`, `tools/usb/pendant.py`,
  `tools/usb/dump_flash.py`, `tools/usb/ram_exec_proof.py`,
  `tools/usb/payload/`, `tools/audio/decode.py`, `tools/swd/`.
- Host `.venv`: `bleak`, `google.protobuf`, `pyserial`; `build/re-venv`:
  Unicorn/Capstone/pyelftools/z3 for offline emulators.

## 6. Evidence map

Full index with per-doc descriptions: `docs/evidence/README.md`.

| Evidence document | Covers |
|---|---|
| `device-baseline-2026-12-17.md` | stock read-only baseline (fw 1.1.5) |
| `device-register-snapshot-2026-12-18.md` | SPU/register snapshot |
| `device-owned-2026-12-18.md` | loader replacement + own app boot |
| `device-recovery-state-2026-12-18.md` | hardware recovery state |
| `device-recovery-trigger-2026-12-18.md` | `recovery` → CDC loader → app update |
| `device-net-core-owned-2026-12-18.md` | own net-core image + IPC/PCD |
| `device-local-audio-2026-12-18.md` | PDM capture |
| `device-audio-opus-2026-12-18.md` | Opus CELT encode + libopus decode |
| `device-audio-segment-store-2026-12-18.md` | OPNDOP1 durable storage/reboot |
| `device-audio-hpke-encryption-2026-12-18.md` | HPKE sealing/host open |
| `device-audio-stream-protobuf-2026-12-18.md` | USB `RealTimeAudioData` |
| `device-audio-flashpage-sync-2026-12-18.md` | USB `StorageBufferMsg`/`FlashPage` |
| `device-wifi-nrf7002-probe-2026-12-18.md` | nRF7002 bus/RPU register validation |
| `device-wifi-nrf7002-scan-2026-12-18.md` | scan-only driver + RPU patch scan |
| `device-wifi-nrf7002-sta-2026-12-18.md` | full system/STA + internal patch partition |
| `device-wifi-sta-udp-2026-12-18.md` | WPA2/DHCP/UDP echo + final reboot tests |
| `device-ble-gatt-nrf5340-2026-12-18.md` | net HCI controller + GATT service |
| `device-ble-proto-audio-2026-12-18.md` | stock BLE envelope + audio batch/live |
| `adversarial-idle-frame-verify-2026-12-18/` | independent exploit verification |

## 7. Dead ends / negative findings retained

Documented in `GOAL.md` and linked docs so they are not re-tested:

- Swap-resume CVEs absent (stock has no swap code); direct serial parser/CBOR
  memory corruption; `OVERWRITE_ONLY_FAST` copy math/bounds; dependency-TLV gap
  (DoS only); NSIB redirect not compiled; serial-tail overflow (no area align).
- Net-core B0N static/dynamic audit: COPY safe for writes/PC; SRAM OOB read
  info leak; latent PCD memcpy unreachable in stock; NULL-deref DoS.
- Non-MCUboot routes (UICR/NVMC/SRAM retention/DMA/Wi-Fi/errata/vendor older
  app) ruled out; public CVE/commit/advisory web sweeps found nothing usable.
- Loader auth-logic audit: no signature/keyhash/TLV bypass across 46 variants;
  missing sig/hash fail closed; FIH/profile off not a software bypass.
- App privileged/update-path audit: no hidden unlock; mcumgr staging path still
  blocked by loader ECDSA and post-lock net start; loader SPU-blocked.
- NAND/FTL metadata chain: strongest effect NAND-only erase/DoS; no loader or
  PC control.
- Web research: no new loader-unlock, own-signed-app, APPROTECT or SPU bypass
  for Limitless 1.1.5; no leaked keys/factory firmware.

## 8. Constraints and safety held

- No SWD probe, flashing adapter, glitcher, or PCB/voltage modifications.
- All RE, builds, emulators, fuzzers and tooling ran locally on the owner's
  laptop; no cloud/remote agents for this project.
- Serial access serialized through `PendantShell` lock; only main session touched
  hardware; subagents never touched hardware.
- Destructive operations required explicit owner approval; backups/read-only
  checks first.
- Vendor binaries/dumps not published; `refs/`, `dumps/`, `build/` gitignored.
- New subagents constrained to `opencode-go/deepseek-v4.1-flash`.

## 9. Subagent and session closeout

- All research subagent sessions spawned for the project are finished/idle;
  their findings were reviewed on the main session and integrated into `docs/`,
  `GOAL.md`, and `docs/evidence/`. No subagent is actively running or holding the
  device.
- No active hardware operation remains: final app cold-reboot regression passed;
  BLE is disconnected/idle advertising, Wi-Fi STA is idle, no audio stream or
  flash write is active. Safe to unplug USB (device continues idle on battery;
  no software System-OFF command is currently implemented).

## 10. Optional hardening / future work (not required for win state 3)

- Wi-Fi credential persistence (store in protected settings; currently
  `wlansta` must be run after each boot).
- BLE SMP bonding/encryption (current GATT transport is open; stock app required
  bonding, ours does not yet).
- Recipient-key enrollment UX and mapping HPKE `kind=2` containers to stock
  AES-GCM `EncryptedBytes`.
- Non-destructive semantics for BLE `DeleteFlashPage` (currently records ack
  only; local segment store is not erased; batch re-streams all stored pages).
- Add drivers/tests for unexercised peripherals: bq27427 fuel gauge, lsm6dsm
  IMU, SPI NAND, side button, LEDs; battery/power profiling.
- Build variants: USB HID / BLE HID keyboard, debug/telemetry app, host live UI
  over USB/BLE/Wi-Fi, memory/stack/perf instrumentation. Current app is at
  99.66% flash / 99.55% RAM, so variants should trim/disable subsystems or
  reorganize partitions; loader recovery can restore the known-good app.
