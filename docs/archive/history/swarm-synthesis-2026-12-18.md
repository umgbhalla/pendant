# Swarm synthesis — product, hardware UX, host/UI, clean firmware, OTA, ideas (2026-12-18)

> **Historical (superseded 2026-12-19).** Product/UX/hardware syntheses are merged into [architecture.md](../../architecture.md), [ux-contract.md](../../ux-contract.md), [hardware-capabilities.md](../../hardware-capabilities.md), [host-vault.md](../../host-vault.md), [kb-integration.md](../../kb-integration.md) and the [requirements backlog](../../allrounder-system-requirements-2026-12-19.md). Some proposed statuses are stale; current state is [GOAL.md](../../../GOAL.md).

Read-only design swarm output merged on the main session. Every item is
**proposed** unless marked **verified**; nothing here claims hardware validation
beyond links in `docs/evidence/`.

## 1. Consensus shape

```text
original purpose: frictionless wearable memory pendant
  capture (button/VAD/IMU) ──▶ encrypted local audio store ──▶ recall/local AI
         │                              │
         ├─ LED / haptic / gesture      ├─ local bridge daemon + UI
         └─ battery/thermal policy      └─ optional BLE / Wi-Fi sync

build strategy
  full pendant app (99.66% flash)  = reference/recovery image, frozen
  clean C/Zephyr profiles           = power ✓ → recorder → bridge → hid → full
  host layer first (pendantd/UI)    = works with current firmware via USB/BLE
  fixed loader                      = USB recovery final fallback; OTA via shim/staging design
```

- C/Zephyr/NCS remains the efficient base (drivers/radio/Opus/PSA already
  verified); the efficiency win is **profiles + tracking clean source**, not a
  language rewrite.
- Host-side intelligence (sync/dedupe/Opus→Ogg/WAV/local transcription/UI) is
  the fastest low-risk product path; on-device Whisper/LLM is rejected for this
  MCU (512 KiB RAM, no NPU, full app at 99.55% RAM).
- Local-only by default; cloud/remote optional and explicit only.

## 2. Critical corrections from the swarm

| Finding | Impact | Action |
|---|---|---|
| **Pin conflicts in older docs** — use board DTS/RePendant as truth | avoid damaging/flashing wrong pins | verified board map: button `P1.05` active-low; RGB red `P0.26`/PWM0 CH0, green `P0.27`/CH1, blue `P0.25`/CH2; I2C1 SDA `P1.06`/SCL `P1.14`; PDM `P0.04/P0.05`, enable `P1.01`. `P0.25` is **blue LED**, not haptic; haptic presence/pin unverified; guessed IMU IRQ/enable pins conflict with NAND CS lines — do not drive guessed pins |
| **Loader button-wake conflict** | button wake from true System-OFF likely enters loader USB recovery | our loader has `BOOT_SERIAL_ENTRANCE_GPIO=y` and active-low button detect; use System-ON standby / VBUS wake first; changing button-wake policy requires explicit loader decision |
| **Full app cannot take new features** | 2,790 B flash / 2,016 B RAM free; clean build 31.5% flash / 38.5% RAM (incl. net staging) | add product features only to clean profiles; keep full app as reference/recovery |
| **Unconditional `usb_enable()`** | USB stays enabled on battery in both current apps | add VBUS-aware policy; verify `nrf_power_usbregstatus_vbusdet_get`/USBREG before use; fallback to gauge charge state; test `usb_disable()` power effect |
| **Lazy Wi-Fi needs `net_if_up()`** | `NRF_WIFI_IF_AUTO_START=n` alone makes connect/scan return `-ENETDOWN` | bridge profile: explicit `net_if_up` before connect/scan, `net_if_down` after release; enable `NRF_WIFI_LOW_POWER=y`, disable beamforming for low activity; measure A/B before claiming savings |
| **BLE/GATT cache stale across builds** | CoreBluetooth served old `632de001` services on same address | per-profile fixed address or bonded service-changed; current power builds: `…:57` telemetry, `…:58` BLE LED control |
| **BLE address buffer truncation** | `char ble_addr_str[18]` warning from `bt_addr_le_to_str` | size with `BT_ADDR_LE_STR_LEN` |
| **Host-side limits** | full app lacks DeviceInfo/DeviceStatus/ResponseData/encryption/RealTimeAudioAck; HPKE kind=2 skipped by stock paths; live jobs bounded 1 s; stock official-app compatibility unverified | build `pendantd` dual-protocol adapter (stock protobuf + PLP/1 CBOR); default no delete; surface unsupported fields truthfully |
| **NAND reality** | 4 dies, some error at stock boot; no NAND driver/FTL in our clean app; backups not done in new firmware | read-only ID map + raw backup before any scratch write; never touch vendor areas; keep internal slots fallback |
| **Hardcoded local paths in build files** | hurts reproducibility/portability | move keys/net-image paths to CMake cache/env as part of tracked clean tree |

## 3. Product thesis — open local-first memory pendant

**Thesis:** the enduring idea is a **one-press memory reflex** — a private, owner-operated loop: *tap/ambient capture → sealed before flash → local sync → local recall*. Pendant = durable, visible capture appliance; local companion = the brain that syncs, transcribes, indexes, and recalls. No network by default; no silent listening; no silent data loss.

- Preserve: one-button/no-screen reflex (tap = mark/star, hold = stop/pause), ambient capture as opt-in mode, sync + later recall/search/summarize, LED-primary feedback with haptic only if hardware verified.
- Fix: cloud dependency/vendor shutdown, weak default privacy, silent storage loss, thermal/energy debt, ambiguous recording states.
- Three pillars: **Remember without friction** · **Own the memory** · **Extend responsibly**.
- Product promise: *“If the pendant says it saved it, you can get it back—and only you can read it.”* Not “records everything forever.”
- North-star metric: **useful recalls/week**; guardrails **0 unrecovered committed segments** and **0 default cloud egress**.

### Interaction model (proposed)

```text
IDLE ──tap──▶ MOMENT_REC ──hold (>=1.5 s)──▶ IDLE
  ▲               │ tap = STAR (durable marker, double green/white flash)
  │ hold (if paused)
PAUSED ◀──hold── AMBIENT_ARMED (opt-in, slow dim blue breathing, always visible)
  │                    │
  └──── companion ─────┘
overlays: CHARGING · SYNCING · LOW_BATTERY/STORAGE_WARN · FAULT · RECOVERY
```

- Moment = explicit default capture; Ambient = opt-in, visibly indicated, one hold to pause; no covert/hidden mode ever.
- Star writes a durable marker record immediately (session, timestamp, nearest 20 ms frame, seq, CRC), survives reboot, never pauses/truncates recording.
- Failures are visible: storage full/mic fault/low battery/fault -> LED pattern + companion event; no optimistic “recording” state.
- Boot-time button hold stays reserved for loader recovery; power-off/reset/factory gestures stay companion/USB operations until wake/loader policy is verified.

### MVP ladder (product agent recommendation)

| Phase | Scope | Exit gates (proposed) |
|---|---|---|
| **P0 Truth & gates** | Pin/LED/button verification + classify haptic/IMU; **NAND scratch gate** (≥8 h 24 kbit/s sealed capacity, power-cut tests); streaming capture + seal-before-commit bench; external energy/thermal baseline; freeze full app / branch clean power | pins verified on unit; NAND power-cut safe with zero loss; ≥60 min capture 0 overruns; clean profile ≥20% flash/RAM headroom; meter baseline |
| **P1 Private Moment Loop (MVP)** | Explicit Moment (tap start/star, hold save), LED UX, seal-before-commit storage, durable stars, owner key enrollment via USB, bonded/authenticated BLE sync + USB fallback, time anchor, companion vault + local STT + search + star timeline/export, fault journal | 7-day pilot: 0 lost committed segments, 100% sync/decrypt/offline restore, 0 plaintext committed, 0 default egress, tap ack p95 ≤150 ms, top-3 recall ≥90% |
| **P2 Ambient daily driver** | Opt-in Ambient VAD + pre-roll + visible armed/paused UX, multi-day ring/retention/release pricing, low-power sleep/System-OFF if qualified, slow BLE adv + charger-aware sync, lazy low-power Wi-Fi bulk sync + persisted creds/auth, secure pairing/remote allowlist, low-battery auto-save | 2-week ambient pilot: 0 lost committed segments/missed stars, unsynced-full visibly stops, 8 h catch-up ≤15 min over verified path, auth negative tests, battery/thermal targets met |
| **P3 Extend responsibly** | Signed shim + dual-slot/staged OTA/rollback, settings/feature flags/safe mode, stock-compat adapter, optional MCP/automation/accessibility extensions, reproducible builds | 20 power-loss OTA tests 100% recover or loader recovery; rollback/downgrade tests; flag corruption safe; extensions disabled/default; zero impact on product profile |

**Key product gaps called out:** current full app captures ~10 s total (5 × 2 s segments) and is 99.66% flash; HPKE shell seal leaves plaintext source and has no enrollment; no continuous capture FSM/VAD; no NAND driver; no button/LED/haptic truth; no authenticated BLE/sync; no persistent RTC/time anchor; no companion integration. **NAND is a P0 gate** for Ambient; otherwise scope is short Moment clips only. **Seal before persistent commit** — plaintext never committed; use per-session key wrapped to owner if per-segment HPKE is too costly. **Product protocol is ours; stock compatibility is an adapter** (do not inherit cumulative delete / open GATT assumptions). Wi-Fi off by default/lazy on charger sync; freeze full app; LED primary, haptic optional; loader recovery inviolable.

## 4. Host bridge / UI protocol candidate (PLP/1)

```text
UI / CLI / HA ──HTTP REST + WebSocket/SSE──▶ pendantd (localhost:8787, token)
                                               ├─ transports: USB CDC · BLE GATT · Wi-Fi UDP
                                               ├─ codecs: stock protobuf ↔ canonical events ↔ PLP/1 CBOR
                                               ├─ sync pipeline: raw spool → dedupe/validate → SQLite → Ogg/WAV
                                               ├─ local STT / MQTT / HA discovery (opt-in)
                                               └─ policy/auth: T0 public · T1 bonded/local user · T2 owner/admin
```

- Proposed PLP/1 frame: `magic "PL" | ver | type | flags | channel | seq | len | CBOR payload | optional CRC32`; fragmentation bit `MORE`; commands/replies share `seq`; destructive non-idempotent ops never auto-retried.
- Keep verified 32-byte telemetry packet byte-compatible; v2 appends optional 8 bytes (`usb_vbus`, `power_state`, `adv_mode`, `wifi_state`, `reset_cause`, `errors`), version=2.
- Proposed GATT allocation: existing `632de001/2/3` stock compatibility; `0x180F/0x2A19` BAS; `632de010/632de011` telemetry (verified); `632de012` control service with write/notify chars (bonded); future `632de018..` OTA service. Need per-profile address or service-changed handling.
- Host daemon Python asyncio first (reuse `PendantShell`, bleak, protobuf, limitful/libopus); local SQLite WAL + filesystem; secrets in OS keyring/0600; no CDN/cloud assets.
- Stock compatibility fixes: reply `SetCurrentTimeResponse`, implement `GetDeviceInfo`/`GetDeviceStatus`/`ResponseData` request-id echo, apply wall-clock offset, explicit `compat-open` vs `stock-bonded` modes; test official app separately.
- Security tiers: T0 public discovery/BAS; T1 paired/local telemetry/control; T2 owner config/Wi-Fi/delete/OTA; T3 USB loader recovery. Never expose raw shell/devmem/erase over radio.
- Wi-Fi: provision write-only over USB; lazy start + low-power; either authenticated session (HKDF+AES-GCM/HMAC) or outbound-only pinned daemon endpoint if crypto budget insufficient; AP isolation fallback to USB/BLE.

## 5. Clean firmware architecture + low-power plan

Proposed module boundaries: `core/boot`, `core/net_core`, `power/battery`, `power/vbus`, `power/policy`, `ble/telemetry`, `ble/adv`, `wifi/mgr`, `storage/settings`, `ui/led`, `ui/button`, `ui/haptic` (blocked), `ota/manager`, `diag/shell`, `diag/telemetry`. Move clean source from gitignored `build/power-fw/src` into tracked `firmware/` with `profiles/<name>.conf` and size/config CI gates.

Profiles: **power** (core+battery+BLE telemetry+policy+LED; no Wi-Fi/audio), **recorder** (PDM/Opus/store/BLE sync), **bridge** (stock GATT/protobuf+lazy low-power Wi-Fi), **hid** (USB/BLE HID), **full** (trimmed reference). Proposed budgets: power ≤300 KiB flash / ≤64 KiB steady RAM (+128 KiB PCD staging if net recovery included); recorder ≤450/240; bridge ≤600/330; hid ≤320/80.

Power policy: `ACTIVE` → `IDLE` (battery only, no BLE conn; slow 1 s adv; Wi-Fi off; USB off; battery poll 10 s) → `CHARGING` (LED green, radios off/slow) → `LOW_BATT` (warn/inhibit radio/flash) → explicit `SLEEP/System-OFF` first via VBUS wake; System-ON standby before true System-OFF. Note tickless+WFI already give ~0% CPU; biggest power wins are charging behavior, nRF7002 lazy/low-power STA, slow BLE adv, USB/VBUS policy.

BLE adv policy: `SLOW` 1600–1760 (verified current power build); `FAST` 30–60 ms bounded burst (30 s max then revert); `OFF` when connected/sleep. Request low-power connection params `80..160` interval, latency 4, supervision 400 on connect. Fix address buffer length.

Lazy Wi-Fi code sketch for bridge profile:

```c
struct net_if *iface = net_if_get_first_wifi();
if (net_if_up(iface) != 0) return -EIO;           /* boots RPU, loads patch, PS */
/* connect/scan only after admin-up; on timeout/release: */
net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
net_if_down(iface);                               /* stop path → rpu_disable/QSPI deinit */
```

Config: `NRF_WIFI_IF_AUTO_START=n`, `NRF_WIFI_LOW_POWER=y`, `NRF70_QSPI_LOW_POWER=y`, `NRF_WIFI_BEAMFORMING=n`, keep WPA2-only trims. Never start Wi-Fi at boot in power/bridge until requested; measure A/B with telemetry.

VBUS/USB: remove unconditional `usb_enable(NULL)`; poll VBUS (candidate `nrf_power_usbregstatus_vbusdet_get` — verify on hardware while USB off); enable on attach; attempt `usb_disable()` on removal and verify PHY/clock current reduction; gate shell prints when no USB, or keep CDC console minimal. Use battery `charging` as fallback only (false when charging full).

Settings/NVS + feature flags: versioned schema `magic "PNDS" | version | schema_rev | capabilities_mask | feature_flags | policy bytes | crc32`; 16 KiB settings partition proposed (`0xDE000..0xE2000` by shrinking audio to 3 slots) or carve clean slot; capabilities compile-time, flags runtime masked; corruption → safe defaults; safe mode skips optional features. Do not switch layout until shim/OTA verified.

Flash layout options (proposed): current single-slot layout is verified; dual-slot/shim option preserves loader at `0x14000`: shim 32 KiB `0x14000..0x1C000`; app A/B `0x1C000..0x78000` and `0x78000..0xD4000` (368 KiB each; fits power profile, not full/bridge); settings 16 KiB; audio 40 KiB; RPU patch 96 KiB; scratch 24 KiB. External NAND staging needed for bridge/full OTA.

## 6. OTA / boot shim design

**Recommendation: Option C — small signed boot shim + two internal app slots**, clean modular profiles only; keep full app on legacy USB loader recovery; keep loader immutable and USB recovery `2FE3:0110` as final fallback. **[P]**

Why not RAM-writer (Option B: power-loss can orphan app and lose rollback) or NAND staging boot (Option D: NAND is non-XIP, two dies already fail on unit, no owned FTL; use only later as app-level cache). **[V/P]**

Proposed numeric layout (preserves loader and existing audio/RPU regions): **[P]**

```text
0x00000..0x13FFF  loader             80 KiB   immutable trust root [V]
0x14000..0x23FFF  boot image region  64 KiB   shim <=32 KiB or recovery installer <=64 KiB
0x24000..0x77FFF  app slot A        336 KiB   max signed app 332 KiB (0x53000); 4 KiB manifest tail
0x78000..0xCBFFF  app slot B        336 KiB   max signed app 332 KiB; 4 KiB manifest tail
0xCC000..0xD3FFF  settings/NVS       32 KiB   owner config/credentials; never parsed by shim
0xD4000..0xD7FFF  boot metadata      16 KiB   two 4 KiB state banks + request/confirm sector + reserved
0xD8000..0xD9FFF  journal             8 KiB   app-only event log
0xDA000..0xDDFFF  spare              16 KiB   future layout
0xDE000..0xE7FFF  audio store        40 KiB   existing 5 x 8 KiB OPNDOP1 slots [V]
0xE8000..0xFFFFF  nRF70 RPU patch    96 KiB   existing patch partition [V]
```

- Current power build **261,047 B signed** fits app slot with ~79 KiB headroom; full app **824,588 B does not fit** dual layout (stays legacy USB recovery image). **[V size / P policy]**
- Chain: **loader (`K_load`) validates shim** → shim validates slot A/B manifest (`K_app`) + SHA-256 + target/load address/version; embeds K_app public key; key rotation via USB shim update. Shim is tiny MCUboot-signed image at `0x14000` with **no USB/BLE/network/threads/recursion**, sets GPREGRET boot-mode on entry + watchdog, clears only before jumping, locks its flash via fprotect. **[P]**
- Boot state: two alternating 4 KiB banks with magic/version/state/sequence/slot/attempts/security floor/reject mask/CRC; app writes a separate request/confirm sector only, shim owns state. States: `NORMAL` (active/last-good) → `TRIAL` (max 3 attempts) → `CONFIRM` (promote floor/last-good) / rejection falls back last-good; no valid slot leaves boot-mode → loader USB recovery. **[P]**
- Manifest v1 (192 B in last 4 KiB sector): magic `PNM1`, format ver, total size, flags, target slot A/B, key id, image version, security version (rollback counter), image size, image offset `0x200`, load addr `slot_base+0x200`, min shim version, min loader ABI 1, required caps, build id, created unix, `image_sha256`, reserved, ECDSA P-256 SHA-256 signature over 0..0x7F. **[P]**
- Migration: loader recovery uploads small signed installer (≤64 KiB) → installs signed A/B + manifests → re-upload shim via loader recovery → trial/confirm; recovery path: both slots invalid → loader recovery; installer repairs; legacy full app restores single-slot layout. Hardware tests required for loader progressive-erase behavior (erases only uploaded image sectors) and fprotect/WDT/boot-mode. **[V source/config for erase; P hardware test]**
- Feature control: compile-time capabilities bitmask + owner feature flags + policy; separate 32 KiB NVS, dual alternating config records with generation+CRC; proposed 64 B config blob (`magic "PCFG"`, schema, generation, feature_flags, wifi/ble/power/audio/ota/led policies, telemetry interval, auto-off, CRC); defaults safe; safe mode from trial rollback/crash loop masks optional features but keeps USB/BLE diagnostics/recovery; shim never parses settings. **[P]**
- Authenticated control: `K_owner` (host) + `K_dev` (device identity generated on first boot, pinned over USB); enrollment/changes only over physical USB; all BLE/Wi-Fi control/OTA rejected until funded. Session handshake uses verified primitives: P-256 ECDH + HKDF-SHA256 + directional AES-256-GCM keys bound to transcript, owner/device signatures, per-direction seq/anti-replay, bounded frames/timeouts. USB shell stays privileged dev interface in current builds; remote transport starts with authenticated UDP (TCP/HTTP/TLS unverified). **[P]**
- OTA flow: host queries info/caps; `OTA_BEGIN` manifest validation (signature, target inactive slot, load addr, size, min shim, security > floor, caps, battery); erase target manifest sector first; stream chunks with SHA-256; `OTA_END` readback/hash/header check, write manifest last; `OTA_APPLY` writes trial request + reset; app health-checks + confirm request; shim promotes; remote downgrade rejected; remote OTA off by default. **[P]**
- Threat model: unauthenticated BLE/Wi-Fi commands rejected; malicious image/wrong slot/copied A→B rejected by signed manifest + target/load/hash; replay/downgrade by monotonic security counter+floor+session seq; power loss safe by inactive-slot writes/manifest-last/dual-bank state/trial fallback; both slots invalid → loader USB recovery; settings corruption → defaults; SWD/APPROTECT remains open on our unit [V]; no NAND in boot path. **[P]**
- Milestones: M0 freeze schemas/tests; M1 host manifest tooling + offline shim simulator/fuzzer; M2 shim/installer/A-B power builds hardware bench; M3 USB OTA + rollback + power-cut matrix; M4 settings/NVS + feature flags + safe mode; M5 authenticated control USB→BLE→Wi-Fi UDP; M6 optional NAND staging. Gates require hardware evidence before enabling radio OTA by default. **[P]**
- Open items: hardware-test loader progressive erase with ≤64 KiB image; fprotect shim region; button loader-entry; imgtool security counter TLV confirm; shim ECDSA+SHA-256 boot latency; session protocol review; decide field USB shell trust policy. **[P]**

## 6a. LED power A/B result (controlled on battery)

**New firmware iteration:** power-monitor build with RGB PWM driver (`led.c`, shell `led [r g b|off]`), BLE LED control characteristic `632de012`, fixed address `…:58`; raw **264,792 B / signed 264,943 B**, FLASH **32.01%**, RAM **38.57%**, imgtool verify OK `2df82f10…779b`; flashed and tested.

Controlled one-capture A/B over BLE (`build/power-fw/battery-log-led-ab-2026-12-18.csv`, 69 samples; script waits for `charging=0`):

```text
phase  duration  voltage        slope        temperature      CPU max
off1   44.1 s    4209 → 4204 mV  -6.8 mV/min  27.65 → 26.75 C  0.1%
green  56.2 s    4204 → 4200 mV  -4.3 mV/min  26.75 → 26.15 C  0.1%
off2   28.1 s    4200 → 4200 mV   0.0 mV/min  26.15 → 26.15 C  0.1%
```

**Result:** full green (0/255/0) shows **no measurable battery slope increase** beyond noise; earlier `-30 mV / 74 s` was post-charge surface-charge relaxation. BLE control write verified (`LED set (0,0,0) → (0,255,0) → (0,0,0)`). Device remains healthy: gauge valid, charging=0, errors=0, net 10 Hz.

## 7. Hardware UX roadmap (from UX agent)

Top order: P0 pin-verification/read-only probe (`hwprobe`: button read, USBREGSTATUS, IMU WHO_AM_I read-only at 0x6A, NAND read-only ID, low-brightness LED check); P1 LED state machine + charging/low-battery policy, button gesture engine (reuse RePendant `button_gesture.h` bounded decoder; single tap recording, 5 taps pairing window, long reserved), settings/flags; P1 safe standby/shutdown; P2 BLE SMP bonding/auth + remote allowlist, USB HID composite profile, IMU accel-only, host dashboard; P3 NAND backup/scratch + long-recording, BLE HID, haptic (blocked until hardware presence/pin proven).

Pin-verification notes:
- LED: single-channel low-level tests (`led 8 0 0`, `0 8 0`, `0 0 8`) verify color order/polarity; current `build/power-fw/src/src/led.c` WIP raw PWM + `led` shell + BLE write `632de012` (just added); add mutex/single-writer policy later.
- Button: input-only first; debounce 50 ms; tap quiet 600 ms; 5-tap pairing 3.5 s; long threshold proposed; held-at-boot suppress gestures; test loader recovery interaction.
- Haptic: **blocked**, P0.25 is blue LED; no verified motor/pin; do not drive guessed pins.
- IMU: shared I2C1 with BQ; WHO_AM_I read-only then accel-only; no guessed IRQ/enable pins (conflict with NAND CS).
- NAND: read-only ID map each CS first; raw backup; scratch range only; 512 MiB physical, some dies fail; Dhara/FTL later.
- USB HID: separate `hid` profile, legacy USB stack `CONFIG_USB_DEVICE_STACK=y`, composite CDC+HID; armed only when USB attached/enabled; clear modifiers on disconnect.
- BLE HID: blocked on SMP bonding; secure pairing flow; no Just Works; disconnect idle.

## 8. Wildcard idea swarm — top bets, quick wins, rejects

**Top bold bets:** wireless PTT dictation / voice superkey (host virtual mic from USB live Opus; continuous BLE later); local meeting/lifelog memory (host WhisperX/pyannote + local embeddings search); tamper-evident evidence recorder (HPKE + hash-chain + signed manifest + host verifier); tap-to-approve local security key (SMP + EC-P256 challenge + button, not FIDO2 claim); live captioning badge (HoH); voice-macro local agent (local STT + allowlisted HA/desktop action); multi-pendant acoustic array (lab/demo only); always-listening low-power VAD/KWS node; personal BLE tracker detector (local lab/awareness only); signed dual-slot shim + staged OTA canary.

**Quick wins (host-first, low regret):** `pendantctl` USB JSON-RPC + TUI dashboard; virtual microphone bridge MVP (virtual sink + host decode); voice memo → WAV/Ogg + Markdown local transcript; MQTT/Home Assistant telemetry bridge via clean power build; explicit low-power clean-profile baseline/regression.

**Rejected / parked:** on-device Whisper/LLM; 24/7 internal-flash recording; covert/hidden LED recording; fall/medical/sleep-apnea claims; Wi-Fi monitor/deauth tool; FIDO2/password-vault claim; pendant-to-pendant mesh/walkie-talkie (no speaker); unauthenticated UDP/shell control; always-on cloud ambient lifelog; BLE tracker detector as safety guarantee; voiceprint unlock; loader replacement; distributed mic array as shipping product.

## 9. Immediate execution backlog (merged)

| Pri | Action | Source | Status |
|---|---|---|---|
| DONE | LED A/B measurement (off → green 255 → off) with BLE control build (`…:58`, 264,943 B signed) | main session | **done: no measurable LED slope change; earlier drop was relaxation** |
| P0 | Freeze full app; product branch from clean power profile; verify button/RGB/IMU/NAND read-only probe + pin truth (haptic blocked) | product/UX | proposed |
| P0 | Tracked clean `firmware/` tree + Kconfig profiles + CI size/config gates; move host logger to tracked `tools/`; remove hardcoded local paths | clean-fw | proposed |
| P0 | VBUS-aware USB policy (remove unconditional `usb_enable`), BLE slow/fast adv + low-power conn params + address buffer fix, telemetry v2 prefix-compatible, adaptive battery poll | clean-fw | proposed |
| P0 | NAND scratch gate: backup/plan, own ring/FTL, ≥8 h sealed capacity, power-cut tests, external energy/thermal baseline | product/UX | proposed |
| P1 | Private Moment Loop MVP: capture FSM + durable star markers + seal-before-commit + owner key enrollment + authenticated BLE sync + local companion vault/STT/search/export; LED UX policy | product/host/clean-fw | proposed |
| P1 | Settings/NVS + capability/feature flags + safe mode; BLE SMP bonding/auth + allowlisted control; lazy low-power Wi-Fi bridge profile with `net_if_up/down` | clean-fw/OTA | proposed |
| DONE | Host quick wins: `pendantctl` USB JSON-RPC + TUI/live dashboard; virtual mic bridge (`tools/audio/pendant_mic.py`); voice memo→Ogg/WAV+Markdown local transcript (`tools/audio/memo_export.py`); MQTT/HA telemetry bridge; low-power regression gate; `vendor/limitful` fork submodule | host/wildcard | **done, hardware/host-tested; see `docs/evidence/host-quickwins-2026-12-18.md`** |
| P2 | Ambient VAD + pre-roll, multi-day ring/retention, low-power sleep/System-OFF/wake, USB HID profile, IMU low-rate, local transcription/MQTT/HA glue | product/UX/wildcard/host | proposed |
| P3 | Boot shim + dual-slot OTA + rollback/power-cut drills; BLE HID; haptic (if hardware verified); NAND long-recording backend; stock-compat adapter; optional extensions | OTA/UX/product | design only |

## 10. Recommendations vs open decisions

**Swarm consensus recommendations to lock now:** freeze full app as reference/recovery image; build product from clean BLE/power base; product protocol ours / stock compatibility last; NAND is a P0 gate before claiming Ambient/multi-day memory; Ambient opt-in + continuously visible + hold-to-pause; encrypt before commit and own the key; LED primary/haptic optional; loader recovery inviolable; no radio OTA until shim/dual-slot + drills pass.

**Open decisions for owner:**
- System-OFF default auto-idle allowed? Button wake requires loader-wake policy decision (else VBUS wake / System-ON standby).
- Product flash layout: shrink audio slots 5 (40 KiB) → 3 (24 KiB) for settings, or adopt clean dual-slot layout (`slot A/B 332 KiB max + 32 KiB NVS + 16 KiB boot metadata`) after backup/hardware checks?
- Priority: Private Moment Loop MVP + local companion first (swarm recommendation), or HID/accessibility/dev-platform experiments first?
- Allow external NAND read-only backup/scratch bring-up next, or stay internal-only until OTA/shim layout decision?
