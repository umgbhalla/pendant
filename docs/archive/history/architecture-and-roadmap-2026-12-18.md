# Architecture, apps, integrations, feature control & OTA design (2026-12-18)

> **Historical (superseded 2026-12-19).** Active concepts are merged into [architecture.md](../../architecture.md), [ux-contract.md](../../ux-contract.md), [hardware-capabilities.md](../../hardware-capabilities.md), [host-vault.md](../../host-vault.md), [kb-integration.md](../../kb-integration.md) and [allrounder-system-requirements-2026-12-19.md](../../allrounder-system-requirements-2026-12-19.md). Statuses/budgets here are dated snapshot values.

Working design document for building on the owned Limitless Pendant. This is a
proposal and idea map, not a claim that every item is implemented. Verified
current state is in `README.md`, `GOAL.md`, and `docs/evidence/`.
See [`swarm-synthesis-2026-12-18.md`](swarm-synthesis-2026-12-18.md) for the
merged 6-agent product thesis, pin corrections, PLP/1 host plan, OTA boot-shim
layout, clean-firmware power plan, and LED A/B result.

## 1. Control boundary — what is already ours

```text
ours, proven ─────────────────────────────────────────────────────────────
  loader (0x0..0x14000, EC-P256 trust root, unchanged)
  app core (own signed Zephyr app, USB CDC shell, recovery trigger)
  net core (own B0N-signed 126 KiB HCI IPC controller, PCD recovery)
  flash map (app/audio/RPU partitions in app slot geometry)
  BLE radio (HCI + app host, stock UUIDs, envelope + audio protobufs)
  nRF7002 (QSPI + system-mode RPU patch + WPA2 STA + DHCPv4 + UDP)
  PDM mic -> Opus CELT -> OPNDOP1 -> flash slots -> HPKE / USB / BLE
  BQ27427 battery gauge (read-only power-monitor build + BLE telemetry)
  CPU load + net heartbeat telemetry over BLE

optional firmware still to build ─────────────────────────────────────────
  RGB LED / button / haptic drivers       persistent settings & feature flags
  IMU lsm6dsm (gestures/activity)         SPI NAND (external 512 MiB storage)
  USB/BLE HID keyboard & remote           in-field OTA staging + apply path
  BLE SMP bonding/encryption              host live UI over USB/BLE/Wi-Fi
  Wi-Fi credential persistence             low-power sleep/System-OFF policy
```

There is no hidden vendor lock left in the normal software path: both cores,
the trust root, boot/recovery and the radio stacks are ours. The remaining
constraints are engineering and physical: no display, USB is device-only (no
USB host), loader updates are intentionally frozen, and the current full app is
nearly at the flash/RAM limit.

## 2. Idea swarm — what we can build

### A. Local-first recorder / pendant core

```text
button / VAD / IMU trigger
  ──▶ recording session state ──▶ PDM -> Opus -> OPNDOP1 -> flash or NAND
                                   ├─▶ LED + haptic feedback
                                   ├─▶ BLE live or batch sync
                                   └─▶ Wi-Fi sync when associated
```

- Button gestures (tap/double/long/hold) + RGB LED status (idle, recording,
  charging, low battery, pairing, recovery).
- VAD/time-bounded sessions with encrypted local storage; optional NAND backend
  for hours/days instead of 5 internal slots.
- Host-side transcription/summarization over the local client; keep audio
  local-first, no cloud requirement.
- Haptic/IMU feedback: tap-to-mark, shake-to-pair, motion-triggered wake.

### B. Interfaces, HID and accessibility

- **USB HID keyboard/remote**: composite CDC shell + HID keyboard, or HID-only
  profile; macro buttons / presentation remote / media keys.
- **BLE HID over GATT**: keyboard/consumer-control peripheral with bonding and
  report map; separate BLE address/profile from the Limitless service.
- **BLE custom telemetry/control GATT**: battery/CPU/status notifications and
  owner commands; optionally standard Battery Service for phones.
- **Host live UI**: laptop/phone companion over USB CDC, BLE GATT or Wi-Fi
  (UDP/HTTP/WebSocket); live battery, CPU load, audio level, temperature,
  command log and recording controls.

### C. Integrations and bridges

```text
Pendant ──BLE GATT──▶ local bridge ──HTTP/WebSocket/MQTT──▶ host apps / UI
   │                    │
   ├─USB CDC shell──────┘ local diagnostics/configuration
   └─Wi-Fi STA/DHCP────▶ local services (no cloud required)
```

- Local HTTP/CoAP/WebSocket control endpoint on the pendant (Wi-Fi STA) or a
  laptop bridge daemon that owns discovery and exposes a stable local API.
- Stock compatibility mode: keep the Limitless GATT service + protobuf audio
  transport while adding our own battery/telemetry/control characteristics.
- Home automation / automation triggers: button/IMU/VAD events over local
  network; avoid cloud dependencies unless explicitly enabled by owner.
- Recording sync integrations: local `.wav`/Opus transcription pipeline,
  filesystem watch folders, local LLM/whisper endpoints.
- Firmware development interface: USB CDC JSON/CBOR command protocol for
  scripts and test harnesses in addition to human shell.

### D. Feature control / device management

```text
owner channel (USB local or authenticated BLE/Wi-Fi)
   │
   ├─ capability bitmask ──▶ feature flags (recording, BLE, Wi-Fi, HID, LEDs)
   ├─ settings store     ──▶ versioned + CRC + schema checks
   ├─ telemetry          ──▶ battery, CPU load, uptime, errors, reset reason
   └─ OTA manager        ──▶ stage signed image ──▶ apply ──▶ verify/boot
```

Proposed model:

- **Capabilities vs features:** immutable build capability bitmask (what the
  firmware supports) + persisted owner feature flags (what is enabled).
- **Storage:** dedicated settings/NVS partition (or external NAND); never
  shared with audio data; CRC + schema version; safe defaults on corruption.
- **Access:** local USB shell trusted; remote BLE/Wi-Fi changes require
  bonding/authentication; every remote command is allowlisted and bounded.
- **Recovery safety:** a button-triggered or "safe mode" boot flag ignores
  optional feature flags if the app fails to boot; loader recovery remains the
  final fallback.
- **Telemetry privacy:** battery/CPU/health are always local; no automatic
  cloud upload.

## 3. OTA design — options with the current fixed loader

The loader is our EC-P256 single-slot MCUboot at `0x0..0x14000` and accepts
signed app images via USB CDC recovery `2FE3:0110`. We intentionally keep the
loader immutable; OTA must work around that boundary.

```text
Option A — current dev/recovery path (safest, proven)
  signed app image ──USB loader recovery 2FE3:0110──▶ app slot ──reset──▶ verify/boot

Option B — RAM-resident single-image apply (simple OTA)
  new signed image ──BLE/Wi-Fi──▶ external NAND stage
       └─ verify signature/hash/version ──▶ reboot ──▶ tiny RAM writer
            └─ erase/write app slot ──▶ verify readback ──▶ reset
  ✗ power loss mid-write can leave no valid app -> USB recovery required

Option C — signed boot shim + dual app slots (recommended for robust OTA)
  loader validates fixed signed shim (small, rarely changes)
       └─ shim verifies signed app in slot A or B (EC-P256 + SHA-256)
            ├─ slot A active ──▶ OTA writes slot B ──▶ verify ──▶ switch
            └─ new slot invalid/crashes ──▶ shim falls back to last good slot
  Requires clean app small enough for two internal slots (or external storage
  strategy) and a recovery path if both slots are damaged.
```

Recommended evolution:

1. Keep **USB loader recovery** as the universally trusted development/restore
   path; every experimental image is signed with our local app key.
2. Build clean modular firmware small enough for robust staged OTA; current
   clean power build is only **261,047 B signed** (31.54% flash), leaving room
   for a boot shim and two app slots if designed now.
3. Add an OTA manifest: image size, version, SHA-256, EC-P256 signature, min
   loader/shim version, rollback counter; verify before writing and after
   readback; never downgrade unless explicitly allowed by owner.
4. Stage over authenticated transport (BLE bonding or Wi-Fi local channel),
   write to inactive slot/NAND, mark boot-pending, let shim confirm after one
   successful boot else fall back.
5. For the near term, use USB loader recovery for all real flashes and reserve
   OTA-over-air for after shim + feature control is hardware-tested.

## 4. Clean modular firmware architecture (recommended base)

Language/base choice: **C on Zephyr/NCS**. It is the most efficient path because
the nRF5340/nRF7002 drivers, BLE HCI IPC controller, Wi-Fi supplicant, Opus and
PSA crypto stacks are already C/Zephyr and verified here. Python/Rust would add
a runtime/glue layer and lose direct access to those drivers; the efficiency win
comes from modular profiles, not changing languages.

Proposed build profiles from one clean source tree:

```text
core (always)        boot, recovery, USB shell, settings, logging, watchdog
power profile        BQ27427 + CPU/net telemetry + BLE BAS/custom GATT
recorder profile     + PDM / Opus / OPNDOP1 / flash or NAND + BLE sync
bridge profile       + stock BLE GATT/protobuf audio + Wi-Fi STA sync
hid profile          + USB HID and/or BLE HID keyboard/remote
full profile         recorder + bridge + power (trim features to fit slot)
```

Near-term clean firmware roadmap:

```text
P0  power monitor build (done offline + hardware logged)
      ├─ low-power settings: no Wi-Fi at boot, slow BLE advertising
      └─ battery/CPU telemetry over BLE + USB shell

P1  hardware UI core
      ├─ RGB LED + button + haptic drivers (verify pins on our board)
      ├─ battery/charging LED policy + low-battery alerts
      └─ safe shutdown/system-off command + wake policy

P2  clean recorder/bridge
      ├─ short-record state machine + LED/button UX
      ├─ flash ring + encrypted segments + USB/BLE sync
      └─ Wi-Fi lazy-start profile (low-power enabled, no boot RPU)

P3  feature control + OTA
      ├─ settings/NVS + capability/feature flags + authenticated remote control
      ├─ live host UI/telemetry daemon
      └─ boot shim + dual-slot/verified OTA design
```

## 5. Heat / power findings feeding the design

The clean BLE-only power-monitor build (no Wi-Fi/RPU auto-start, no audio,
1 s BLE advertising) was flashed and logged over BLE:

```text
on USB charging:   +88–89 mA · 4181–4188 mV · 33.4–33.8 °C · CPU 0.0%
after USB unplug:  0 mA avg · 4101 → 4093 mV over 180 s · 29.75 → 26.95 °C
CPU load:          0–0.1% (max 1 permille) · net heartbeat steady 10 Hz
```

Implications for the full/next firmware:

- Avoid nRF7002 boot power unless Wi-Fi sync is requested:
  `CONFIG_NRF_WIFI_IF_AUTO_START=n`, lazy `net_if_up`/connect, and enable
  `CONFIG_NRF_WIFI_LOW_POWER=y` for active STA sessions.
- Use slow BLE advertising when idle (e.g. 1 s interval) and fast bursts only
  during explicit pairing/diagnostics.
- Add real USB VBUS-aware behavior and a low-power/System-OFF command policy
  before leaving the device on battery long-term.
- Keep a permanent battery/thermal indicator (LED + telemetry) in clean firmware.

## 6. Unlock / exploration backlog

Already proven: app+net cores, loader/trust root, recovery, USB, BLE, Wi-Fi,
PDM/Opus, internal flash store, HPKE, battery gauge, BLE telemetry.

To explore or qualify on hardware next:

| Area | What to build / verify | Notes / caveat |
|---|---|---|
| LED / button / haptic | PWM RGB, button GPIO, haptic pin | Pin candidates from board overlay/docs; verify on our unit before claiming |
| IMU | lsm6dsm I2C identity/read; motion/gesture events | Same I2C bus as gauge; keep read-only initially |
| SPI NAND | ID/read/write/erase in a scratch partition; FTL | 512 MiB physical; do not touch vendor data before backup/plan |
| USB HID | keyboard/remote report descriptor + endpoint | nRF5340 USB is device-only; easiest feature unlock |
| BLE HID | HOGP service + SMP bonding/report map | Needs authenticated bond; separate from stock GATT service |
| Persistent settings | NVS/settings partition + capability/feature flags | Clean app has room; full app needs layout trim |
| OTA | boot shim + dual-slot or staged NAND + verified apply | Design `docs/archive/history/architecture-and-roadmap-2026-12-18.md` §3 |
| Host UI/daemon | local API + live battery/CPU/audio dashboard | Transport over USB CDC/BLE/Wi-Fi; no cloud required |
| Low power | Wi-Fi lazy start, BLE slow adv, System-OFF/wake | Validate with BLE power-monitor telemetry |

## 7. Recommended next decisions

1. **Keep current full app as reference/recovery image**, build clean profiles
   from the power-monitor base.
2. **Verify board UI pins** (RGB/button/haptic/IMU) with a tiny clean hardware
   IO probe before integrating them.
3. **Reserve settings partition and OTA structure in clean layout** before
   growing the clean app beyond ~260 KiB.
4. **Add BLE bonding/authentication** before any remote feature-control or OTA
   command surface; USB local shell stays the trusted development channel.
5. Keep all cloud integrations optional and explicitly owner-enabled; local
   transport remains the default.

## 8. Mega idea cookbook — swarm tracks

Tags: **E** effort (`S` hours, `M` days, `L` week+), **I** impact (`1` nice,
`3` high), **R** risk (`low` / `med` / `high` if unverified). Everything here is
proposed unless marked `(done/proven)`.

### Track 1 — device UX and physical controls

| Idea | E | I | Notes |
|---|---|---|---|
| RGB LED state machine (idle/recording/charging/low batt/error/OTA) | S | 3 | PWM pins need board verify; battery telemetry feed exists |
| Button gesture engine (tap/multi/long/hold + debounce) | S | 3 | Button pin candidate P1.05; test first |
| Haptic feedback patterns (tap confirm, low battery, OTA done) | S | 2 | Verify motor pin/polarity before driving |
| Safe shutdown / System-OFF + wake policy | M | 3 | Use Zephyr poweroff/GPIO wake; don't leave battery draining |
| USB plug/unplug indicators from VBUS/status | S | 2 | Could combine with charging LED state |
| “Find my pendant” blink / ringer | S | 1 | Host command over BLE; LED/haptic only |
| Physical recovery gesture (button hold at boot) | M | 3 | Must not conflict with loader recovery; test carefully |
| Factory-reset UX with confirmation | M | 3 | Wipe configs/audio/bonds only; signed firmware stays |

### Track 2 — recording and audio apps

| Idea | E | I | Notes |
|---|---|---|---|
| VAD/time-bounded session recorder | M | 3 | Reuse PDM/Opus/OPNDOP1; add state machine + LED |
| Continuous ring recorder with external NAND storage | L | 3 | Needs NAND driver/FTL; internal slots are tiny |
| Tap-to-mark / star moments via button/IMU | S | 3 | Marker chunk/API; host UI treats as bookmark |
| Local transcription/summarization pipeline on laptop | M | 3 | Use Opus/flash sync + whisper/LLM local; no cloud |
| Live audio level/meter over BLE/Wi-Fi | S | 2 | CPU/telemetry build already streams status |
| Audio prompts/chimes via haptic or codec? | L | 2 | Hardware speaker path unverified; not needed |
| Multi-channel/directional experiments (stock beamformer) | L | 2 | Needs vendor codec/beamformer RE or custom DSP |
| Recording authentication / recipient-key enroll UX | M | 3 | HPKE sealing exists; need key enrollment flow |

### Track 3 — HID, controls and accessibility

| Idea | E | I | Notes |
|---|---|---|---|
| USB HID keyboard composite (CDC + HID) | M | 3 | nRF5340 USB device-only; straightforward Zephyr HID |
| USB media/presentation remote | S | 2 | Consumer report descriptor; no bonding |
| BLE HID keyboard/mouse | L | 3 | Needs SMP bonding + HID report map + host tests |
| BLE remote shutter / macro button | M | 2 | HOGP consumer control; secure bond first |
| Macro scripts triggered by button/IMU/BLE | M | 2 | Command engine + safety allowlist |
| Accessibility switch / voice-activated macro bridge | M | 2 | Host UI integration; keep local |

### Track 4 — integrations, bridges and local services

| Idea | E | I | Notes |
|---|---|---|---|
| Live local host UI (battery/CPU/audio/controls) | M | 3 | BLE telemetry base already works; add WebSocket/UI |
| Local bridge daemon API (HTTP + WebSocket) | M | 3 | USB CDC or BLE transport; stable device discovery |
| Stock Limitless GATT compatibility mode | M | 3 | Keep `632de001/2/3` + protobufs; add telemetry chars |
| Local filesystem sync (watch folder / auto export) | S | 3 | Decode FlashPage/Opus to WAV/Opus locally |
| MQTT / Home Assistant integration | M | 2 | Local broker only; button/power/audio events |
| Local network control endpoint on pendant (Wi-Fi STA) | L | 2 | Needs HTTP/WebSocket/TCP stack budget + auth |
| USB CDC scripting/JSON API | S | 2 | Easier than shell parsing; useful for CI/tests |
| WebSerial/BLE Web UI | M | 2 | Browser connects directly over Web Bluetooth/Serial |
| Webhook/automation triggers (recording saved, button) | S | 1 | Host bridge, opt-in local only |

### Track 5 — power, health, telemetry and security

| Idea | E | I | Notes |
|---|---|---|---|
| BLE battery/CPU/thermal logger (done) | S | 3 | Already hardware verified in power-monitor firmware |
| Battery history ring in RAM/settings + charge cycles | M | 2 | Add long-term logging + host chart |
| Reset reason / fault journal in flash | M | 3 | Zephyr hwinfo + persistent ring; great for field debug |
| Low-battery auto-save + shutdown policy | M | 3 | Combine gauge thresholds + recording state |
| Wi-Fi lazy start + low-power STA profile | S | 3 | Biggest heat fix: no RPU boot power, low-power on |
| BLE slow idle advertising + fast pairing burst | S | 2 | Already 1 s in power build; port to full/clean |
| BLE SMP pairing/bonding/auth for control+OTA | M | 3 | Passkey/Just Works policy; host cache hygiene |
| Signed settings/feature control + audit log | M | 3 | Owner controls via USB/BLE; rollback-safe defaults |
| Wi-Fi credential provisioning/persistence | M | 2 | Separate settings blob; never log plaintext secrets |

### Track 6 — OTA, boot and firmware engineering

| Idea | E | I | Notes |
|---|---|---|---|
| OTA manifest + signed image verification helper | S | 2 | Version/hash/signature/min-version/rollback |
| Boot shim + dual internal slots for clean app | L | 3 | Loader stays untouched; shim verifies app slot A/B |
| External NAND image staging (over BLE/Wi-Fi) | L | 3 | Chunked staging + CRC/signature; NAND driver needed |
| RAM-resident apply stub (emergency/simple path) | M | 2 | Risk on power loss; USB recovery fallback required |
| Feature flag / capability schema + safe mode | M | 3 | Persist versioned flags; corrupt → defaults |
| Build-profile matrix (`power/recorder/bridge/hid/full`) | S | 3 | Clean modular source tree; avoid 99% monolith |
| Telemetry-gated CI hardware tests | M | 2 | Use USB shell + BLE logger for automated checks |
| Reproducible build manifest + hashes in logs | S | 2 | Already documenting images; formalize manifest |

### Track 7 — fun / experiment lab

| Idea | E | I | Notes |
|---|---|---|---|
| Gesture-controlled presentation remote (IMU + BLE HID) | M | 2 | Tilt/tap mapping; needs IMU + BLE HID |
| Sound-level reactive LED toy | S | 1 | PDM/CPU load + LED PWM; fun demo |
| “Pendant as co-processor” (BLE sensor node / ML data source) | M | 2 | Stream audio/IMU/button events to host |
| BLE proximity/beacon mode | S | 1 | Trade battery life; explicit mode only |
| On-device crypto experiments (PSA suites) | M | 1 | Already have HPKE; low priority |
| Multi-device local mesh? | L | 1 | Not needed; limit to host-centric bridge |

### Top picks for next build (high impact, low regret)

1. **LED + button + haptic clean drivers** — makes the device feel like a product.
2. **Low-power Wi-Fi lazy profile + slow BLE advertising** — directly fixes heat.
3. **BLE bonding/auth + settings/feature flags** — unlocks safe control and OTA.
4. **Host live UI/daemon over BLE/USB** — turns telemetry into usable dashboard.
5. **Dual-slot boot shim + OTA design** — future-proof clean app before it grows.
6. **USB HID keyboard/remote profile** — simple high-delight capability.
7. **External NAND storage bring-up** — unlocks real long-duration recording.
8. **Recipient-key enrollment UX + local transcription** — completes local-first privacy story.

## 9. Protocol / service sketch (proposed)

```text
BLE GATT (per build/profile)
  stock Limitless service 632de001/2/3     compatibility audio + commands
  Battery Service 0x180F / 0x2A19          standard battery level/notify (done in power build)
  Telemetry 632de010/632de011              32-B battery/CPU/net packet (done in power build)
  Control   632de012/632de013 (proposed)   allowlisted commands, auth required
  OTA       632de014/632de015 (proposed)   manifest/chunk/status, bonded only

USB CDC shell / JSON protocol (local trusted)
  status · battery · telemetry · config get/set · feature list/enable
  record start/stop · sync export · ota stage/apply · recovery
```

Suggested control request/response shape (versioned CBOR/JSON): `{op, id,
args, crc}`; responses echo `id`, `{ok, error, data}`; bounds on all lengths;
remote write ops require authenticated session; diagnostics are read-only or
bounded; never expose raw flash erase or arbitrary memory writes over radio.

## 10. Settings / feature-flag schema (proposed)

```text
magic/version | schema_rev | capabilities_mask | feature_flags |
wifi_policy | ble_policy | led_policy | audio_policy | ota_policy | crc32
```

- Capabilities = compile-time build supports (recording, BLE, Wi-Fi, HID,
  telemetry, OTA, LED, IMU, NAND).
- Feature flags = runtime owner selection within capabilities.
- Store in dedicated NVS/settings partition; write only when idle; CRC+schema
  check; corruption → safe defaults + log; optional dual-copy.
- Safe-mode boot: if app crashes/reset loop or button held, skip optional
  features and stay in USB/BLE recovery/telemetry mode.
- OTA feature flags can be updated independently once authenticated control is
  in place, without reflashing the whole app.

## 11. Danger zones / guardrails

- Keep loader recovery path and signed-image verification untouched; test new
  OTA code only with a known-good USB recovery fallback ready.
- Never write gauge configuration/seal writes without explicit intent; battery
  telemetry currently is read-only.
- Never drive unverified LED/button/haptic/IMU pins from guesses; check board
  schematic/DTS/stock behavior first.
- Keep Wi-Fi off at boot in clean profiles; if STA is active, enable low power
  and power/keepalive policy; measure with BLE telemetry.
- If experimenting with NAND, reserve a scratch range and back up any needed
  vendor data first; avoid touching unknown partitions.
- Keep all control/OTA radio writes authenticated (SMP bonding or encrypted
  local channel); local USB shell remains the privileged interface.
