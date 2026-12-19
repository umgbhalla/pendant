# Architecture — Pendant all-rounder system

Status: **active architecture** (2026-12-19). Detailed requirement IDs live in
[allrounder-system-requirements-2026-12-19.md](allrounder-system-requirements-2026-12-19.md);
verified evidence is indexed in [evidence/README.md](evidence/README.md);
live priorities/status are in [../GOAL.md](../GOAL.md).

Labels: `[VERIFIED]` proven on the owned unit, `[PROTOTYPE]` exists only in test
firmware, `[PLAN]` proposed/not built.

## 1. System roles

```text
┌──────────────────────┐   sealed records    ┌──────────────────────┐
│ Pendant              │  USB / BLE / Wi-Fi  │ Mac host (thin       │
│ nRF5340 + nRF7002    │ ──────────────────▶ │ vault + local brain) │
│ PDM mic, RGB, button │ ◀── control/ACK ─── │ key, audio, ASR      │
│ SPI NAND, IMU, gauge │                     └──────────┬───────────┘
└──────────────────────┘                                │ feed packet (md + json)
                                                        ▼
                                             ┌──────────────────────┐
                                             │ Beam: KB + kb-mcp    │
                                             │ sources / inbox /    │
                                             │ reviewed knowledge   │
                                             └──────────────────────┘
```

| Role | Runs on | Responsibility |
|---|---|---|
| **Pendant** | nRF5340 app + net cores, nRF7002, PDM mic, RGB LED, button, SPI NAND, IMU, BQ27427 | Capture raw-near audio (and optional IMU context), seal on-device, store durably in a NAND ring, show truthful visible state, pair with owner hosts and serve records on demand. Never needs to decrypt its own recordings. |
| **Phone app** | iPhone/iPad `[PLAN]` | Optional onboarding/pairing, status/control, find/calibration, transfer trigger. Not required for capture. |
| **Mac host / vault** | macOS `[PLAN]` (thin; existing Python helpers `[PROTOTYPE]`) | Owner key custody, sealed-record sync/ACK, decode, local transcription, moment manifests and KB feed packets. |
| **Beam KB + kb-mcp** | `ssh beam`; `/Users/beam/hub/kb`, `/Users/beam/hub/kb-mcp` `[VERIFIED]` | Private personal knowledge base, MCP read/edit/search/git surface, source pages and reviewed synthesis. See [kb-integration.md](kb-integration.md). |

Non-goals in this phase: cloud account/service, vendor backend, always-on
microphone without visible indication, on-device STT/LLM/beamforming,
companion UI/search/recall rebuild (`Limitful`/`pendantd` remain
deprioritized), true macOS virtual-microphone HAL.

## 2. Product invariants

1. **Local-only by default.** No mandatory cloud, account or default egress.
   Device↔host is local (USB/BLE/Wi-Fi); KB writes stay local to Beam.
2. **Raw capture on device, derived processing on host.** Audio is Opus CELT
   16 kHz mono (24 kbit/s, 20 ms frames) and sealed on-device; transcription,
   beamforming and interpretation run on the host (`[VERIFIED]` for mono PDM).
3. **Visible recording truth.** Any microphone capture must be indicated on the
   RGB LED (recording / ambient armed / paused / fault). No covert mode; test
   patterns never replace product capture indication. See
   [ux-contract.md](ux-contract.md).
4. **Never lose committed audio.** Seal before persistent commit; partial
   sessions finalize cleanly; evict ring data only after host ACK; storage-full is
   visible and never silently overwrites unsynced audio. Final 60-min gap-free
   bench PASS: 1,801 sealed segments, 3,601.8 s audio over 3,601.913 s,
   `dropped=0`, `fault=0`, `plaintext_committed=0`
   ([evidence/gapfree-continuous-capture-2026-12-18.md](evidence/gapfree-continuous-capture-2026-12-18.md)).
5. **One owner, explicit recovery.** Private owner key stays on the host; the
   pendant stores public key/sealing material only. Own loader (53,672 B,
   sha256 `fee2b4dc…d010`) and USB recovery `2FE3:0110` are inviolable; stock
   loader was replaced and is not reused.
6. **Fixed minimal crypto surface.** One scheme (HPKE/P-256/HKDF/AES-256-GCM
   container) and minimal owner-key UX; no encryption knobs or cloud upload
   fields in the product.
7. **Stay C/Zephyr on device.** Static FSM core, no heap in the capture path;
   host tools may be Python. Phone/macOS implementation details are outside this
   document.

## 3. Device architecture

- **Capture** `[VERIFIED]`: PDM (CLK P0.04 / DIN P0.05 / enable P1.01) →
  fixed-point Opus CELT 16 kHz mono → OPNDOP1 v1 container → HPKE sealed record;
  continuous session with 200 ms DMA blocks, 7 slab blocks and staged copy-out
  before encode; async double-buffer seal/commit; coordinates at priority 12
  and Opus worker priority 14. See [design/gapfree-capture.md](design/gapfree-capture.md).
- **Storage** `[PLAN + READ-ONLY VERIFIED]`: two 512 MiB Micron 2C35 NAND dies
  on CS1 (P1.15) and CS3 (P1.12); stock exposed one 512 MiB FTL. Current clean
  image keeps sealed records in internal flash/ring; durable NAND ring/FTL
  integration is next (`design/nand-storage-plan.md`). Ring target: ≥24 h
  continuous sealed audio, ACK-based eviction, bad-block/ECC handling.
  Single-block scratch driver is compile-gated and **not flashed/executed**.
- **Persistence / identity** `[PLAN]`: owner public key, settings, pairing
  records, time anchor, calibration, crash/reset journal. No battery-backed RTC;
  host sync sets wall clock, uptime is monotonic. Star markers are already
  durable in the `pendant_marks` partition `[VERIFIED]`; embedding star markers
  inside sealed records remains.
- **Connectivity** `[COMPONENTS VERIFIED, INTEGRATION PLAN]`: BLE via the
  B0N-signed net-core HCI controller image (126,244 B, stock GATT UUIDs/envelope
  proven in the full app); nRF7002 Wi-Fi STA/WPA2/DHCPv4/UDP proven in the
  full/power images. The clean `moment` firmware currently has **no BLE/Wi-Fi
  stack**; USB CDC shell is the current control/development transport.
- **Power** `[PARTIAL]`: 245 mAh Grepow cell + BQ27427 read-only gauge on I2C1
  0x55; charging ~+88–89 mA measured; VBUS/charger GPIO mapping and real runtime
  budgets are unresolved. Low power/standby decisions wait on measurement;
  button wake from true System-OFF is blocked by loader recovery entrance
  behavior.
- **UI** `[VERIFIED + PROTOTYPE]`: single RGB LED + button P1.05; timer-driven
  pattern engine (50 ms tick) with a single-writer rule; ambient is opt-in and
  visible. Current product grammar: tap starts a moment, tap while recording
  adds a durable star, hold saves/stops; test-only gestures/patterns are gated
  out of the normal image. See [ux-contract.md](ux-contract.md).
- **IMU** `[PROTOTYPE]`: LSM6DSM/LSM6DSL-family at I2C1 0x6A, WHO_AM_I `0x6A`;
  accel/gyro/temp at 104 Hz; FIFO continuous mode verified; 30 s recordings and
  normalized 3D-gravity gradient LED verified in test firmware; no verified
  interrupt GPIO. Product role: optional raw motion/orientation context attached
  to moments and a visible-gradient test/demo mode — not required for capture.
  See [hardware-capabilities.md](hardware-capabilities.md).
- **OTA** `[PLAN]`: signed image staged on NAND, verified before reboot,
  loader recovery fallback. No dual internal app slot without an explicit layout
  project; no radio OTA until authenticated control and power-cut drills pass.
  Frozen recovery images remain available:
  `build/custom-fw/build/src/zephyr/zephyr.signed.bin` (full app, 824,588 B) and
  `build/power-fw/build/src/zephyr/zephyr.signed.bin` (power, 264,943 B).

## 4. Host and KB pipeline

1. **Mac vault** (thin): drains sealed records (USB first; BLE/Wi-Fi later),
   verifies/de-dupes by sequence, decrypts with owner key (Keychain/Secure
   Enclave recommended), decodes Opus, stores raw audio **outside Git**, runs
   local Whisper with timestamps and aligns stars/IMU context. See
   [host-vault.md](host-vault.md).
2. **Feed packet**: `manifest.json` + Markdown source note + hashes; never raw
   audio or secrets.
3. **Beam feeder**: local launchd worker (modeled on `kb-comms`) writes source
   pages under `sources/pendant/` and dated `inbox` pointers only; selective
   git commits / `kb-mcp` sync. Canonical `people/`, `projects/`, `devices/`,
   `timeline/` edits happen only in a reviewed synthesis pass. See
   [kb-integration.md](kb-integration.md).

## 5. Related records

- Live tracker and P0–P3 plan: [../GOAL.md](../GOAL.md)
- Detailed requirements: [allrounder-system-requirements-2026-12-19.md](allrounder-system-requirements-2026-12-19.md)
- Evidence index: [evidence/README.md](evidence/README.md)
- Superseded roadmaps/syntheses: [archive/README.md](archive/README.md)
