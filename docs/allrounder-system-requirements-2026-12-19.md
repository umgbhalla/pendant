# Pendant All-Rounder System — Firmware, Protocols, iOS/macOS & KB Requirements

Status: **planning only (2026-12-19)**. No app or product firmware is built from this document yet.
Purpose: freeze the detailed system requirements before building the pendant product firmware, the iOS and macOS apps, the sharing/sync protocol and the KB feed.

Related trackers/docs:
- `GOAL.md` — product plan P0–P3, current verified hardware state, constraints.
- `CLAUDE.md` — current device state and operating rules.
- `docs/reference/ble-protocol.md`, `docs/reference/config-fields.md`, `docs/firmware-re*.md` — stock (original) feature reconstruction.
- `docs/evidence/gapfree-continuous-capture-2026-12-18.md`, `docs/evidence/button-physical-test-2026-12-19.md`, `docs/evidence/nand-readonly-backup-2026-12-18.md`, `docs/evidence/star-markers-and-bench-2026-12-18.md` — verified device behavior.
- `docs/archive/history/swarm-synthesis-2026-12-18.md` — product/UX synthesis.
- Beam KB on `ssh beam`: `/Users/beam/hub/kb` (private KB) and `/Users/beam/hub/kb-mcp` (KB MCP service, launchd, Cloudflare tunnel).

Status labels used below: `[STOCK]` reconstructed original behavior, `[VERIFIED]` proven on our unit, `[PROTO]` prototype/test-only code exists, `[PLAN]` requirement to build.

---

## 1. System overview, roles and non-goals

### 1.1 Roles

| Role | Runs on | Responsibility |
|---|---|---|
| **Pendant** | nRF5340 app + net core, nRF7002 Wi-Fi, SPI NAND, PDM mic, button, RGB LED, IMU, fuel gauge | Capture (audio + optional raw IMU/context), seal, store durably, show truthful visible state, pair with owner hosts, serve manifests and sealed records on demand. Never needs to decrypt its own recordings. |
| **iOS app** | iPhone/iPad | Onboarding, pairing, multi-device management, status/control, on-demand sync over Wi-Fi or BLE fallback, calibration workflows, diagnostics, firmware update trigger. |
| **macOS app** | MacBook/desktop | Menu bar + setup, primary vault/key custody, USB/BLE/Wi-Fi sync, local decrypt/decode, local transcription, calibration, KB bridge, diagnostics. |
| **Local vault / ingest** | macOS host (under/with macOS app) | Stores owner key, raw sealed records and decoded audio, transcripts, manifests, sync cursors; produces KB feed packets. Raw audio stays outside Git/KB. |
| **Beam KB + KB-MCP** | Beam machine (`ssh beam`) | Personal KB `~/hub/kb`; MCP server `~/hub/kb-mcp` at `https://kb.umgbhalla.xyz/mcp` with `KB_ENABLE_WRITES=1`; source pages under `sources/pendant/`; inbox/KB synthesis later. |

### 1.2 Product promise / invariants

1. **Local-only by default.** No mandatory cloud, account, vendor server or internet upload. Device↔host traffic is local (BLE/Wi-Fi/USB).
2. **Raw capture on device, derived processing on host.** Audio is Opus-encoded and sealed on-device; transcription/beamforming/analysis/summarization live on the host under the owner's policy.
3. **Visible recording truth.** Any microphone capture state must be visible on the RGB LED (recording/ambient/paused/fault). No covert recording state, test hook or background path may hide it.
4. **Never lose committed audio.** Gap-free continuous capture, seal-before-commit, durable ring, visible full/fault states; evict only host-ACKed data.
5. **One owner, explicit trust.** Owner keypair private key stays with the host; pendant stores public key only. Pairing and destructive actions require explicit user authorization; loader recovery (USB `2FE3:0110`) stays inviolable.
6. **Raw-capture and storage budgets.** Device remains a sensor/logger; no on-device STT/LLM or heavy DSP.
7. **Stock compatibility is optional.** We own the product protocol; supporting the old Limitless app is a later adapter, not a requirement for the new system.

### 1.3 Non-goals for this phase

- Not building iOS/macOS apps yet (requirements only).
- Not building KB synthesis automation yet (feed contract/guardrails only).
- No cloud processing, no vendor backend, no account service.
- No claims for unverified hardware: haptic motor absent/unverified; charger IC/VBUS detection unmapped; IMU interrupt GPIO not found; second microphone/I²S path unverified.
- No SWD/flashing hardware, no loader modification, no hardware destructive mods.

### 1.4 App toolchain — resolved: Rune (Anomaly)

Owner's **"build with anomaly rune"** resolves to **Rune** (`github.com/anomalyco/rune`), Anomaly's native GPU-rendered Rust UI framework for macOS, Windows, Linux, iOS, Android and the web. Requirements below target **Rust + Rune**, not a SwiftUI/AppKit baseline:

- Pin a Rune `dev` revision in `Cargo.toml` (the project's no-rewrite dev policy); use `rune-cli` / `rune-kit` / themes and the `examples/hello` pattern; Rune is pre-release.
- Rune runs natively on iOS via its UIKit shell hosting a `CAMetalLayer`-backed `RuneView` (`ios/RuneView` Swift package, `scripts/ios-app`, `scripts/ios-lib`; iOS 15+). Headless runs can render PNGs, dump the element tree and execute scripted input for agent/visual verification (`--snap`, headless runtime/tests).
- **Deadbolt** (`anomalyco/deadbolt`, `crates/app`) is the reference architecture for our apps: a **thin Rune UI client + headless Rust daemon** that owns keys, store and sync; platform capabilities (Keychain/Secure Enclave/Touch ID, Bluetooth, network) live in narrow Rust/UniFFI/Swift bridge helpers rather than UI logic. Deadbolt's Swift helper, FFI crate and `deadbolt-ui` split are the model.
- Follow Rune mobile rules: `Cx::safe_area()`, touch targets ≥44 pt, lifecycle/background pause/resume, no desktop-only APIs on iOS.
- App requirements in §6 and §7 are therefore Rune-based; platform-specific bridges stay isolated behind interfaces.

### 1.5 Owner-world integration context (researched)

- **Local-first Rust/agent-native stack.** This Mac is `nemesis` (M5, 16 GB); `beam` (M2, 8 GB, `ssh beam`) is the KB/KB-MCP anchor; `hyperion` (M4 Max, 64 GB) is another anchor. **Orbit** (`orbitd`, Tailscale, `orbit` repo) is a design-phase machine mesh, not a runtime dependency yet. Keep all processing local; no cloud services.
- **KB is evidence-backed, not a scratchpad.** It is source-first with canonical homes, explicit uncertainty and no invented facts; `sources/` pages are for provenance and `inbox/` catches unclear durable pointers. Standing owner rule (`people/umang/kb-workflow.md`): whenever an assistant commits to the KB, also push to the configured upstream and verify the push; commit only requested/explicit paths and do not sweep unrelated work. Existing Beam automation (`xyz.umgbhalla.kb-comms-*`) refreshes normalized sources without editing canonical knowledge.
- **Deadbolt patterns worth mirroring:** short single-use pairing code + approve from an already-trusted device (BIP-39 five-word code, 5-minute TTL, one failure burns it, join consent recorded); one-time live Send/Receive served by the host daemon with nothing uploaded; explicit device/member records; headless daemon + thin Rune UI; recovery/export ceremony. Borrow the protocol/UX shape, not the password-manager cryptography; our transport stays BLE/Wi-Fi/USB with the smallest viable auth.
- **Evidence and product culture:** claims need measured evidence; test artifacts/logs stay out of Git; private audio/KB data never leaves owner infrastructure; deterministic state machines, explicit protocols and agent-native headless testing are expected.

---

## 2. Original (stock 1.1.5) feature glossary — reconstructed behavior

> This is the "original feature glossary" for firmware reference. It is reconstructed from the stock shell/protobuf RE (`docs/reference/shell-dump-2026-12-17.txt`, `docs/reference/ble-protocol.md`, `docs/reference/config-fields.md`, `docs/firmware-re*.md`). Nothing here is a requirement to clone blindly; `[STOCK]` marks original behavior.

### 2.1 Glossary of terms

| Term | Meaning |
|---|---|
| **Moment** | One explicit capture session started by the user (stock button/StartRecording), ended by user hold/StopRecording. |
| **Star** | User-marked moment/marker written while recording; stock represented as button events/chunks; ours as durable markers linked to nearest segment/frame. |
| **Ambient / VAD** | Optional always-listening capture gated by voice-activity detection/hang-over; stock `vad_threshold_ms` default 5000 ms (min 1000); states NOT_RECORDING / RECORDING / LISTENING. |
| **Segment / page** | Unit of stored audio. Stock: logical ~4 KiB FlashPage ≈1.45 s (ring page IDs monotonic). Ours: nominal 2 s Opus segment in an OPNDOP1/OPNDES1 container. |
| **Sealed record** | Encrypted container committed to storage; plaintext never committed. Stock: P-256 ECDH+HKDF+AES-GCM via server pubkey; ours: HPKE container with owner pubkey. |
| **Owner key** | Host-side keypair; device stores recipient/owner public key and seals to it; host private key decrypts. |
| **Pairing** | Host trust relationship (stock BLE bond + app protocol; ours BLE bond + app-layer pairing record). |
| **Sync cursor / ACK** | Per-host record of which records/segments have been delivered; device may evict only acknowledged unsynced data. |
| **Calibration** | Device/host stored corrections: IMU biases/orientation frame, button/tap timing, battery/charging sanity, mic self-test metrics, time drift, etc. |
| **Gradient mode** | Test/experimental LED visualization driven by normalized 3D gravity vector + gyro/accel motion energy. |

### 2.2 Original stock feature inventory

| Domain | Original stock behavior `[STOCK]` | Reconstruction source/limits |
|---|---|---|
| **Boot/loader/update** | MCUboot single-slot app in internal flash; app slots/secondary in NAND; BLE/USB SMP/mcumgr update path; USB serial recovery; net-core update via special USB image 3 (hash-only validation); `mcuboot request_upgrade / confirm / erase`, `mcuboot_info stored_images_info`; stock firmware 1.1.5. | `firmware-re.md`, `shell-dump`; our loader is our own trust root and must stay unchanged. |
| **Audio capture** | PDM microphone(s) → Opus 16 kHz mono, 20 ms frames, CELT wideband 24 kbit/s normal path; stock beamforming mode (`LIMITLESS_1.4.0`) and debug raw modes: raw omni PCM, raw PDM, uncompressed beamforming, manual beamforming + direction index, store raw mic data. | `ble-protocol.md`, `config-fields.md`, audio evidence. Our verified path is mono PDM, no second mic verified. |
| **Capture control** | Button start/stop; BLE commands 17 `StartRecording` / 18 `StopRecording`; `allow_recording_on_usb` default false; VAD threshold setter rejects <1000 ms and reboots on accepted path; recording source BUTTON/AMBIENT_SOUND; `RecordingStatus{state, source, vad_level}`. | `ble-protocol.md`, `config-fields.md`. |
| **Button events** | Shell `button push [short|long|double-short]`; BLE `ButtonStatus` enum: none, SHORT, LONG, DOUBLE, SHORT_AND_SUPER_LONG; press counters since boot, event monotonic timestamp, short/long durations; button status also recorded inside FlashPage chunks. | `ble-protocol.md`. Our product grammar differs; loader recovery uses button held at reset. |
| **LED / indicators** | RGB LED PWM (R P0.26, G P0.27, B P0.25; 500 µs period); `SetLEDBrightness` 0–100 (default 78) + shell config `led_brightness`; `show_vad_status_led`, `show_debug_led`; charge LED AMBER on USB; pairing mode purple→blue; time-unsynced red blink ×3; recovery/loader red LED path. | `config-fields.md`, `shell-dump`, `ble-protocol.md`; full stock pattern state machine was never fully decoded. |
| **Storage** | SPI NAND, stock FTL/Dhara logical page ring, 2048 blocks×64 pages×4 KiB (512 MiB) exposed; ring oldest/newest/free/total pages; global monotonic page indexes; delete-pages command advances oldest; ClearPendantStorage; storage/session flags in FlashPage chunks; stock runs ~38 h at ~1.45 s/page. Hardware: two 512 MiB dies verified (CS1/P1.15 + CS3/P1.12); stock used chip 02 / P1.15. | `ble-protocol.md`, NAND evidence. |
| **Crypto / identity** | Per-device P-256 identity key and device key in hardware-backed PSA key store (IDs `0x101`..); server/recipient public key stored (`0x102`), derived AES-128-GCM key (`0x103`); P-256 ECDH + HKDF-SHA256 + AES-GCM audio encryption; stock encryption gate RAM-only (re-push server key after boot); factory reset regenerates keys; DeviceInfo exposes `audio_encryption_pub_key`, serial, MACs, factory_reset_id. | `firmware-re-static/deep.md`, `ble-protocol.md`. |
| **BLE** | nRF5340 net-core BLE 5.4 HCI; custom GATT service `632de001` / write `632de002` / notify `632de003`; protobuf command/event schema; pair/bond required on macOS/Linux; commands include GetDeviceInfo, SetCurrentTime, DownloadFlashPages(batch/live), StopDownload, DeleteFlashPage, FactoryReset, UnpairBluetooth, SetDebugFeatures, Start/StopRecording, SetVADThreshold, ClearStorage, SetLEDBrightness, SetDeviceOnShippingMode, SyncFirmwareUpdateState, SetIngestToken, SetServerInfo, ConnectToBackend, etc.; unsolicited status notifications; first connect sends SetCurrentTime; unsynced triggers red blink ×3. | `ble-protocol.md`; some fields only fw 1.1.20 community evidence. |
| **Sync / transfer** | `sync_mode`: 0 OFF, 1 BLE_BATCH, 2 BLE_REALTIME, 3 WIFI (stock WIFI dead stub on 1.1.5; nRF7002 present); BLE batch push stored pages; realtime live stream; page ack/delete; stock cloud upload config (`server_name`, `port_num`, `upload_method`, `upload_period_sec`, `ingest_token`) and `ConnectToBackend`. | `ble-protocol.md`, `config-fields.md`. Our product replaces cloud with local host + KB feed. |
| **Wi-Fi** | nRF7002 companion present and verified in full/power images for STA WPA2 + DHCPv4 + UDP; stock 1.1.5 Wi-Fi sync path dead; no persisted credential/setup UX reconstructed. | Wi-Fi evidence docs. |
| **Power / battery** | BQ27427 fuel gauge @0x55 (voltage/flags/current/SoC/temp); 245 mAh Grepow 373026 cell; USB-C; charging LED amber; `battery info`, `battery force - temp`; BLE BatteryStatus; USB_CONNECTED/DISCONNECTED scheduling; SetDeviceOnShippingMode powers off until USB; no battery-backed RTC (time host/BLE-set + uptime). | `hardware-research`, `config-fields`, `ble-protocol`. |
| **IMU** | LSM6DSM/LSM6DSL-family @I²C 0x6A, WHO_AM_I 0x6A; stock shell `imu enable/disable/read`; BLE event `ImuData` in schema. Exact stock motion/gesture use unverified. | `hardware-research`; our bring-up evidence. |
| **Settings / time / name** | NVS `settings` + `config` fields persisted in settings partition; `dev get_bt_name/set_bt_name`, `dev reset/shipping_mode/unpair/ver`; `date set/get`, `time absolute/uptime/synced/consistency`; factory reset conditions include side-button hold at boot. | `shell-dump`, `config-fields`. |
| **Debug shell** | Stock shell commands: `battery button config crypto date dev device devmem flash ftl imu kernel mcuboot mcuboot_info settings storage time`; raw FTL/flash/devmem access (development/owner control; not safe to expose unauthenticated in product). | `shell-dump`, `firmware-re.md`. |

---

## 3. Current owned firmware / verified baseline (2026-12-19)

Use this as the starting point for requirements; do not regress these.

| Area | Current state |
|---|---|
| **Trust root / recovery** | Own loader (`53,672 B`, sha256 `fee2b4dc…d010`), own signed app images, loader USB recovery `2FE3:0110`; normal clean image `build/moment-fw/moment.signed.bin` (511,008 B signed, digest `7ea79dd5…c73ad`); full app recovery `build/custom-fw/build/src/zephyr/zephyr.signed.bin`; power recovery `build/power-fw/build/src/zephyr/zephyr.signed.bin`. `[VERIFIED]` |
| **Gap-free capture** | Continuous PDM→Opus CELT fixed-point, 16 kHz mono, 24 kbit/s, 20 ms frames, 200 ms DMA blocks, 7 PDM slab blocks, asynchronous double-buffer HPKE seal/commit; OPNDOP1 v1 preserved; 60-min bench: 1,801 sealed segments, 180,090 frames = 3,601.8 s over 3,601.913 s (99.997%), 0 dropped/faults/plaintext commits; star-marker wrap stress PASS. `[VERIFIED]` |
| **Storage** | Two 512 MiB Micron 2C35 NAND dies verified (CS1/P1.15, CS3/P1.12); bounded raw driver + gated single-block scratch command compiled/offline-tested, **not flashed/executed**; star markers in dedicated 8 KiB `pendant_marks` partition `[VERIFIED]`; NAND ring integration `[PLAN]`. |
| **Storage FTL/ring** | Pure-C `nand_ring`/bounded driver + host/sim tests (power-cut, bad blocks, wrap) pass; not integrated into moment firmware. |
| **UX test firmware** | `PENDANT_UX_TEST` image adds timer LED animation engine (official/legacy themes, semantic patterns), gesture recognizer (TAP, DOUBLE_TAP preview, HOLD, TAP_THEN_HOLD dry-run, VERY_LONG test-only), ambient armed/paused states, FAULT short-hold recovery, `uxtest` shell hooks. Physical tap/star/hold, double-tap preview, ambient breathing/pause/resume, tap-then-hold, fault short-hold recover verified. `[VERIFIED]` |
| **IMU test firmware** | `PENDANT_IMU_TEST` + `imu` shell commands: WHO_AM_I `0x6A`, 104 Hz accel/gyro/temp streaming, FIFO 104 sets/s, soft reset, register R/W, tap/wake/d6d/tilt config/monitor, `imu record` FIFO 104 Hz 30 s capture (3,104 samples, 0 overrun), `imu gradient` live orientation→colour mapping, button single-tap enters 120 s gradient mode in test image (synthetic button verified). LSM6DSM features; gyro bias ~-2.4 dps Y; no IMU IRQ GPIO found (only I2C pins toggled in DRDY pulse scan); ±2 g/±250 dps clips during vigorous shaking. `[PROTO]` |
| **Other hardware** | Button P1.05 input (verified physical), RGB PWM P0.26/P0.27/P0.25 verified, PDM P0.04/P0.05 + enable P1.01 verified, BQ27427 read-only battery polling, I²C bus shared gauge@0x55 + IMU@0x6A. |
| **Radio / host stacks** | Clean moment profile has **no BLE/Wi-Fi stack yet** (USB shell only). BLE net-core HCI controller image and nRF7002 STA/WPA2/DHCP/UDP verified separately in full/power images. `[VERIFIED]` components, `[PLAN]` integration. |
| **Host tools** | `tools/audio/sealed_read.py`, `memo_export.py`, `moment_bench.py`; `tools/usb/pendant_shell.py`, `nand_read_backup.py`, `nand_scratch_run.py`; Python host tests pass. No transcription/KB pipeline yet. `[PROTO]` |
| **KB (Beam)** | `/Users/beam/hub/kb` private KB; `/Users/beam/hub/kb-mcp` running via launchd + Cloudflare tunnel `https://kb.umgbhalla.xyz/mcp`, `KB_ENABLE_WRITES=1`, SDK/fs/git/comms; no pendant/audio source convention yet. `[VERIFIED inspection]` |

---

## 4. Firmware requirements (pendant product image)

All new features below are requirements unless marked `[EXISTING]`. Test-only features must be compile-time gated out of the product image.

### 4.1 Boot, trust, recovery and OTA

- **FW-BOOT-01** `[EXISTING]` Loader remains unchanged; app and net-core images are owner-signed; USB serial recovery at `2FE3:0110` must stay reachable (side button held at reset enters loader; `recovery` shell path remains for development).
- **FW-BOOT-02** Product image must fit the existing internal-flash app partition (single app slot; no A/B internal slot yet). Budget headroom: ≥20% flash/RAM target for product features; current test image ~64% flash/88.6% RAM of app region/440 KiB — RAM budget is the binding constraint.
- **FW-BOOT-03** Signed OTA: host stages a signed image via host transfer; pendant writes to NAND staging area, verifies signature/hash before reboot/upgrade, participates in loader verification, and falls back to loader recovery on failure. No dual-slot internal layout without an explicit layout project. Firmware update must not disturb sealed audio/star marks/settings unless a deliberate wipe is confirmed.
- **FW-BOOT-04** Firmware update protocol supports states: idle → preparing/uploading → staged/verified → pending reboot → confirmed; host can query state; interruption/power loss must leave a bootable image.
- **FW-BOOT-05** Boot self-test MUST run and record results: NAND die IDs/health, battery gauge response, IMU presence, mic/PDM path self-check, LED channel check (optional via visible test), and persisted crash/reset history.
- **FW-BOOT-06** Reset cause MUST be latched/read (nRF `RESETREAS`) and persisted with a bounded crash journal (ring buffer in persistent storage: reset reason, fault code, uptime, firmware version, few counters; no audio/keys). Journal readable via authenticated app/diagnostics.
- **FW-BOOT-07** Recovery paths: shell `recovery`, loader recovery, and safe boot on corrupted settings/ring must remain functional. `RESETPIN`-triggered loader entry must not be used as a product gesture.

### 4.2 Capture, audio and sealing

- **FW-CAP-01** `[EXISTING/VERIFIED]` Continuous gap-free PDM→Opus CELT 16 kHz mono, 20 ms frames, 24 kbit/s fixed-point; 7-slab 200 ms PDM path with staged copy-out; async double-buffer HPKE seal/commit; OPNDOP1 v1 compatibility with host decoder; plaintext never committed; partial segment explicitly sealed at session end.
- **FW-CAP-02** Product capture profile: nominal 2 s sealed segments; session IDs and monotonic per-device segment/sequence numbers; no inter-segment capture gap; segment store metadata includes session, seq, monotonic capture time, wall-clock anchor (when synced), frame/sample/packet counts, duration, CRC/header integrity, firmware version, device ID.
- **FW-CAP-03** `[EXISTING/PARTIAL]` Moment capture grammar: one explicit start (tap), tap during recording adds a durable star without interrupting/truncating audio, hold saves/stops; ambient mode opt-in later. `StartRecording`/`StopRecording` host commands may exist for convenience/app control but physical button behavior must remain predictable and documented.
- **FW-CAP-04** VAD/ambient (P2, opt-in only): local voiced-activity gate with configurable threshold (stock semantics: hang-over timeout, default 5000 ms, minimum 1000 ms; no hidden listening). Ambient state always visible on LED (armed breathing/paused). No covert/always-on mode.
- **FW-CAP-05** Raw-capture policy: default product stream is Opus (sealed); raw PDM/PCM/beamforming modes, if retained, are owner-only/test-gated, visibly indicated and never enabled by default. Heavy DSP/beamforming/transcription stays on host. Do not assume a second mic; current verified path is mono PDM.
- **FW-CAP-06** `[PLAN for embedding]` Star markers: durable, CRC-protected, reboot/wrap safe; linked to session/nearest segment/frame; product requirement: star metadata embedded in the sealed records (or replicated in sealed container header/index) so host/KB can associate stars without a separate plaintext database; marker writes must never stall PDM capture (current stress PASS).
- **FW-CAP-07** Audio path self-test/health: PDM rail enable/disable sequence, DC offset/RMS/clipping check, mic error reporting as visible FAULT; fault recovery preserves existing sealed records; no optimistic “recording” state if mic path is dead.
- **FW-CAP-08** Audio fault policy: PDM/Opus/seal/commit fault latches FAULT state with red blink pattern; recovery via short hold; host diagnostics receive fault code; no silent loss. Real-time audio quality target: no sample drop (gap-free 99.99%+), clip warning if ADC saturates.

### 4.3 Storage / NAND ring

- **FW-NAND-01** Integrate a power-cut-safe log-structured ring/FTL on the two verified 512 MiB NAND dies (currently pure-C/sim only). Requirements: bad-block handling, ECC, wear awareness, monotonic logical page/segment sequence, atomic commit markers, CRC/integrity, torn-write recovery, boot-time replay, bounded RAM footprint.
- **FW-NAND-02** Capacity target: **≥24 h of continuous sealed audio** before wrap (nominal 24 kbit/s + container overhead ≈12.9 MB/h → ~310 MB/24 h; two 512 MiB dies make this comfortable after reserves). Ring eviction only after host ACK per policy; when full with unACKed data, visibly stop/fault and never overwrite silently.
- **FW-NAND-03** Define die roles explicitly: recommended CS1 = capture ring (hot path, atomic ring journal), CS3 = OTA staging + snapshots/spare/wear rotation (or use combined ring only after verified FTL). Document reserved regions; preserve `pendant_marks` behavior until replaced by integrated marker store.
- **FW-NAND-04** `[EXISTING GATED]` Single-block erase/program scratch diagnostic stays compile-gated (`PENDANT_NAND_SCRATCH_BLOCK/CS`) and requires host private full-block backup + exact confirmation token; it must not be reachable in production image and must not be flashed/run until owner approves. Ring integration must not use unvalidated raw writes outside the guarded driver.
- **FW-NAND-05** Destructive operations (clear storage, factory wipe, bad-block erase) are authenticated/explicit-ceremony operations; report page/segment counts and free space accurately. Storage status must expose: used/free bytes, oldest/newest segment seq, total sealed segments, unsynced count, fault/bad-block counters.
- **FW-NAND-06** Persist star marks, settings, keys, pairing records, calibration and time anchor in power-loss-safe storage; define partition map/sizes, schema versioning, migration and factory-reset semantics; never store plaintext audio in any persistent area.

### 4.4 Crypto, keys, identity and time

- **FW-CRYPTO-01** Fixed single-scheme sealing (no user-selectable crypto knobs or excess encryption controls); device stores owner public key + device identity key in PSA/hardware-backed storage where available; host private key never leaves host secure storage (Keychain/Secure Enclave recommended).
- **FW-CRYPTO-02** Owner-key enrollment: device starts with no owner key (or factory test key disabled) and must be provisioned over an authenticated pairing session; device persists public key; host can verify device identity key fingerprint; no plaintext/weak fallback; factory reset wipes owner key and makes old unsynced recordings unrecoverable (explicit user warning).
- **FW-CRYPTO-03** Device seals only; it cannot decrypt stored recordings. Host decrypt requires owner private key. If recording encryption is not yet configured, capture must refuse or visibly mark unsealed/test state — never silently commit plaintext in product.
- **FW-CRYPTO-04** Persistent monotonic clock anchor/time: no battery-backed RTC; device MUST persist last-known wall clock + boot/uptime counters and sync from host on every authorized connection (BLE/Wi-Fi/USB); record both wall-clock estimate and monotonic capture time; unsynced state visible (e.g., LED/time-unsynced flag in status; stock red×3 was a hint). Time sync updates must not corrupt ordering.
- **FW-CRYPTO-05** Pairing/app-layer auth requirements (detailed §5): per-host pairing keys, session keys, nonces/replay protection, secure BLE bonding, permission scopes, revocation; no unauthenticated remote control/erase/OTA/log access.

### 4.5 User interface — button, gestures, LED, ambient states

- **FW-UI-01** Visible capture truth: LED must be on/visibly animating whenever mic capture is active (recording solid white in official theme; ambient armed blue breathing; paused amber; fault red pattern; test/preview colors only in test image); LED off only when mic is not capturing. Brightness configurable (0–100) but recording state cannot be made indistinguishable from off except explicit user brightness=0? **Product rule:** recording/ambient state must remain visibly indicated even at lowest brightness (set a nonzero floor for capture states).
- **FW-UI-02** Final product gesture grammar (to freeze): IDLE quick tap → start Moment; RECORDING quick tap → star; RECORDING hold ≥1500 ms → save/stop; FAULT hold ~2 s → recover to IDLE; ambient opt-in states → hold pause/resume, etc. Test-only gestures (double-tap preview, tap-then-hold dry-run, very-long fault recovery) must not silently trigger destructive actions; very long holds must not be required because long physical hold can trigger reset-pin/loader entry.
- **FW-UI-03** Test-only gradient mode (single tap enters 120 s gradient in current test image) is not the product IDLE-tap behavior. Decide whether gradient/orientation visualizer remains as an opt-in demo/ambient feature or moves to a separate mode/gesture; it must never replace capture semantics in the product image.
- **FW-UI-04** LED pattern service: timer-driven animation (50 ms class tick) with centralized single-writer policy; semantic patterns and priority order; guarantee no two services fight over LED; all patterns documented in a truth table shared with apps; restoration to base state on override end; low-battery/charging/fault/sync priorities; official vs legacy theme not needed in product unless user-selectable.
- **FW-UI-05** Patterns required (product semantics): OFF, RECORDING (official color), STAR flash (short confirm), AMBIENT armed breathing, PAUSED amber (or defined), FAULT red pattern, CHARGING/charge complete, LOW BATTERY warning, SYNCING progress/activity, STORAGE FULL, PAIRING/SETUP confirm, FACTORY RESET ceremony, FIRMWARE UPDATE. Exact color/timing table must be finalized and externally visible in docs.
- **FW-UI-06** Button handling: debounce (~20–50 ms), deterministic gesture classifier from UX FSM; button input is read-only on P1.05 active-low (never drive guessed pins); physical long hold at boot enters loader recovery — product docs/app must explain this; recovery gesture works without loader dependency.
- **FW-UI-07** No haptic motor requirement; P0.25 is blue LED; do not drive guessed haptic pins. No speaker.
- **FW-UI-08** Gradient/orientation-playback requirements (experimental): use normalized 3D gravity vector (accelerometer) for azimuth→hue, tilt magnitude→saturation/value, face-up/down→brightness/palette, motion energy (accel deviation + gyro magnitude)→brightness boost; 25 Hz update with low-pass filter; restore LED after; refuse while audio capture active. If adopted in product, bind to an explicit user-visible mode with timeout and no effect on capture state.

### 4.6 Power, battery, charging, sleep

- **FW-PWR-01** BQ27427 read-only gauge polling: voltage, flags validity, current, SoC, temperature; expose battery status + battery-led behavior; design low/critical thresholds and auto-save behavior (power FSM exists: BATTERY_OK/CHARGING/LOW_BATTERY/CRITICAL_BATTERY/THERMAL_FAULT/STANDBY). No unsafe gauge writes without test plan; VBUS/charger GPIO mapping is unverified — resolve before claiming charge-state UX.
- **FW-PWR-02** USB policy: VBUS-aware radio/USB behavior; `usb_enable()` must not be unconditional on battery unless verified; USB connected = charging + optional shell/docs; recording-on-USB behavior explicit and visible (stock default off).
- **FW-PWR-03** Low-battery policy: warn at 20/10/5% (LED/app), auto-save active session cleanly at critical threshold, preserve ring/seals, refuse new capture with visible fault/status; no data loss.
- **FW-PWR-04** Power truth targets (to measure, not assume): continuous recording ≥8 h target (stretch 24 h with VAD/ambient depending cell 245 mAh — real measurements required), standby/sleep days; thermal guardrails; Wi-Fi off by default and only on during user-requested sync/OTA; BLE slow advertising/connection params in idle.
- **FW-PWR-05** Sleep/standby/System-OFF: implement low-power standby after measurement; true System-OFF/wake blocked by loader `BOOT_SERIAL_ENTRANCE_GPIO` when button held at boot — do not depend on button wake from System-OFF; shipping mode requires verified VBUS wake. All sleep transitions preserve state, time anchor, ring integrity.
- **FW-PWR-06** Fuel-gauge/charging calibration/sanity is read-only unless a verified need and test plan exists; report gauge errors/validity and battery temperature; never claim accurate runtime before measurement.

### 4.7 IMU and sensors

- **FW-IMU-01** `[VERIFIED]` LSM6DSM-family at I²C1 0x6A, WHO_AM_I `0x6A`; shared I²C1 with BQ27427 (SDA P1.06/SCL P1.14, currently 100 kHz standard — Fast Mode 400 kHz is supported by sensor and can be tested later). Raw accelerometer/gyro/temperature @104 Hz; FIFO batching works (4096-word capacity; 104 sets/s observed).
- **FW-IMU-02** Product IMU role: optional motion/orientation/activity context attached to moments (e.g., pickup/tilt/shake, orientation at star/moment); optional low-power motion wake later; optional orientation LED demo as above. Do not require IMU for core capture; if IMU faults, audio capture still works.
- **FW-IMU-03** Calibration support: gyro zero-rate bias capture (still calibration; store offsets), accelerometer offset/scale/orientation-frame calibration (face/axis mapping configurable), temperature reporting; calibration persisted in settings and reported in diagnostics. Current static bias ~-2.4 dps on Y proves calibration is required before using gyro for orientation/gesture math; accelerometer gravity vector is already good (~±1 mg noise).
- **FW-IMU-04** Interrupt/power: IMU INT1/INT2 GPIO not found in readable-pin scan (only I²C pins toggled); product low-power wake must either verify IRQ wiring with a safe probe or use bounded polling/FIFO wake schedules. Sensor configured to power-down when unused; gyro off for pure motion-detect to save power; full-scale range configurable (current ±2 g/±250 dps clips during vigorous shake; choose wider range for motion-heavy captures or saturate flag).
- **FW-IMU-05** Embedded functions (tap/wake/6D/tilt) are prototype/test commands; if adopted in product they need calibration/threshold tests, false-positive evaluation, visible feedback and power budget. No on-device ML/gesture-heavy transforms; raw/derived raw observables can be sealed as context for host processing.

### 4.8 Device connectivity stack (firmware side)

- **FW-CONN-01** Re-integrate BLE controller (net-core HCI image) and host-side BLE stack into the clean product firmware; advertise with privacy-aware address policy; GATT service with protocol version, device info, authenticated control/status/notify channels, pairing flow. Keep USB-CDC shell only for development/recovery image or protected diagnostics in product.
- **FW-CONN-02** Re-integrate nRF7002 Wi-Fi (verified in full/power images): station mode WPA2 (WPA3 if verified), DHCP/IPv4, local discovery; persistence of Wi-Fi credentials encrypted; radio off unless needed; ephemeral on-demand sharing session; soft-AP/P2P mode is **unverified hardware gate** (test before promising Wi-Fi Direct/device hotspot).
- **FW-CONN-03** Transports: USB-C (power + CDC shell + optional bulk data/recovery), BLE (control/status/small sync/pairing), Wi-Fi (bulk sync/OTA when enabled). All local; no cloud endpoints; no default egress.
- **FW-CONN-04** Coexistence: BLE control/status must remain usable while Wi-Fi bulk sync runs (or cleanly hand over); memory/flash budget for combined BLE+Wi-Fi+audio+crypto must be measured; no radio activity that breaks capture scheduling (gap-free capture priority).
- **FW-CONN-05** Protocol stack versioning/capabilities bitmask exchanged on connect; backward compatibility policy for apps and host; app/firmware compatibility gating for destructive/update/calibration commands.

### 4.9 Persistent settings, diagnostics, identity

- **FW-PERSist-01** Persistent data schema: device identity (serial, model, hw rev, firmware versions, device ID, factory reset ID), owner public key, pairing records (host ID/label/key/permissions/created/last seen), calibration records, settings (LED brightness, capture/VAD/sync/wifi/language/etc.), time anchor, sync cursors/ACK state, diagnostics/crash journal, storage bad-block/ring metadata. Versioned, CRC-protected, power-loss-safe; document ownership/backup/reset semantics.
- **FW-PERSIST-02** Factory reset / wipe: explicit user confirmation on device (button/LED) or authorized host; clears owner key, pairings, settings, calibration, ring/storage per policy; must preserve loader/root recovery; report result; no accidental trigger from long hold at boot (loader recovery separate).
- **FW-PERSIST-03** Unpair host / revoke pairing: removes pairing slot and session keys; data remains per user choice; stock-like semantics; app shows effect. Shipping mode only when verified VBUS wake; no bricking.
- **FW-PERSIST-04** Config surface minimal and fixed: app-facing settings via authenticated protocol; no excess encryption controls; no cloud/server upload fields required in product (legacy stock fields only in compatibility adapter if ever needed).
- **FW-PERSIST-05** Diagnostics export: authenticated host can fetch device info, reset/fault journal, battery/storage/IMU/audio health, sync counters, calibration state; logs avoid secrets/audio. Host UI presents plain-language causes + next action.

### 4.10 Security, auth, permissions, privacy

- **FW-SEC-01** All state-changing remote commands require authenticated, authorized sessions: capture control, delete/evict, clear storage, calibration write, settings write, Wi-Fi credentials, OTA, factory reset, unpair. Unauthenticated connections only see discovery/limited DeviceInfo and can request pairing.
- **FW-SEC-02** Pairing handshake per §5; owner enrollment; per-host permissions; anti-replay/session freshness; timeout/rate limiting/lockout for pairing attempts; no default PINs/backdoors/test debug service in product.
- **FW-SEC-03** BLE pairing uses LE Secure Connections bonding; app-layer pairing keys stored in PSA; verify/handle bond loss/re-pair; multiple host bonds bounded; unpair clears.
- **FW-SEC-04** Privacy: microphone active only with visible LED; no silent background recording; no telemetry/egress; raw audio never sent to cloud by firmware; host decides local processing; KB writes only what host explicitly feeds.
- **FW-SEC-05** Update/authorization: signature verification at boot/upload; only owner-authorized hosts can push firmware; staged image in NAND; no unauthenticated Wi-Fi/OTA control; loader code untouched; recovery remains.

### 4.11 Build, profiles, tests and evidence

- **FW-TEST-01** Product image must exclude test hooks by default: `PENDANT_UX_TEST`, `PENDANT_IMU_TEST`, `PENDANT_NAND_SCRATCH_BLOCK/CS`, synthetic button injection, raw shell commands, arbitrary `devmem`, unguarded flash/FTL commands. Test builds remain separate artifacts with preserved recovery images.
- **FW-TEST-02** Retain automated host/sim tests (`run_host_tests.sh`, `run_sim_tests.sh`, NAND tests) and hardware evidence logs; add device-side unit/integration tests for new ring/settings/protocol modules. Build must verify signed image with `imgtool verify` and record digest/size/RAM.
- **FW-TEST-03** Hardware verification gates before claiming a feature: NAND scratch/ring power-cut safety + private block backup; BLE/Wi-Fi coexistence/current; VBUS/charger pins; IMU IRQ/calibration; audio quality; real battery/thermal runtime; recovery after interrupted OTA; touch/motion false positives. Record measured numbers, not expectations.

---

## 5. System protocols & cross-tier behavior requirements

### 5.1 Device state model (shared by firmware + apps)

Canonical states (names can be finalized; mapping to LED required):

| State | Meaning | Visible feedback |
|---|---|---|
| `UNPROVISIONED / SETUP` | No owner key; discoverable for onboarding | Setup/pairing LED pattern |
| `IDLE / READY` | Mic off; storage okay; paired | LED off (or minimal status) |
| `PAIRING` | Pairing confirmation window | Distinct pairing pattern / button confirm |
| `MOMENT_REC` | Explicit capture active | Recording LED solid (visible) |
| `AMBIENT_ARMED` | Opt-in ambient listening armed | Blue breathing |
| `PAUSED` | Ambient/Moment paused by user/policy | Amber (or defined) |
| `SYNCING` | BLE/Wi-Fi/USB transfer active | Sync indicator pattern; capture may continue |
| `FIRMWARE_UPDATE` | Staging/reboot/verify | Update pattern/progress |
| `LOW_BATTERY / CRITICAL / CHARGING` | Power states overlay; may stop capture | Defined LED/app warning |
| `FAULT` | Mic/storage/crypto/system fault | Red pattern; recovery action |
| `FACTORY_RESET / WIPE` | Explicit ceremony | Distinct confirmation; no silent wipe |
| `SHIPPING / OFF` | Only when verified safe | LED off; VBUS wake if supported |

Priority rules must be documented (e.g., FAULT > RECORDING > SYNC indicator overlay > charging/low battery > idle).

### 5.2 BLE discovery, pairing and onboarding handshake

- **CONN-PAIR-01 Discovery:** Pendant advertises a versioned service in unprovisioned/setup mode and normal mode; advert includes device ID/setup flag/capabilities version (`manufacturer data`). Apps scan via CoreBluetooth (iOS background scanning limited; onboarding foreground). Device name format e.g. `Pendant-XXXX` derived from device ID suffix; renameable in settings.
- **CONN-PAIR-02 Device info read (unauthenticated limited):** model, hardware rev, serial/device ID, firmware versions, protocol version, capabilities bitmask, pairing state, battery summary, factory-reset ID; no audio/keys/paths.
- **CONN-PAIR-03 First-owner enrollment (setup):**
  1. App connects, reads info; shows onboarding (what pendant records, LED legend, privacy/local-only, button control).
  2. User confirms on device (side-button press + LED confirm) or numeric comparison displayed in app; pairing window timeout (e.g., 60 s).
  3. BLE LE Secure Connections bonding + app-layer ECDH/P-256 (or agreed scheme) challenge-response; session keys derived; MITM/replay protection.
  4. App generates/loads owner keypair locally (Keychain/Secure Enclave; optional encrypted export/backup flow) and sends owner **public** key + app pairing record (host ID, label, permissions) to device; device persists; LED confirms success.
  5. If device already has owner key: app cannot silently enroll; needs owner-authorized flow (existing owner app approval/owner key proof + device user presence) to add device/pairing. Multi-host pairing allowed by bounded slots (requirement 8.4).
  6. Unsynced/time state reported; app sends time sync (and persists time anchor) as part of onboarding.
- **CONN-PAIR-04 Subsequent connections:** authenticate via stored pairing key + fresh nonce; negotiate session keys; verify protocol version compatibility; no re-enrollment. Re-pair after bond loss requires user presence on device.
- **CONN-PAIR-05 Multi-device pairing:**
  - App supports 1..N pendants (device registry with serial, name, model, battery, sync state, firmware, calibration).
  - Pendant supports 1..maxN host pairing slots (suggest 4–8; must define); each slot has host ID/label/permissions and its own sync cursor; owner/primary slot distinction;
  - Adding a host requires explicit authorization on the device and/or existing owner app; display list in app; revoke/unpair per slot; revoked host session invalidated immediately (new nonce/session key check).
  - Sync/eviction policy with multiple hosts must be explicit: recommended **primary vault** (macOS) owns owner key and ACK/eviction; secondary hosts (iOS) may stream sealed records/control but cannot cause eviction unless designated; alternatively all hosts' ACK ranges are tracked and device evicts only records ACKed by the designated vault/primary. Define in protocol doc before implementation.
  - Shared owner key distribution (if iOS also needs to decrypt): only via explicit secure flow (QR/local encrypted transfer/Keychain); default phone remote may not hold private key yet.
- **CONN-PAIR-06 Pairing/control security:** session authenticated encryption; nonce/counter; rate limits; pairing lockout; no test/debug services in product; unpair clears slot; factory reset clears all keys/pairings.
- **CONN-PAIR-07 Trusted-device approval UX (Deadbolt-style short code):** adding a new host/phone/pendant can use a short single-use code (words or numeric, human-readable) shown on the new device/host and approved on an already-trusted device; short TTL (≈5 min), one failed confirmation invalidates/rotates the code, device side still requires button/LED presence; record join consent/added-device event; no unauthenticated joins. Pendant without a screen displays/confirms via LED/button while the trusted app displays the code.

### 5.3 Sharing protocol — commands, manifests and file sync (BLE + Wi-Fi)

**Transport roles**
- **BLE:** discovery, pairing, connection handshake, control/status, notifications, small command/response, calibration control, Wi-Fi provisioning, fallback file transfer.
- **Wi-Fi:** on-demand bulk transfer of sealed records/OTA data, discovery over local network (mDNS/Bonjour) or local session; credentials provisioned over BLE; no internet.
- **USB:** fastest local transfer + recovery/dev shell; macOS primary can use USB bulk path (to be designed; currently CDC shell; firmware can add binary bulk protocol/CDC-ECM or use existing shell for debug only; production vault sync needs a proper binary transport).

**Protocol requirements**
- **PROTO-01 Session handshake:** versioned request/response; authenticate with pairing key; exchange supported capabilities, max MTU/chunk, Wi-Fi capability/state; issue session ID/keyed MAC/AEAD; expiry/idle timeout; rekey/reconnect/resume.
- **PROTO-02 Manifest:** authenticated endpoint returns storage state: device time, free/used bytes, segment ranges by session/seq, per-record metadata (seq, session, captured_at_ms/epoch if synced, duration_ms, bytes, CRC32/sha256, star flags, sealed container version, optional motion summary), unsynced ranges, fault/battery state. Only sealed metadata; no plaintext.
- **PROTO-03 Selection:** app can request `new`, `all`, `starred`, `session`, `seq range`, or `date range`; device streams only requested sealed records. No implicit deletion from selection alone.
- **PROTO-04 Transfer:** chunked with offsets/lengths, sequence numbering, CRC/checksum verification; resumable after disconnect from last acknowledged offset; idempotent on retry; flow control/window; backpressure; progress notifications; timeouts; bounded buffers; no plaintext conversion on device.
- **PROTO-05 ACK/evict:** host verifies received record integrity (CRC/header) before ACK; device stores per-host/per-vault ACK cursor; eviction only for ACKed records per retention policy; report eviction to app; never evict unACKed/unsynced records; full/retention policy visible.
- **PROTO-06 BLE fallback:** if Wi-Fi unavailable, app shows explicit user confirmation: available records/size, estimated time, “send over Bluetooth”, foreground/screen-on requirements, pause/cancel/resume; BLE transfer must support selected subsets; control channel stays authenticated and responsive. On iOS cellular-only/no Wi-Fi/hotspot not available, never silently use cellular (no cloud anyway); show BLE option.
- **PROTO-07 Wi-Fi provisioning/ephemeral sharing:**
  - App sends Wi-Fi credentials over authenticated BLE (or device SoftAP setup if implemented); device stores encrypted and connects only when user starts a sync/OTA session.
  - “Momentarily enabled” Wi-Fi policy: radio off by default; on user request start sync, bring Wi-Fi up, discover/announce service (mDNS `_pendant._tcp.local` or app↔device direct IP exchange over BLE), transfer, then disable Wi-Fi and return to low-power BLE; LED indicates sync; fail/timeout tears down radio.
  - Local network modes to support/port: (a) both on same LAN/router; (b) iPhone Personal Hotspot (device joins hotspot; note iOS does not expose hotspot credentials automatically — onboarding/manual; no cloud); (c) device SoftAP + app joins via `NEHotspotConfiguration` if nRF7002 SoftAP is hardware-verified; (d) BLE fallback. True Wi-Fi Direct/P2P as on Android is not generally available to third-party iOS apps — treat as feasibility gate, not assumed.
- **PROTO-08 Concurrency:** BLE status/notifications continue during Wi-Fi transfer where possible; if radio coexistence requires pausing BLE notifications, protocol must hand over gracefully; sync state reported consistently in app/firmware.
- **PROTO-09 Security:** all sync chunks are already sealed end-to-end (owner key); link session additionally authenticates/authorizes; replay/reorder protection; never log keys/Wi-Fi passphrases/plaintext.
- **PROTO-10 One-time outward share (optional, Deadbolt-style):** confirmed on the host; host daemon serves a selected exported moment/audio/transcript live over a one-time link restricted to local network/Tailscale/loopback with explicit TTL and revocation (nothing uploaded; recipient needs no vault). This is separate from paired-device sync; BLE/local transfer when co-located; raw audio only when the owner explicitly picks it.

### 5.4 Calibration protocol & hardware self-tests

- **CAL-01 Calibration data model:** versioned record per component with timestamp, firmware/hw version, temperature (if applicable), method, raw inputs summary, computed offsets/scales/matrix/bytes, status (factory/default/user-calibrated), passed/failed. Stored in device persistent settings + mirrored in host vault; resettable to factory defaults; factory defaults in firmware; no cloud.
- **CAL-02 IMU self-calibration:**
  - Gyro bias: require stationary flat/held-still sample (e.g., 2–5 s) with motion rejection; store offsets (current measured bias ~-2.4 dps Y); report residual/noise; re-calibrate after temperature change if needed.
  - Accelerometer orientation/scale: at minimum gravity magnitude sanity and axis frame mapping (which physical face/axis = +X/+Y/+Z, face up/down) so gradient/gesture direction matches device; optional 6-position offset/scale if accuracy demands.
  - Thresholds/tap tests if embedded functions adopted: prompt user to tap (single/double/hold/still) and report success/confidence; store thresholds; not required for core capture.
- **CAL-03 Battery/gauge self-test/calibration:** read-only validation of BQ27427 (voltage/flags/current/SoC/temp validity, charge detection), compare gauge vs host expectations; no unsafe gauge config; report battery health/fault; low-battery thresholds tested with real discharge curve (not user calibration).
- **CAL-04 Audio self-test:** user records/speaks ~2 s; firmware/host reports RMS, DC offset, noise floor estimate, clipping, PDM/mic presence; verify rail enable/disable; no user-tunable acoustic gain unless hardware supports (PDM fixed); display result; guide user on mic issue.
- **CAL-05 Button/side key self-test:** guided press/release/hold; verify debounce/timing and gesture classification; report measured durations; not a factory calibration of hardware, but validates UX thresholds. Loader recovery hold notice included.
- **CAL-06 LED visual self-test:** red/green/blue/white levels and brightness sweep (0–100); user confirms channels visible (or host report); ensure mapping/color order correct.
- **CAL-07 Storage self-test/health:** NAND ID/health, bad-block/ECC counters, ring integrity scan (read-only boot-time/triggered), free space; no destructive test from app until scratch/ring validation is approved; report result.
- **CAL-08 Time/RTC drift:** no coin cell; on each connect compare host UTC with device wall-clock/uptime; record drift; sync time anchor; report unsynced time after long power-off; optional drift compensation if measured.
- **CAL-09 Wireless self-test:** BLE RSSI/connection checks, Wi-Fi scan/provision test; calibration not needed; show signal quality hints and Wi-Fi availability state.
- **CAL-10 Calibration UX:** app surfaces calibration tasks only when needed (first setup optional IMU/orientation; diagnostics menu has all self-tests); device LED/state visible during tests; calibration mode refuses/records? It must not record audio while calibration/mic test runs except guided self-test; abort restores state.

### 5.5 OTA protocol

- **OTA-01** App queries firmware versions/update availability from local bundle or owner-provided image; signs by owner key; firmware exposes update state and capability.
- **OTA-02** Transfer staged image over USB/Wi-Fi (or large-BLE fallback if small), into NAND staging area; verify SHA/signature before reboot; display progress on LED/app; power-loss safe; resume/restart safe.
- **OTA-03** Reboot into loader verification; confirm/rollback policy per loader capabilities; if update fails, device remains recoverable via `2FE3:0110`; no unauthenticated remote OTA; app warns not to disconnect/power off.
- **OTA-04** Firmware update never deletes sealed recordings/star marks/settings; factory reset separate explicit action.

### 5.6 Diagnostics & shell policy

- **DIAG-01** Product firmware disables/guards raw shell commands (devmem/flash/ftl/config reset/etc.) behind authenticated diagnostic mode or separate engineering image; USB CDC shell remains for recovery/engineering only; app exposes plain-language status + fault codes + optional log export.
- **DIAG-02** Reset cause/crash journal persisted; app reports "why" (e.g., mic error, storage full, watchdog/reset pin, low battery) and next action; test image diagnostics (`uxtest reset`) are dev-only.
- **DIAG-03** Logs avoid secrets/passphrases/keys/audio; app debug export is owner-authorized and bounded; no telemetry egress.

---

## 6. iOS app requirements (planning level — not full UI design yet)

Baseline: **Rust + Rune** shared app UI (Anomaly Rune, pinned dev rev; iOS UIKit host/RuneView; `Cx::safe_area()`, mobile lifecycle); platform bridges for CoreBluetooth, Network.framework/NEHotspotConfiguration, Keychain/Secure Enclave, background modes and notifications; shared Rust core for protocol/state; local-only, no cloud.

- **IOS-STACK-01** Build UI in Rune, not SwiftUI; isolate iOS-platform services (CoreBluetooth, local network/Bonjour, hotspot join, Keychain/Secure Enclave, background tasks) behind narrow Rust FFI/Swift bridge crates as in Deadbolt; use headless Rune snapshots/element-tree tests for UI verification; honor Rune iOS deployment target/build scripts and mobile input/accessibility rules.
- **IOS-ONBOARD-01** First-run intro: local-only claim, LED legend (recording/ambient/paused/fault), button controls, privacy/no cloud, what data leaves device (only sealed files synced to paired host/vault; KB via Host).
- **IOS-ONBOARD-02** BLE scan/connect: discover unprovisioned pendants; pairing confirmation via numeric code + device button/LED; permission prompts explained (Bluetooth; local network if Wi-Fi scan/join used; notifications optional); handle denied/limited Bluetooth gracefully.
- **IOS-ONBOARD-03** Owner setup: generate/store owner keypair on device secure storage (or import/derive via macOS vault later — decide multi-device key flow), backup/export warning; send owner public key; confirm device stores it; set device name; optional calibration wizard; time sync.
- **IOS-MULTI-01** Device list: multiple pendants, status (connected/battery/storage/sync/fault/firmware), add/remove/rename; multiple paired hosts handled by pendant; show pairing slots/revoke own pairing; factory reset/unpair flows explicit, warning about wiping unsynced data.
- **IOS-CONTROL-01** Live status via BLE: battery, storage free/used, recording state, ambient state, LED state indicator, sync status/progress, time sync state, firmware version, fault; notifications for fault/low battery/sync complete. Control (only if opted): start/stop/star? Avoid accidental recordings; physical button primary.
- **IOS-SYNC-01** On-demand sync: list new/starred/sessions; choose Wi-Fi or BLE; Wi-Fi transfer if local network available; progress/ETA/pause/resume/cancel; **if no usable Wi-Fi / cellular only / hotspot unavailable, show explicit modal "Wi-Fi not available — Send over Bluetooth (slower)" with size + ETA + foreground/screen-on note**; never silently block or silently fail; BLE fallback optional with confirmation.
- **IOS-SYNC-02** Wi-Fi setup: onboarding asks for Wi-Fi credentials (or use iPhone hotspot guidance); sends credentials over BLE; device joins; app discovers device on local network (Bonjour/IP); if device SoftAP mode adopted, join via `NEHotspotConfiguration` with entitlement; handle iOS local-network permission; avoid using cellular for device traffic.
- **IOS-SYNC-03** iOS background constraints: document that long BLE/Wi-Fi transfers require foreground/screen-on or supported background modes; handle interruptions, reconnect/resume; no background recordings on phone.
- **IOS-CAL-01** Calibration & self-test screens per §5.4: IMU still calibration (with visual orientation guide), audio test, button test, LED check, battery status, storage health; show pass/fail and save records; reset calibration.
- **IOS-SEC-01** Key storage in Keychain/Secure Enclave; biometric app lock optional; no secrets in logs; unpair wipes pairing key; app privacy manifest; no analytics/cloud.
- **IOS-OTA-01** Check/update firmware: warnings, battery/power conditions, progress; prefer macOS vault for large OTA; fallback BLE/Wi-Fi if supported; never expose update to unpaired devices.
- **IOS-SHARE-01** Optional share/export of a moment/transcript (share sheet, files), not the core sync protocol; KB feed happens on host (later).

## 7. macOS app requirements (planning level)

Baseline: Rust workspace with a **headless core/daemon** owning keys, vault, sync and KB feed, plus a **Rune** desktop app as a thin client (Deadbolt pattern; shared Rune components with iOS where practical); platform bridges for CoreBluetooth, USB, Network/Bonjour, Keychain/Secure Enclave; local Whisper/ffmpeg and local vault; KB bridge to Beam.

- **MAC-STACK-01** Build the UI in Rune (Rust) as a thin client; headless daemon/CLI works without the UI and exposes a local IPC/socket protocol (agent-friendly); platform helpers (Secure Enclave/Keychain/Bluetooth/network) live in isolated bridge crates; use Rune headless `--snap`/element/story tests and `rune-cli` dev loop; app must stay usable without macOS-only assumptions where shared with iOS.
- **MAC-01** Setup/onboarding: scan USB/BLE, pair/claim owner role, generate owner keypair in Keychain/Secure Enclave, encrypted backup/export/restore ceremony; setup Wi-Fi credentials; connect to KB feed config (SSH host/KB path or kb-mcp API) without storing secrets in logs.
- **MAC-02** Multi-device registry: manage multiple pendants (status/battery/storage/firmware/calibration/sync cursors), revoke pairings; primary vault designation for eviction ACK; time sync.
- **MAC-03** Sync/receive: USB serial/bulk first (fastest), BLE control/status, Wi-Fi on-demand; verify sealed records CRCs/sha; resume; ACK after verify; update device cursors; retention/evict policy display; queue offline.
- **MAC-04** Vault: raw sealed records + decoded audio + manifests + transcripts stored locally in owner-controlled directory; encryption-at-rest with Keychain key; backup/export; never commits raw audio to KB by default; retention policy.
- **MAC-05** Local processing: decode Opus (existing host decode libs) to WAV/Opus archive; local Whisper transcription (timestamps, optional multi-pass/diarization later); star markers/session metadata/motion summaries; transcript markdown and JSON manifest; no cloud calls.
- **MAC-06** KB bridge: generate KB feed packet per moment/session (source markdown + manifest + hashes); sync to Beam `~/hub/kb/sources/pendant/...` + inbox pointer via SSH/rsync or kb-mcp API; respect KB conventions (source-first, explicit paths, no auto-canonical facts without review); report sync receipts; later KB synthesis integration.
- **MAC-07** Calibration/diagnostics: same capabilities as iOS plus USB/BLE, detailed logs, sensor self-tests, reset cause/crash journal, firmware version, NAND/storage health, OTA staging/upload, shell for engineering mode.
- **MAC-08** Local network/Wi-Fi: discover pendant via Bonjour/IP; Wi-Fi provisioning; fallback BLE; no cloud/analytics; menu bar status (battery, sync, recording).
- **MAC-09** OTA: download/load signed image, verify, stage via USB/Wi-Fi, progress/recovery guidance; warn about loader recovery button combination.
- **MAC-10** Privacy: no telemetry; transcript/audio stays local; KB write is explicit/visible with receipts; owner key backup only explicit user action.

## 8. KB integration requirements (Beam + KB-MCP) — later build, contract now

- **KB-01** KB location/service known: beam `~/hub/kb`; kb-mcp running launchd `xyz.umgbhalla.kb-mcp` with `KB_ROOT=/Users/beam/hub/kb`, `KB_ENABLE_WRITES=1`, `KB_SYNC_REMOTE=git@github.com:umgbhalla/kb.git`; cloudflared `https://kb.umgbhalla.xyz/mcp`. Don't disturb live dirty worktrees; commit explicit paths only.
- **KB-02** New source convention: `sources/pendant/` with README and per-day/session source notes; frontmatter metadata; transcript (markdown/code block) + provenance + uncertainty; audio originals stored in local vault outside Git (or LFS only if explicitly selected); device/session/seq/sha256 references; star markers and motion context. Optionally future `devices/limitless-pendant-*` and `projects/pendant/` pages when evidenced.
- **KB-03** Feed path: macOS host produces feed packet → beam-side feed worker (or explicit sync script) writes source pages + `inbox/` dated pointer for meaningful moments; then `kb-mcp`/agent can search (`kb.find/locate/read`) and, when requested, promote reviewed facts into canonical `people/ projects/ devices/ timeline/` pages with citations and selected-path commit/sync. No automatic canonical edits from unreviewed transcripts.
- **KB-04** Privacy/guardrails: no cloud STT/LLM; no secrets/keys/audio in Git; no raw private dumps in wrong places; respect KB `AGENTS.md`/`intake.md`; keep capture, review, synthesis distinct; source transcripts labelled automatic/uncertain until human-verified.
- **KB-05** Recall: KB-MCP search must retrieve pendant transcript pages too; expose query path for user ("what did I say about …"); `comms` can cross-reference contacts; transcript search should work locally on Mac even before KB sync.
- **KB-06** Commit/push rule (owner workflow, 2026-12-13): whenever any assistant/worker commits to the KB, check the outgoing commit, push to the configured upstream, and verify the push result. Commit only the requested/explicit paths; never sweep unrelated live-acquisition changes.

---

## 9. System data model (persistent records)

| Record | Key fields | Owner/storage |
|---|---|---|
| **DeviceIdentity** | model, hw_rev, serial/device_id, BLE addr, firmware versions, protocol version, capabilities, factory_reset_id | Device + apps |
| **OwnerKey** | public key (device stores), private key (host Keychain/SE), key ID/fingerprint, created, backup state | Device pub; host priv |
| **PairingRecord** | host_id, label, host public key, permissions, role (primary vault/companion), created, last_seen, revoked flag | Device NVS; app list |
| **Session/Manifest** | session_id, seq, captured_at (wall + monotonic), duration_ms, frames/packets/samples, sealed bytes, container version, header/payload CRC, sha256, star marker flags, motion summary (optional), firmware version | Device ring + host vault |
| **StarMarker** | marker seq, session, nearest segment seq/frame/sample, uptime/wall time, CRC | Device marks/ring + host vault |
| **SyncCursor** | host_id, acked seq ranges, last sync time, byte counts, eviction cursor | Device + host |
| **CalibrationRecord** | component, version, method, offsets/scales/matrix/thresholds, metrics, timestamp, hw/fw version, temperature | Device NVS + host vault |
| **Settings** | LED brightness, capture options, VAD/ambient, sync/Wi-Fi, locale/name, retention | Device NVS |
| **TimeAnchor** | wall UTC, uptime ms, sync source/host, drift estimate, quality/unsynced flag | Device NVS + host |
| **Diagnostics/Crash** | reset cause, fault code, uptime, fw version, counters, bounded journal | Device NVS/NAND + host export |
| **KBFeedPacket** | local packet id, source md, manifest JSON, sha256, target KB path, sync receipt | Host + Beam KB |

---

## 10. Non-functional requirements & targets

- **NFR-01 Local-only:** zero cloud dependency; no telemetry; no internet requests from device/app except explicit KB feed via owner-configured beam path; no vendor servers.
- **NFR-02 Memory/flash budgets:** clean product image must fit single-slot internal flash; target ≥20% headroom (current test build 64% flash/88.6% RAM of region budgets — RAM headroom is tight; BLE+Wi-Fi+auth additions need measurement/trimming). NAND ring RAM/flash bounded; no dynamic heap in FSM core.
- **NFR-03 Audio integrity:** zero dropped frames/segments in ≥60 min and target 8 h/24 h; gap-free; no plaintext commit; <2 s finalize at stop; star writes non-blocking.
- **NFR-04 Responsiveness:** tap→LED feedback <100 ms; hold→saved <2 s; pairing/connect onboarding <30 s; pairing status visible; app actions acknowledge quickly.
- **NFR-05 Sync throughput targets (to validate):** sealed data rate ≈3.58 kB/s (7,160 B/2 s); 1 min ≈215 kB, 1 h ≈12.9 MB. BLE 5 2M PHY target ≥100 kB/s (1 h ~2 min); 1M PHY realistic 20–80 kB/s (show ETA; BLE fallback for small sets/long recordings with warning). Wi-Fi LAN target ≥1–2 MB/s (≥1 h in <15 s); USB bulk fastest. All on-demand, resumable.
- **NFR-06 Reliability:** power loss at any write/transfer/update point must not lose already-sealed audio or corrupt settings; atomic commits; boot recovery; sync resume; crash journal.
- **NFR-07 Battery/thermal:** measured targets before promises: continuous capture ≥8 h, ambient/standby days; low/critical policies; thermal guardrails; charging truth validated.
- **NFR-08 Privacy/security:** owner key in hardware-backed storage where possible; BLE LE Secure Connections; session auth/anti-replay; encrypted-at-rest host vault; no secrets/plaintext audio in logs/Git/KB; visible LED invariant.
- **NFR-09 Compatibility:** protocol version/capability negotiation; app/firmware update compatibility; optional stock-protocol adapter later; no silent breaking change.
- **NFR-10 Testability/evidence:** compile-time test gates; automated host/sim tests; hardware evidence files with measured numbers; recovery images preserved; build cache pruning keeps keys/evidence/dumps.

---

## 11. Build phases & gates (post-planning)

### Phase A — Firmware foundation (device-first; no apps yet)
1. Private target-block NAND backup → owner-approved single-block scratch test → NAND ring integration + power-cut tests (≥24 h sealed capacity).
2. Persistent settings/owner-key/pairing records/calibration/time/crash journal; embedded star metadata in sealed records.
3. Re-integrate BLE stack + Wi-Fi stack into clean product firmware; USB bulk/data transport; coexistence/current measurements.
4. IMU calibration/orientation context + optional motion metadata; finalize product button/LED truth table and gesture grammar; remove test hooks from product image; OTA staging basic.
**Gate:** clean product image boots/recovers, 8 h capture zero loss, ring power-cut safe, BLE/Wi-Fi stack verified with bounded current, persistent keys/time survive reboot, product LED/button verified.

### Phase B — iOS/macOS protocol + onboarding/pairing + calibration
1. Freeze protocol spec (BLE GATT service, auth handshake, manifest, sync, calibration, OTA states) and shared test vectors.
2. macOS app MVP (pair/onboard, vault/key custody, USB/BLE sync, local decrypt/decode/transcribe, calibration screens).
3. iOS app MVP (onboarding, pairing, multi-device list, status, BLE control/status, on-demand sync with Wi-Fi/BLE fallback UX, calibration; background limits handled).
4. Multi-device pairing/roles/revocation; calibration data sync; test pairing negative/security cases.
**Gate:** iPhone + Mac both pair to one pendant; multi-pendant list works; BLE fallback clearly offered on cellular-only; calibration persists; sync resume/ACK/evict verified; physical LED truth verified during pairing/sync/calibration.

### Phase C — Ephemeral Wi-Fi sharing / Wi-Fi Direct feasibility
1. Test nRF7002 SoftAP, mDNS/Bonjour, iPhone hotspot, LAN modes; choose supported path(s) per iOS constraints.
2. Implement on-demand Wi-Fi session: provision over BLE, enable radio only for session, transfer, disable; LED visible; retry/timeout; no persistent radio.
3. Throughput/coexistence/current tests; fallback to BLE; certificate/session auth.
**Gate:** Wi-Fi sync works on same LAN and at least one phone-hotspot or SoftAP path; radio returns off; BLE control remains reliable; BLE fallback works with clear UX when no usable Wi-Fi.

### Phase D — Host vault + KB feed
1. macOS ingest pipeline: vault, Whisper transcripts, moment manifests, KB feed packet; verify with real sealed recordings.
2. Beam-side feeder launchd job writing `sources/pendant/...` + inbox pointers; select-path commit/sync; KB-MCP search verification.
3. Later: reviewed KB synthesis/recall; maybe local macOS search.

### Phase E — Ambient/power/OTA
- VAD/ambient opt-in, low-power sleep measurements, shipping mode/VBUS, signed NAND-staged OTA with loader fallback, app update UX.

---

## 12. Open questions / decisions required before/while building

1. **Rune app workstream:** resolved as `anomalyco/rune` (Rust + Rune) for macOS and iOS. Remaining: pin exact Rune `dev` rev, split Rune UI vs headless daemon/core, choose iOS bridge boundaries (CoreBluetooth/local network/NEHotspotConfiguration/Keychain/Secure Enclave/background) and iOS deployment target; add headless `--snap`/element tests. Deadbolt `crates/app`/`ffi`/`enclave` are the structural reference.
2. **NAND:** owner approval for single-block scratch + private target backup; die role split (CS1 capture / CS3 OTA spares vs combined ring); exact FTL/ring parameters and power-cut test plan.
3. **Wi-Fi Direct/SoftAP on iOS:** iOS has no general third-party Wi-Fi Direct P2P; confirm acceptable local modes (same LAN, iPhone Personal Hotspot, device SoftAP via `NEHotspotConfiguration`, or BLE-only fallback). Verify nRF7002 SoftAP/AP support and power.
4. **BLE fallback thresholds/UX:** max size/ETA warning; foreground/screen-on messaging; whether BLE transfers allowed for non-starred long sessions.
5. **Multi-device ownership:** owner key on iOS or only Mac? Primary vault/ACK/eviction policy; max pairing slots; sharing with third parties (not same as multi-device personal pairing) — separate future feature.
6. **Calibration scope:** which thresholds are user-calibrated vs factory/self-test; IMU 6-position vs flat+frame only; battery gauge calibration/reads; LED brightness floor.
7. **IMU product role:** motion/context tagging only vs wake gesture; if wake, IRQ GPIO/probe or poll schedule; full-scale range defaults; gradient as product feature or test/demo.
8. **VBUS/charger pins:** identify charger status/VBUS detection to support charging UX, low-power sleep, shipping mode wake.
9. **Product gesture truth table:** finalize colors/timings/priorities with app; ensure recording LED always visible; decide whether test-only gestures are removed.
10. **KB write policy:** whether beam feeder auto-commits `sources/pendant` or leaves for reviewed commits; source naming/frontmatter exact schema; audio attachment/LFS scope.
11. **USB data path:** whether product host sync uses binary USB CDC/bulk, CDC-ECM, or shell commands initially; macOS first vs iOS first (Mac needed for vault/transcription).
12. **Security model depth:** pairing auth/key exchange scheme, session encryption, permission scopes, recovery/backup of owner key, wipe semantics; keep minimal safety per owner preference.

---

## 13. Quick verification checklist for this document

- [ ] Product firmware requirements reviewed by owner; test-only features separated.
- [ ] Original-feature glossary verified against stock docs; no stock behavior marked verified that wasn't.
- [ ] Protocol spec (pairing/manifest/sync/calibration/OTA) written as separate wire document before app code.
- [ ] Hardware feasibility gates (NAND scratch, Wi-Fi SoftAP/P2P, IMU IRQ, VBUS) have explicit test plans and owner approval.
- [ ] iOS/macOS app design starts only after firmware/protocol requirements and hardware gates are settled.
- [ ] KB feed convention `sources/pendant/` discussed with Beam KB conventions before any writes.

---

*End of planning draft. No firmware, app, or KB writes were performed for this document.*
