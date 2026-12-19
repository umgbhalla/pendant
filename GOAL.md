# GOAL — own the Limitless Pendant, build a local-first private memory pendant

Status: **win state 3 achieved (ownership) · gap-free 60-min bench PASS ·
physical button PASS · UX-test and IMU/gradient experiments verified in test
images (2026-12-19) · device-side storage/persistence/provisioning next** ·
updated 2026-12-19 · owner's device · local-only · no probe/SWD · no cloud agents.

## 1. North-star goal

**Make the pendant a durable, private, owner-controlled memory appliance:**

> “If the pendant says it saved it, you can get it back — and only you can read it.”

The pendant is the visible capture appliance (`tap`/ambient opt-in); the local
companion is the brain for sync, transcription, search, and recall. Preserve
the original frictionless one-button/no-screen memory reflex; remove cloud
dependency, vendor lock-in, silent data loss, thermal debt, and opaque data
paths.

- Pillars: **Remember without friction** · **Own the memory** · **Extend responsibly**.
- Product metric: **useful recalls/week**; guardrails: **0 unrecovered committed
  segments**, **0 default cloud egress**.
- **Raw-capture / host-processing policy (owner, 2026-12-18):** prefer capturing
  the native/raw payload on-device (formatted raw data where we know it, e.g.
  native PDM→Opus stream, raw NAND/motion/session artifacts) and defer
  conversion, transcription, beamforming/array processing, and other selectable
  algorithms or mechanisms to the host (iPhone/Mac/companion). If a hardware
  feature is toggleable, collect its raw observable/session presence on-device
  and process/derive on the host rather than baking heavy or lossy transforms
  into firmware. Paraphrase: **device = durable raw-near sensor/capture logger;
  host = converter/transcriber/interpreter**.
- Scope guardrails: ambient recording is opt-in, visibly indicated, one hold
  from pause; no covert mode. Seal before persistent commit; owner key;
  LED-primary feedback (haptic only after hardware proof); loader recovery is
  inviolable; no radio OTA until shim/dual-slot + authenticated control pass
  power-cut drills.
- **Paused / not wanted now:** a true macOS system virtual-microphone driver
  (BlackHole/loopback HAL); **Limitful integration and host companion `pendantd`
  vault/UI/index/STT/search/recall are de-prioritized (owner, 2026-12-19).**
  Priority is device firmware: capture/storage/NAND, power/sensor behavior,
  minimal provisioning/transfer, then OTA. Keep only minimal host tools for
  decrypt/decode verification, backups, provisioning/transfer helpers.

## 2. Current reality (verified on the owned device, 2026-12-19)

### Ownership win state 3 — achieved

The stock firmware was replaced purely over USB (stock serial recovery →
zcbor idle-frame hijack → SRAM shellcode → NVMC loader rewrite); no SWD
probe, flashing adapter, glitcher, or PCB/voltage modification.

| Component | State |
|---|---|
| Loader / trust root | our MCUboot **53,672 B**, sha256 `fee2b4dc…d010`, unchanged; recovery USB `2FE3:0110` |
| Full app | signed **824,588 B** / raw 824,436 B, `imgtool verify` OK; USB `2FE3:0111`; slot 99.66% flash / 99.55% RAM |
| Net core | our B0N-signed **126,244 B** HCI controller embedded, PCD auto-recovery, `NET1` heartbeat; other cores ours |
| Local audio | PDM 16 kHz mono → Opus 1.6.1 CELT 24 kbit/s 60-B packets → OPNDOP1 5-slot store → RFC 9180 HPKE seal (`kind=2`) |
| USB protobuf | live `RealTimeAudioData` (`micstream`); stored `StorageBufferMsg`/`FlashPage` (`micsync`) — host decode verified |
| BLE GATT | stock UUIDs `632de001/2/3`, MTU 247, stock envelope, batch/live audio, stock dictation (desktop); open GATT |
| Wi-Fi | nRF7002 full system/STA + internal 96 KiB RPU patch, real scans, WPA2 association + DHCPv4 + UDP echo |
| Power monitor | clean BLE-only build **264,943 B** signed / 264,792 B raw (32.01% flash / 38.57% RAM), BQ27427 read-only gauge, CPU load, net heartbeat, RGB LED + BLE control `632de012`, BLE `F6:CE:36:12:34:58`; USB `2FE3:0112` |
| Power facts | charging ~+88–89 mA at 33–34 °C; battery idle CPU 0–0.1%, net 10 Hz; full green LED adds no measurable slope beyond noise |
| Host quick wins | `tools/host/pendantctl.py`, `mqtt_bridge.py` + loopback broker, `power_baseline.py`; `tools/audio/pendant_mic.py`, `memo_export.py` (local `whisper-cli`); `vendor/limitful` is a submodule of our `umgbhalla/limitful` fork |
| Layout | loader `0x0..0x14000` · app slot `0x14000..0xDE000` · audio `0xDE000..0xE8000` (5 × 8 KiB) · nRF70 patch `0xE8000..0x100000` |

Exact logs, hashes, and command output live in `docs/evidence/` (index:
`docs/evidence/README.md`); phase-2 closeout:
`docs/archive/history/project-summary-2026-12-18.md`.

Recent test-image results (2026-12-19): UX-test firmware verified synthetic and
physical gesture grammar, LED pattern engine/themes, ambient breathing/pause/
resume, tap-then-hold dry run and FAULT short-hold recovery (long physical hold
can trigger reset-pin loader entry; not a product gesture). IMU
LSM6DSM/LSM6DSL-family at I²C1 `0x6A` brought up: accel/gyro/temp at 104 Hz,
FIFO continuous mode (104 sets/s, 0 overrun), 30 s recordings (3,104 samples
each; static and motion runs), orientation→LED gradient and button-triggered
120 s gradient mode in the test image. Evidence:
`docs/evidence/ux-imu-test-firmware-2026-12-19.md`; contracts:
`docs/ux-contract.md`, `docs/hardware-capabilities.md`.

### Current running device / recovery (state at last update)

- **Last documented flash (2026-12-19):** the combined UX+IMU test image
  `build/moment-imu-test-fw/moment.signed.bin` (531,259 B signed / 531,108 B
  raw, digest `544f32a8…f961`) was left idle (`capture=IDLE`, LED off) after
  experiments. The normal image remains preserved at
  `build/moment-fw/moment.signed.bin` (signed **511,008 B** / raw **510,856 B**,
  digest `7ea79dd5…c73ad`) and is the product base; restore via loader recovery
  (`recovery` shell command → USB `2FE3:0110` → `build/custom-fw/upload_app.py
  --reset`). Test features (`PENDANT_UX_TEST`/`PENDANT_IMU_TEST`) are
  compile-gated and must not leak into the normal image; test-image idle single
  tap starts a 120 s gradient demo, not audio capture.
- **Normal-image 60-minute bench PASS (2026-12-19):** prior documented clean
  moment run: `1,801` new sealed segments, `180,090` frames = `3,601.8 s` audio
  over `3,601.913 s` window (99.997%), `dropped=0`, `fault=0`,
  `plaintext_committed=0`, `59` new durable stars (marks `count=64 slots=128`),
  latest ring `valid=5 max_seq=5038` all `flags=2 crc_ok=1`; final partial
  `seq=5038` host-opened/decoded to 1.820 s WAV. Final idle state:
  `capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF stars=191 session=2
  dropped=0 committed=1836 fault=0 plaintext=0 sealed=0
  plaintext_committed=0 audio_busy=0`. Forced marks-wrap stress had separately
  passed (132 markers, erase/restart at `marker_seq=257`, 35 sealed segments,
  0 faults). Evidence:
  `docs/evidence/gapfree-continuous-capture-2026-12-18.md`.
- Recovery: app shell `recovery` → loader `2FE3:0110` → upload signed app
  `build/moment-fw/moment.signed.bin` (or frozen full-app reference
  `build/custom-fw/build/src/zephyr/zephyr.signed.bin`) with
  `build/custom-fw/upload_app.py --port <port> --reset`.
- Local build/source/key trees are gitignored under `build/`; keys stay local.
  Never publish vendor binaries/dumps; loader image remains unchanged.

### Honest gaps (why ownership ≠ product yet)

- Current product base is the clean `moment` profile; full app remains frozen
  reference/recovery image. Remaining device-side gaps: bounded NAND
  single-block scratch test + NAND ring integration for multi-hour storage,
  star markers embedded inside sealed audio records, persistent owner-key/
  settings/time anchor, low-power/IMU/motion/sound-floor truth and adaptive
  sleep policy, minimal USB/BLE→local Wi-Fi provisioning/transfer, then
  NAND-staged signed OTA with loader recovery fallback. Limitful/companion
  `pendantd` are de-prioritized (owner, 2026-12-19). NAND scratch command is
  compile-gated and offline-build-checked only — no erase/program has touched
  the device.
- Raw-capture/host-processing policy (owner, 2026-12-18): device captures
  native/raw-near sensor data; format conversion, transcription, beamforming,
  and selectable algorithms run on the host.
- Hardware truth (2026-12-19): button `P1.05`, RGB PWM pins, PDM pins and I²C1
  gauge@`0x55`/IMU@`0x6A` verified; NAND CS1 P1.15/CS3 P1.12 read-only verified
  (2×512 MiB distinct dies). IMU accel/gyro/temp/FIFO verified in test firmware
  (static gyro bias ~−2.4 dps Y; no interrupt GPIO found; ±2 g/±250 dps clips
  on vigorous shake). Exact IMU variant, second mic/I²S path, haptic motor/
  speaker, battery-backed RTC and VBUS/charger IC pins remain unverified —
  never drive guessed pins.
- Button wake from true System-OFF is blocked by loader entrance behavior
  (`BOOT_SERIAL_ENTRANCE_GPIO=y`, held button at boot enters loader recovery).
- Full-app thermal attribution not causally isolated (Wi-Fi auto-start,
  `NRF_WIFI_LOW_POWER=n`, supplicant/fast adv remain suspects; clean build is cool/idle).
- Wi-Fi credentials/auth not persisted; remote BLE/Wi-Fi control is open and
  must not expose OTA/control until authenticated sessions exist.
- Stock compatibility adapter not built; official-app compatibility unverified;
  timestamps are uptime/host-anchored only; no persistent RTC.
- Audio-quality finding from quick-win test: monitor-speaker speech captured
  by the pendant was low-SNR; mic acoustic/PDM quality remains a P0 hardware
  truth item (clean source WAV transcribes exactly; monitor test does not).

## 3. Product plan — P0 → P3

### P0 — Truth gates & clean foundation (NEXT)

Goal: prove the hardware/product basis and stop building inside the full-app monolith.

- [x] **Tracked clean firmware foundation:** clean power-monitor source moved
      to tracked `firmware/power-monitor/` with configurable board/net-image/key
      paths and `tools/build-power-fw.sh`; rebuilt raw image bit-identical to the
      verified power build (sha256 `64920f1a…b7c6`), `imgtool verify` OK, signed
      264,943 B / 32.01% flash / 38.57% RAM; full app frozen as recovery image.
      Evidence: `docs/evidence/firmware-foundation-2026-12-18.md`. Remaining
      clean-foundation work: shared state-machine/profile modules.
- [x] **Pin / hardware truth probe (read-only) + physical button test:** added
      `hwprobe` in clean `firmware/moment/` profile + flashed hardware-verified:
      button `P1.05` input+pull-up active-low reads released (`pressed=0`), RGB
      PWM0 ready and channel readbacks work (`red 255→255,0,0`,
      `green→0,255,0`, `off→0,0,0`); NAND read-only and IMU bring-up were added
      in follow-up test work; haptic remains unverified (no guessed pins
      driven). **Physical button interaction PASS
      (2026-12-19):** tap start capture (MOMENT_REC session3), quick taps while
      recording `held_ms=141/181 gesture=TAP` wrote durable stars
      (`marker_seq=321/322`, `STAR_FLASH`→green, capture uninterrupted), hold
      `held_ms=1602 gesture=HOLD` saved/stopped (`capture ev=2 act=2 IDLE`,
      LED off, final partial `seq=5067` 80 frames sealed, `fault=0`); second
      hold while idle safely ignored. Evidence:
      `docs/evidence/firmware-moment-profile-2026-12-18.md`,
      `docs/evidence/button-physical-test-2026-12-19.md`.
- [~] **NAND scratch gate:** design + hardware test plan written
      (`docs/design/nand-storage-plan.md`); host-side seal-only
      log-structured ring/FTL implemented in `firmware/common/storage/nand_ring.{h,c}`
      and simulated-NAND power-cut fault-injection harness passes (4 KiB × 64
      pages × 8 blocks; all erase/page/header/commit boundaries, torn commit,
      corruption rejection, bad blocks, wrap eviction; plaintext flag rejected;
      60 s record = 204,360 B sealed = 51 pages fits one 256 KiB block, 8 h =
      480 blocks/120 MiB, 12 h = 720 blocks/180 MiB) —
      `docs/evidence/nand-ring-sim-2026-12-18.md`; integrated into host
      digital-twin simulator. RePendant pin map resolved and one-shot
      **read-only `nandprobe` + unique-ID check** executed on hardware
      (`docs/evidence/nand-readonly-probe-2026-12-18.md`): CS1 P1.15 and CS3
      P1.12 both return Micron `00 00 2c 35`; CS0 P1.13 / CS2 P1.11 return
      zeros. Unique-ID OTP pages read on both: valid complement copies with
      **distinct UIDs** (`unique_distinct_cs1_cs3=1`), feature B0 restored and
      readback-verified on both (`restored=1`), teardown `stopped=1 aux_high=1
      bus_released=1`, app healthy/idle. Latest UID-probe moment build raw
      505,496 B / signed 505,646 B, digest
      `d397f617bd50924dcde3b5ab411882db5d5537209051b968e95a257c4f6e60cb`,
      flashed via unchanged loader 43.0 s, preserved
      `build/moment-fw/moment.signed.bin`. Web/local hardware research persisted
      in `docs/archive/history/hardware-research-2026-12-18.md`. **Read-only raw page backup/verifier
      done:** `nandread <cs> <row> [dump]` + host `tools/usb/nand_read_backup.py`
      double-read/verified selected rows `0,63,64,65536,131071` on CS1/CS3
      (4352 B raw, status=0x00 ecc=0 config=0x10 clean=1, CRC+sha256 manifest,
      private `dumps/nand-readonly/`; CS1 non-blank, CS3 sample blank); latest
      raw 507,356 B/signed 507,507 B build digest `60abed9b…efbf` flashed via
      unchanged loader 43.1 s; no erase/program/feature write. Full 2×512 MiB
      dump design (higher SPIM4 clock + binary USB CDC CRC/ACK bulk stream)
      documented in `docs/evidence/nand-readonly-backup-2026-12-18.md`. Next:
      **Bounded single-block raw driver + host mock tests done:**
      `firmware/common/storage/nand_bounded.{h,c}` accepts only CS1/CS3 and
      exactly `scratch_block`, validates ID 2C35/config 0x10, rejects
      out-of-range block/page/len before any SPI transfer, emits only
      READ ID/GET FEATURE/WREN/ERASE/PROGRAM LOAD/EXECUTE/PAGE READ/CACHE READ;
      host mock verifies erase→all-FF→program→readback→erase, E_FAIL/ECC/timeout
      and zero forbidden opcodes — `docs/evidence/nand-bounded-driver-sim-2026-12-18.md`.
      **Compile-time-gated device command (offline-checked, not flashed/run):**
      `firmware/moment/src/nand_scratch.{h,c}` (CMake
      `PENDANT_NAND_SCRATCH_BLOCK` default `-1` disabled,
      `PENDANT_NAND_SCRATCH_CS` 1/3) exposes `nandscratch info` and
      `nandscratch run CONFIRM-ERASE-CS<cs>-BLOCK<block>` (exact token, refuses
      busy audio, bounded erase → verify all-64-page FF → program deterministic
      pattern → full readback compare/CRC → final erase → final FF verify → safe
      SPIM4 release). Host `tools/usb/nand_scratch_run.py` requires a complete
      64-page double-read private backup manifest and exact token; dry-run
      validation tested. Scratch-enabled build compile check with block 0/CS3:
      signed 517,083 B / raw 516,932 B, RAM 414,452 B (91.99 %), `imgtool
      verify` OK — no device erase/program/load/write issued.
      Gap-free capture implementation + results:
      `docs/evidence/gapfree-continuous-capture-2026-12-18.md` and
      `docs/design/gapfree-capture.md`.
- [~] **Streaming capture + seal-before-commit bench:** clean `moment` profile
      captures real native PDM→Opus CELT (24 kbit/s, 2 s segments), seals each
      segment in RAM via HPKE before committing only encrypted containers;
      hardware-verified host Open/decode/local transcript and
      `plaintext_committed=0`. Durable star markers persist in dedicated 8 KiB
      `pendant_marks` partition (CRC/readback, reboot-verified; journal wrap
      tested). **Sequential 60-min bench (historical):** 1463 × 2 s segments in
      3606.1 s, 0 faults/drops, ~19 % inter-segment gap
      (`docs/evidence/star-markers-and-bench-2026-12-18.md`). **Gap-free redesign
      implemented:** continuous PDM/Opus session + async double-buffer
      HPKE seal/commit; 200 ms PDM DMA blocks (7 slab blocks, staged copy-out
      before encode), OPNDOP1 v1 preserved; coordinator priority 12 / worker 14.
      Short benches on pre-fix 200 ms build: 30 s = 1590 frames (31.8 s audio,
      16 sealed segments, 0 faults), 120 s = 6090 frames (121.8 s audio, 61
      sealed records, 0 faults, all `crc_ok=1`), 2.0 s cadence. **First
      60-min attempt** on 5-slab build ran cleanly 3122.6 s / 1561 sealed
      records then FAULTed (`dmic_read err=-11`) right after a marks-journal
      wrap erase at a segment boundary; root cause was PDM slab-exhaustion edge
      during rare preemption. **Fixed build** (7 slabs + staged copy-out before
      encode, signed 511,008 B/raw 510,856 B digest `7ea79dd5…c73ad`, RAM
      396,996 B/88.11 %): forced marks-wrap-during-capture stress PASS (132
      markers, erase/restart at `marker_seq=257`, 35 sealed segments, 0
      fault/drops, marks/sealed `crc_ok=1`). **Final 60-min re-bench PASS
      (2026-12-19):** `1,801` sealed segments, `180,090` frames = `3,601.8 s`
      audio over `3,601.913 s` (99.997 %), `dropped=0`, `fault=0`,
      `plaintext_committed=0`, `59` new stars, final ring `max_seq=5038` all
      `flags=2 crc_ok=1`, host open/decode of partial `seq=5038` OK. Evidence:
      `docs/evidence/firmware-moment-audio-2026-12-18.md`,
      `docs/evidence/gapfree-continuous-capture-2026-12-18.md`. Remaining:
      star markers embedded inside sealed records, owner-key enrollment UX.
- [ ] **External energy/thermal baseline** and VBUS-aware USB policy; remove
      unconditional `usb_enable(NULL)` only after VBUS detection truth.
- [x] **Shared behavior state-machine core:** tracked `firmware/common/` pure-C
      FSMs for capture (moment/star/opt-in ambient/fault), storage/seal-before-
      commit (`plaintext_committed` invariant + sealed candidate), power
      (charging/low/critical/thermal/standby/auto-save policy) and LED/button UX
      priority; feature flags default ambient/NAND/OTA/haptic/IMU/macOS-mic off;
      compact host check passes (default + ambient-enabled). Evidence:
      `docs/evidence/firmware-state-machines-2026-12-18.md`.
- [x] **Host behavioral digital-twin simulator:** tracked `firmware/sim/pendant_sim.c`
      links real FSM + NAND ring modules and models virtual clock, button/star/
      session timing, 2 s sealed capture segments, mark journal wrap, power
      policy, NAND power-cut injection across all erase/page/header/commit
      boundaries, bad blocks/wrap, and accelerated 60-min (3,600,000 ms / 1,800
      segments / 59 stars / ring latest 8 exact) — `firmware/tests/run_sim_tests.sh`
      all scenarios pass; hardware-free evidence
      `docs/evidence/pendant-simulator-2026-12-18.md`. Agent review fixes applied:
      power wake/recover uses fresh fields; capture/seal/commit faults latch both
      FSMs + recover; ambient start/pause/resume audio wiring; power auto-save/
      critical/thermal stop capture; no optimistic star flash on marker failure.
- [x] **Wired clean `moment` profile (hardware-verified):** `firmware/moment/`
      links common FSMs with real button polling (input-only), BQ27427 read-only
      power sampling, LED pattern output, shell `state`/`fsm`/`hwprobe`, and
      `recovery`; built 257,536 B raw / 257,687 B signed (31.13% flash / 38.76%
      RAM, `imgtool verify` OK digest `f84f6e61…8455`), flashed through unchanged loader in 21.9 s as
      USB `2FE3:0113` “Pendant Moment”; capture/star/save/storage seal-fail/
      commit/fault/recover paths and LED readbacks verified over USB shell.
      Evidence: `docs/evidence/firmware-moment-profile-2026-12-18.md`.
- [ ] **Clean profile behavior fixes:** slow/fast BLE adv policy, low-power
      connection parameters, `BT_ADDR_LE_STR_LEN` address buffer, telemetry v2
      prefix-compatible, adaptive battery poll, settings/NVS reservation.
- [x] **UX-test + IMU bring-up (test images only, 2026-12-19):** `PENDANT_UX_TEST`
      gesture grammar/pattern engine/ambient/fault recovery and `PENDANT_IMU_TEST`
      LSM6DSM FIFO 104 Hz / 30 s recordings / orientation→LED gradient / button
      gradient demo verified; details `docs/ux-contract.md`,
      `docs/hardware-capabilities.md`,
      `docs/evidence/ux-imu-test-firmware-2026-12-19.md`. Test images are
      separate from the normal product image.
- [ ] **Exit gates:** pins verified on unit; NAND power-cut safe with zero loss;
      ≥60 min capture 0 overruns; clean profile ≥20% flash/RAM headroom;
      meter baseline recorded.

### P1 — Private Moment Loop (MVP)

Explicit default capture with visible LED feedback and durable local storage;
device-first, KB feed as the memory outlet.

- Tap starts a Moment; tap while recording marks a **durable STAR** (marker
  with session, timestamp, nearest frame, seq, CRC; survives reboot; never
  pauses/truncates capture); hold saves/stops; ambient opt-in mode has visible
  state and one-hold pause. Normal-image grammar is frozen in
  `docs/ux-contract.md`; test-only gestures stay compile-gated out.
- Seal before commit; durable star markers (embed in sealed records next);
  persistent owner key/settings; host time anchor; fault journal/diagnostics;
  visible storage/mic/battery faults (no optimistic “recording”).
- NAND ring integration + ACK-based eviction (`docs/design/nand-storage-plan.md`);
  minimal persistent identity/settings/time in fixed minimal crypto/settings
  surface.
- Minimal local provisioning/transfer: USB first, authenticated BLE control +
  local Wi-Fi bulk transfer fallback, mirroring verified component builds.
  **Limitful integration and companion `pendantd` vault/UI/search/recall remain
  de-prioritized (owner, 2026-12-19)**; host work is limited to verification,
  backups, provisioning/transfer helpers and the thin KB feed in
  `docs/host-vault.md` / `docs/kb-integration.md`.
- KB feed M1: one memo → local transcript → `sources/pendant/` source page on
  Beam → `kb-mcp` search. No cloud STT; raw audio stays outside Git; automatic
  writes limited to source pages + inbox pointers; canonical KB edits reviewed.
- **Exit gates (device-first):** 7-day pilot: 0 lost committed segments; 0
  plaintext committed; 0 default egress; tap ack p95 ≤150 ms; storage ring
  power-cut safe; sync/decrypt/restore 100% for device→host; KB source page
  retrievable via kb-mcp. (Recall metrics are a later host/KB goal, not a gate
  on this firmware priority.)

### P2 — Ambient daily driver

- Opt-in Ambient VAD + pre-roll + visibly armed/paused; multi-day ring with
  retention/release policy; low-power sleep/System-OFF/wake after truth tests;
  slow BLE adv + charger-aware sync; lazy low-power Wi-Fi bulk sync
  (`net_if_up` before connect/scan, `net_if_down` after, `NRF_WIFI_LOW_POWER=y`,
  persisted credentials/auth); low-battery auto-save; thermal guardrails.
- **Exit gates:** 2-week ambient pilot: 0 lost committed segments/missed stars;
  unsynced-full visibly stops; 8 h catch-up ≤15 min over verified path; auth
  negative tests; battery/thermal targets met.

### P3 — Extend responsibly

- Signed boot shim + dual internal app slots + staged OTA/rollback after
  hardware-gated design tests: boot region `0x14000..0x24000`, A
  `0x24000..0x78000`, B `0x78000..0xCC000` (max 332 KiB signed app), settings
  `0xCC000..0xD4000`, metadata `0xD4000..0xD8000`; K_load/K_app/K_owner/K_dev
  separation; authenticated owner/device sessions; settings/feature flags/safe
  mode; stock-compat adapter; optional MCP/automation/accessibility/HID
  extensions disabled by default; reproducible builds.
- **Exit gates:** 20 power-loss OTA tests recover or fall back to loader recovery;
  rollback/downgrade tests; flag corruption safe; zero impact on product profile.

## 4. Immediate next step

1. **P0 tracked clean firmware foundation — DONE:** `firmware/power-monitor/`
   builds bit-identically to the verified power build via `tools/build-power-fw.sh`
   (`docs/evidence/firmware-foundation-2026-12-18.md`).
2. **Shared state-machine core + wired `moment` profile — DONE:** host check
   green; clean profile built/verified/flashed through unchanged loader (USB
   `2FE3:0113` "Pendant Moment"), `hwprobe` button/RGB and wired FSM shell paths
   verified, recovery images preserved
   (`docs/evidence/firmware-state-machines-2026-12-18.md`,
   `docs/evidence/firmware-moment-profile-2026-12-18.md`).
3. Device-side next: gap-free continuous capture + seal/commit gate is
   **hardware PASS** (final 60-min 2026-12-19: 1,801 segments / 3601.8 s audio /
   0 faults/drops/plaintext) and UX-test/IMU experiments are verified
   (`docs/evidence/ux-imu-test-firmware-2026-12-19.md`). Next = private
   target-block NAND backup then owner-approved **NAND scratch gate** + ring
   integration, persistent settings/owner key/time + embedded star markers,
   power/IMU/sound-presence truth, then minimal provisioning/BLE→Wi-Fi
   transfer. Keep verified loader and full-app recovery path intact.
4. Owner priorities (2026-12-19): **Limitful integration and host `pendantd`
   companion vault/UI/index/STT/search/recall are NOT priority** — prioritize
   device firmware, capture/storage/power/provisioning/OTA. **Auth/security is
   not a priority beyond minimal safety** (fixed one-scheme seal, no excess
   encryption controls, loader recovery inviolable); tests optional; use local
   read-only subagent swarms; periodically prune regenerable build caches while
   preserving keys, recovery images, logs, dumps and refs.
5. Architecture decision: stay **C/Zephyr** for firmware (NCS 3.4/Zephyr 3.5 has
   no Rust integration; FFI/toolchain risk not worth it for the small static FSM
   core). Keep fixed structs/no heap/strict compile checks; Rust/Python okay for
   host tools, revisit isolated Rust FFI only if toolchain is proven + concrete
   safety need.
6. KB integration (owner direction, 2026-12-19): found Beam KB at
   `/Users/beam/hub/kb` and `kb-mcp` at `/Users/beam/hub/kb-mcp`
   (`https://kb.umgbhalla.xyz/mcp`, `KB_ENABLE_WRITES=1`, launchd + cloudflared,
   comms refresh jobs). Active contracts:
   `docs/kb-integration.md` (data flow, `sources/pendant/` schema, guardrails),
   `docs/host-vault.md` (thin local Mac pipeline); detailed requirements:
   `docs/allrounder-system-requirements-2026-12-19.md`. First slice M1: one
   sealed memo → local transcript → Beam source page → verified kb-mcp search.

## 5. Hard constraints & safety

- **No hardware**: no SWD probe, flashing hardware, glitcher, or PCB/voltage
  modifications. USB serial recovery is the final fallback.
- **Local only**: all RE, builds, emulators, fuzzers, web/API fetches and AI
  tooling run on this laptop. No cloud/remote agents for this project.
- **One device client at a time** through `PendantShell`'s lock; only the main
  session touches hardware. New subagents must use
  `opencode-go/deepseek-v4.1-flash` and never touch hardware.
- **Destructive actions** (`flash erase*`, `ftl clear/write*`, `storage
  clear/erase/full`, `mcuboot erase/request_upgrade`, `crypto gen_keys`,
  `config reset`, `settings write/delete`, `dev unpair/shipping_mode/reset`,
  `devmem` writes, new NAND erase) require explicit owner approval and backup
  first. Preserve loader recovery at all times.
- **Never publish vendor binaries/dumps/keys**; `refs/`, `dumps/`, `build/`
  stay gitignored; local signing keys never leave `build/custom-fw/keys/`.
- **Scope guardrails**: opt-in/visible ambient only; no covert recording; no
  default cloud egress; no true macOS virtual-mic HAL work for now.

## 6. Working files & where truth lives

- This tracker: `GOAL.md`; agent brief: `CLAUDE.md`; overview: `README.md`;
  canonical docs map: `docs/README.md`.
- Active architecture/UX/hardware/host/KB contracts:
  `docs/architecture.md`, `docs/ux-contract.md`, `docs/hardware-capabilities.md`,
  `docs/host-vault.md`, `docs/kb-integration.md`;
  requirements backlog: `docs/allrounder-system-requirements-2026-12-19.md`;
  active design notes: `docs/design/gapfree-capture.md`,
  `docs/design/nand-storage-plan.md`.
- Evidence index: `docs/evidence/README.md` (latest:
  `docs/evidence/ux-imu-test-firmware-2026-12-19.md`,
  `docs/evidence/button-physical-test-2026-12-19.md`,
  `docs/evidence/gapfree-continuous-capture-2026-12-18.md`,
  `docs/evidence/nand-*`, `docs/evidence/device-*`).
- Stock RE reference: `docs/reference/README.md` (`ble-protocol.md`,
  `config-fields.md`, `firmware-re*.md`, `shell-dump-2026-12-17.txt`, ...).
- Historical/superseded material (do not execute): `docs/archive/README.md`
  (`archive/exploit/`, `archive/history/`, `archive/tasks/`).
- Build/flash/test/recovery runbook: `REPRODUCE.md`; host tool docs:
  `tools/host/README.md`, `tools/audio/README.md`.
- Local builds/sources/keys: `firmware/` (tracked source), `build/` (gitignored
  outputs: `build/moment-fw`, `build/moment-ux-test-fw`,
  `build/moment-imu-test-fw`, `build/custom-fw`, `build/power-fw`,
  `build/custom-ble-net`, keys `build/custom-fw/keys/`); full app image
  `build/custom-fw/build/src/zephyr/zephyr.signed.bin`; power image
  `build/power-fw/build/src/zephyr/zephyr.signed.bin`.
- Paused/deprioritized client: `vendor/limitful` submodule and
  `docs/archive/history/client-runbook.md`; do not prioritize UI/search/recall.
- Historical RE audits/dead ends are in `docs/archive/` (exploit/pre-lock,
  loader, B0N, NAND/FTL, auth, BLE) and summarized in
  `docs/archive/history/project-summary-2026-12-18.md`; do not re-test ruled-out
  paths.
