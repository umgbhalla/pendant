# pendant — owned Limitless Pendant firmware + local memory system

Private repository: reverse engineering the Limitless Pendant (nRF5340 + nRF7002,
Zephyr) and building owner-controlled, local-first firmware and host/KB
integration.

**Status (2026-12-19):** device fully owned through software; clean `moment`
firmware captures gap-free PDM→Opus→HPKE sealed audio (final 60-min bench PASS:
1,801 sealed segments, 3,601.8 s audio / 3,601.913 s, 0 faults/drops/plaintext),
physical button works (tap starts, tap stars, hold saves), UX-test gestures/LED
patterns and IMU bring-up (FIFO 104 Hz, 30 s recordings, 3D-orientation LED
gradient) are verified in separate test images. Next device priorities are NAND
ring/storage + persistent identity/settings/time + power/sensor truth, then
minimal provisioning/transfer and OTA; host companion UI (`Limitful`/`pendantd`)
is deprioritized. Beam KB integration design is in `docs/kb-integration.md`.

## Start with the docs

- **[GOAL.md](GOAL.md)** — live tracker, verified state, P0–P3 plan and constraints.
- **[docs/README.md](docs/README.md)** — canonical documentation map.
- **[REPRODUCE.md](REPRODUCE.md)** — build, flash, recovery, test and verification commands.
- **[CLAUDE.md](CLAUDE.md)** — agent operating brief and safety rules.
- **[docs/architecture.md](docs/architecture.md)**, **[docs/ux-contract.md](docs/ux-contract.md)**,
  **[docs/hardware-capabilities.md](docs/hardware-capabilities.md)**,
  **[docs/host-vault.md](docs/host-vault.md)**, **[docs/kb-integration.md](docs/kb-integration.md)** —
  active system, UX, hardware and host/KB contracts.
- **[docs/allrounder-system-requirements-2026-12-19.md](docs/allrounder-system-requirements-2026-12-19.md)** —
  detailed requirement backlog.
- **[docs/evidence/README.md](docs/evidence/README.md)** — dated verification records.
- **[docs/reference/README.md](docs/reference/README.md)** — stock 1.1.5 reverse-engineering reference.
- **[docs/archive/README.md](docs/archive/README.md)** — historical/superseded research and plans.

## System map

```text
Pendant (nRF5340 app+net, nRF7002, PDM mic, RGB LED, button, NAND, IMU, gauge)
  │ sealed records (USB now; BLE/Wi-Fi planned)
  ▼
Mac host — thin local vault + local Whisper transcription (raw audio outside Git)
  │ feed packet (Markdown + manifest.json)
  ▼
Beam KB (`ssh beam`, ~/hub/kb) + kb-mcp (`https://kb.umgbhalla.xyz/mcp`)
  sources/pendant/ + inbox → kb-mcp search/read → reviewed synthesis/recall
```

## Current artifacts (preserve; `build/` gitignored)

| Artifact | Status |
|---|---|
| Own loader | unchanged **53,672 B**, sha256 `fee2b4dc…d010`, USB recovery `2FE3:0110` |
| Clean normal moment image | **511,008 B signed / 510,856 B raw**, digest `7ea79dd5…c73ad`; `build/moment-fw/moment.signed.bin` |
| UX-test image | 518,204 B signed; `build/moment-ux-test-fw/moment.signed.bin` (test only) |
| Combined UX+IMU test image | 531,259 B signed / 531,108 B raw, RAM 88.63%; `build/moment-imu-test-fw/moment.signed.bin` (last documented flash for experiments) |
| Frozen full-app recovery image | 824,588 B signed; `build/custom-fw/build/src/zephyr/zephyr.signed.bin` |
| Power-monitor recovery image | 264,943 B signed; `build/power-fw/build/src/zephyr/zephyr.signed.bin` |

Restore any signed image via loader recovery (`recovery` shell command → USB
`2FE3:0110` → `build/custom-fw/upload_app.py --port <port> --file <image> --reset`).
Current clean moment shell commands: `state`, `fsm`, `hwprobe`, `sealed list|read`,
`marks list`, `ownerkey`, `battery [read]`, `led [r g b|off]`, `recovery`, `reboot`,
`nandprobe`, `nandread`; test images add `uxtest ...` / `imu ...`.

## Hardware verified (short)

nRF5340 app+net; nRF7002 Wi-Fi; PDM mic (CLK P0.04/DIN P0.05/en P1.01); RGB LED
(P0.26/P0.27/P0.25); button P1.05; I²C1 gauge BQ27427 @0x55 + IMU LSM6DSM-family
@0x6A; two 512 MiB Micron 2C35 NAND dies (CS1 P1.15, CS3 P1.12; read-only
verified, ring not written); 245 mAh cell. No verified haptic/speaker/second
mic/RTC; see [docs/hardware-capabilities.md](docs/hardware-capabilities.md) for
pin truth, IMU details and unknowns. Never publish vendor binaries/dumps/keys.

## Layout

- `docs/` — converged documentation (start at [docs/README.md](docs/README.md)).
- `firmware/` — tracked clean firmware (`moment`, `power-monitor`, `common`, `sim`), builds/tests.
- `tools/` — host/USB/audio/backup helpers and test harnesses.
- `build/` — gitignored local build outputs, keys, logs, preserved recovery images.
- `refs/`, `dumps/` — gitignored references/private dumps (never commit).
- `vendor/limitful` — git submodule (paused/deprioritized client).

## Constraints

- No SWD probe/flashing hardware or hardware modification; USB loader recovery is
  final fallback. Never touch the loader without a verified reason and recovery.
- Local-only: no cloud agents/services; no default network egress from device or
  host pipeline. Raw capture on device; processing on host; visible LED whenever
  the mic can capture. Destructive NAND/flash/settings actions require explicit
  owner approval and backup first.
- Private KB access is via the owner's `ssh beam`; KB write/commit guardrails are
  in [docs/kb-integration.md](docs/kb-integration.md).
