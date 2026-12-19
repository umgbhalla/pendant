# Evidence index

Dated verification records for the owner's Limitless Pendant. Every document
here records a hardware run, an offline/host verification or a captured
read-only baseline. Raw binaries, dumps, keys and build/bench logs remain in
gitignored `dumps/` and `build/` (never publish vendor binaries).

**Current device image (normal product base):** clean `moment` gap-free image
`build/moment-fw/moment.signed.bin` — **511,008 B signed / 510,856 B raw**,
digest `7ea79dd5…c73ad`, USB `2FE3:0113`; own loader unchanged **53,672 B**,
sha256 `fee2b4dc…d010`, recovery USB `2FE3:0110`. Test images used for UX/IMU
experiments (`build/moment-ux-test-fw/`, `build/moment-imu-test-fw/`,
531,259 B signed combined) are separate compile-gated builds; see
[ux-imu-test-firmware-2026-12-19.md](ux-imu-test-firmware-2026-12-19.md).

**Frozen recovery images (reference, restorable through loader):**
- Full app: `build/custom-fw/build/src/zephyr/zephyr.signed.bin` — **824,588 B
  signed / 824,436 B raw**, USB `2FE3:0111`, slot 99.66% flash / 99.55% RAM.
- Power monitor: `build/power-fw/build/src/zephyr/zephyr.signed.bin` —
  **264,943 B signed / 264,792 B raw**, USB `2FE3:0112`, 32.01% flash / 38.57%
  RAM.

Live status/plans: [../GOAL.md](../../GOAL.md); contracts:
[../architecture.md](../architecture.md), [../ux-contract.md](../ux-contract.md),
[../hardware-capabilities.md](../hardware-capabilities.md). Superseded/dated
plans are in [../archive/README.md](../archive/README.md). Earlier/planned work
classified below as host-only or plan is evidence of that scope, not a current
product claim.

## 1. Ownership, loader and recovery

| Record | Status | Scope / result |
|---|---|---|
| [device-baseline-2026-12-17.md](device-baseline-2026-12-17.md) | baseline | stock fw 1.1.5 read-only memory/config/shell baseline |
| [device-register-snapshot-2026-12-18.md](device-register-snapshot-2026-12-18.md) | baseline | VTOR/SPU/EXTDOMAIN/FLASHREGION/RAMREGION snapshot |
| [device-owned-2026-12-18.md](device-owned-2026-12-18.md) | **ACHIEVED** | pre-lock loader rewrite executed; own loader + signed app boot (`2FE3:0111`) |
| [device-recovery-state-2026-12-18.md](device-recovery-state-2026-12-18.md) | note | hardware recovery-state observations |
| [device-recovery-trigger-2026-12-18.md](device-recovery-trigger-2026-12-18.md) | **DONE** | shell `recovery` → GPREGRET → loader CDC `2FE3:0110` → signed app upload/reset |
| [device-net-core-owned-2026-12-18.md](device-net-core-owned-2026-12-18.md) | **DONE** | own B0N-signed net-core app; PCD update + `NET1` heartbeat |

## 2. Audio, capture and sealing

| Record | Status | Scope / result |
|---|---|---|
| [device-local-audio-2026-12-18.md](device-local-audio-2026-12-18.md) | **DONE** | local PDM capture (pins/clock/rail safe sequence); nonzero samples/RMS |
| [device-audio-opus-2026-12-18.md](device-audio-opus-2026-12-18.md) | **DONE** | Opus 1.6.1 fixed-point CELT low-delay encode; host libopus decode/hash |
| [device-audio-segment-store-2026-12-18.md](device-audio-segment-store-2026-12-18.md) | **DONE** | OPNDOP1 framing + durable internal-flash store + CRC/readback + reboot |
| [device-audio-hpke-encryption-2026-12-18.md](device-audio-hpke-encryption-2026-12-18.md) | **DONE** | RFC 9180 P-256/HKDF-SHA256/AES-256-GCM sealing; OPNDES1 kind=2; host open exact payload |
| [device-audio-stream-protobuf-2026-12-18.md](device-audio-stream-protobuf-2026-12-18.md) | **DONE** | USB live `PendantAllMsg.real_time_audio_data`; 50/50 frames for 1000 ms |
| [device-audio-flashpage-sync-2026-12-18.md](device-audio-flashpage-sync-2026-12-18.md) | **DONE** | USB `StorageBufferMsg`/`FlashPage` sync; generated bindings + packet match + libopus decode |
| [firmware-moment-audio-2026-12-18.md](firmware-moment-audio-2026-12-18.md) | **DONE** | native PDM→Opus CELT→HPKE seal-before-commit in clean moment profile; 3 sealed 2 s segments; host Open/OPNDOP1/WAV/Ogg/local transcript OK; snapshot footprint 500,268 B raw / 317,860 B RAM (historical build) |
| [star-markers-and-bench-2026-12-18.md](star-markers-and-bench-2026-12-18.md) | **DONE** | durable CRC/readback star markers in 8 KiB `pendant_marks` partition; 60-min bench: 1463 sealed 2 s segments / 3606.1 s, 0 faults/drops, ~19% inter-segment gap — **superseded by gap-free record below for continuous capture** |
| [gapfree-continuous-capture-2026-12-18.md](gapfree-continuous-capture-2026-12-18.md) | **PASS** | continuous PDM/Opus + async double-buffer HPKE seal/commit; 7 slab blocks; **final 60-min: 1,801 sealed segments, 180,090 frames = 3,601.8 s audio / 3,601.913 s window, dropped=0 fault=0 plaintext_committed=0**; final partial seq5038 host-opened/decoded; forced marks-wrap stress PASS |
| [button-physical-test-2026-12-19.md](button-physical-test-2026-12-19.md) | **PASS** | physical tap start → tap stars marker_seq321/322 (`STAR_FLASH`→green, uninterrupted) → hold 1602 ms saves/stops IDLE, LED off, partial seq5067 sealed; idle hold ignored; state IDLE stars193 committed1865 |

## 3. NAND and durable storage

| Record | Status | Scope / result |
|---|---|---|
| [nand-readonly-probe-2026-12-18.md](nand-readonly-probe-2026-12-18.md) | **DONE read-only** | CS1 P1.15 + CS3 P1.12 both Micron `2C35`; CS0/CS2 zeros; distinct unique-ID OTPs; feature B0 restored; no erase/program |
| [nand-readonly-backup-2026-12-18.md](nand-readonly-backup-2026-12-18.md) | **DONE read-only** | repeatable `nandread` + `nand_read_backup.py`; selected rows 0/63/64/65536/131071 on CS1/CS3 double-read/CRC+sha verified in private `dumps/nand-readonly/`; CS1 non-blank, CS3 sampled rows blank; full-die bulk design |
| [nand-ring-sim-2026-12-18.md](nand-ring-sim-2026-12-18.md) | **DONE host** | pure-C log-structured NAND ring/FTL; simulated power-cut fault injection across erase/page/header/commit, torn commit, corruption, bad blocks, wrap eviction; no NAND hardware writes |
| [nand-bounded-driver-sim-2026-12-18.md](nand-bounded-driver-sim-2026-12-18.md) | **DONE host** | bounded single-block raw driver; exact CS1/CS3 + block guard; mock erase→all-FF→program→readback→erase, error paths; no forbidden opcodes; single-block device test plan documented — **not flashed/executed** |

## 4. Power, battery and clean profiles

| Record | Status | Scope / result |
|---|---|---|
| [device-power-telemetry-2026-12-18.md](device-power-telemetry-2026-12-18.md) | **DONE diagnostic** | clean BLE-only power-monitor firmware: BQ27427 read-only gauge + CPU load + net heartbeat telemetry; RGB LED + BLE control; USB charging vs battery heat/current; LED A/B |
| [firmware-foundation-2026-12-18.md](firmware-foundation-2026-12-18.md) | **DONE build** | tracked `firmware/power-monitor/` rebuild bit-identical raw image (sha256 `64920f1a…b7c6`), `imgtool verify` OK, signed 264,943 B |
| [firmware-state-machines-2026-12-18.md](firmware-state-machines-2026-12-18.md) | **DONE host** | shared pure-C capture/storage/power/UX FSMs + feature flags; host check passes; read-only review fixes |
| [firmware-moment-profile-2026-12-18.md](firmware-moment-profile-2026-12-18.md) | **DONE hardware** | clean moment profile wiring FSMs + button/RGB `hwprobe`; initial 257,536 B raw / 257,687 B signed build (historical) flashed via unchanged loader USB `2FE3:0113`; shell state/FSM/LED paths verified |
| [pendant-simulator-2026-12-18.md](pendant-simulator-2026-12-18.md) | **DONE host** | behavioral digital-twin simulator: real FSMs + NAND ring; moment/power/fault/wrap/power-cut/ambient/60-min scenarios pass (virtual 60 min = 1,800 segments/59 stars) |

## 5. BLE, Wi-Fi and USB transports

| Record | Status | Scope / result |
|---|---|---|
| [device-ble-gatt-nrf5340-2026-12-18.md](device-ble-gatt-nrf5340-2026-12-18.md) | **DONE** | our net-core HCI controller embedded; stock GATT UUIDs/name/address/MTU 247; bleak write/notify/reconnect/reboot (superseded for protocol by record below) |
| [device-ble-proto-audio-2026-12-18.md](device-ble-proto-audio-2026-12-18.md) | **DONE** | stock `BLEMessageFromNative/PendantToNative` envelope; batch `StorageBufferMsg` + live `RealTimeAudioData`; 2-fragment command reassembly; stop + reboot verified |
| [device-wifi-nrf7002-probe-2026-12-18.md](device-wifi-nrf7002-probe-2026-12-18.md) | **DONE** | nRF7002 power/QSPI/RPU wake + register probe matching defaults; clean power-off |
| [device-wifi-nrf7002-scan-2026-12-18.md](device-wifi-nrf7002-scan-2026-12-18.md) | **DONE** | scan-only `nrf_wifi` + `scan_only/nrf70.bin` patch; real 2.4/5 GHz BSSes |
| [device-wifi-nrf7002-sta-2026-12-18.md](device-wifi-nrf7002-sta-2026-12-18.md) | **DONE** | full system/STA + WPA2 supplicant + internal 96 KiB RPU patch; system-mode scan/patch persistence (superseded for final transport by record below) |
| [device-wifi-sta-udp-2026-12-18.md](device-wifi-sta-udp-2026-12-18.md) | **DONE** | WPA2 STA association + DHCPv4 `192.168.1.36` + bidirectional IPv4/UDP echo + cold-reboot & BLE regression |

## 6. UX, button, IMU and gradient

| Record | Status | Scope / result |
|---|---|---|
| [button-physical-test-2026-12-19.md](button-physical-test-2026-12-19.md) | **PASS** | normal-image physical button test (also listed under audio/capture above) |
| [ux-imu-test-firmware-2026-12-19.md](ux-imu-test-firmware-2026-12-19.md) | **PASS (test images)** | UX-test gestures/LED patterns/ambient/fault recovery; IMU bring-up (0x6A), FIFO 104 Hz, 30 s recordings, orientation→LED gradient, button-triggered 120 s gradient mode; test-only/compile-gated; logs/paths |

## 7. Host tools, research and offline verification

| Record | Status | Scope / result |
|---|---|---|
| [host-quickwins-2026-12-18.md](host-quickwins-2026-12-18.md) | **DONE host tools** | `pendantctl` USB JSON/TUI/RPC; USB mic bridge (WAV/UDP/CoreAudio); memo export + local transcript; MQTT/HA BLE telemetry bridge; low-power baseline gate; `vendor/limitful` fork submodule |
| [hardware-research-2026-12-18.md](../archive/history/hardware-research-2026-12-18.md) | **research archive** | initial hardware/tooling research; superseded for current truth by [../hardware-capabilities.md](../hardware-capabilities.md) |
| [adversarial-idle-frame-verify-2026-12-18/](adversarial-idle-frame-verify-2026-12-18/) | offline proof | independent zcbor idle-frame exploit verification artifacts (see [../archive/exploit/adversarial-verify-idle-frame-exploit-2026-12-18.md](../archive/exploit/adversarial-verify-idle-frame-exploit-2026-12-18.md)) |

## Status summary

- **Current normal product base:** clean gap-free `moment` image (511,008 B
  signed) with own loader; physical button verified; UX/IMU features live only
  in separate gated test images.
- **Next gated storage step:** private target-block NAND backup, then explicit
  owner approval for the single-block scratch test + ring integration. No NAND
  erase/program has been performed on the device.
- **Frozen references:** full app and power-monitor signed images remain
  restorable through loader recovery; old full-app/diagnostic evidence stays
  above for provenance, not as the current shell.
