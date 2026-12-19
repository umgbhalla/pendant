# Pendant documentation map

Canonical entry point for the repository's documentation. Start here.

## Start here

| Document | Role |
|---|---|
| [GOAL.md](../GOAL.md) | **Sole live tracker**: current verified state, priorities, P0–P3 plan, constraints |
| [README.md](../README.md) | Short repository overview, current status and quick links |
| [CLAUDE.md](../CLAUDE.md) | Agent operating brief: stance, safety rules, current state and where truth lives |
| [REPRODUCE.md](../REPRODUCE.md) | Active build, flash, recovery, test and verification runbooks |

## Current system (active)

| Document | Covers |
|---|---|
| [architecture.md](architecture.md) | System roles (pendant → Mac vault → Beam KB), trust/recovery, data flow, storage, connectivity, power and OTA direction |
| [ux-contract.md](ux-contract.md) | Product and test-only button/gesture grammar, LED truth table and priorities, ambient/fault behaviour, IMU gradient rules |
| [hardware-capabilities.md](hardware-capabilities.md) | Verified hardware, pin map, IMU/NAND/battery facts, current build/recovery artifacts and explicit unknowns |
| [host-vault.md](host-vault.md) | Minimal local Mac host: sealed-record sync, key custody, decode, local transcription and KB feed packets |
| [kb-integration.md](kb-integration.md) | Beam KB / `kb-mcp` facts, data flow, `sources/pendant/` schema, guardrails and M1 build plan |
| [allrounder-system-requirements-2026-12-19.md](allrounder-system-requirements-2026-12-19.md) | Detailed requirement backlog (`FW-*`, protocol, app, KB, NFR) — detailed companion to the contracts above |

Active design notes:

- [design/gapfree-capture.md](design/gapfree-capture.md) — implemented gap-free capture/seal redesign (final 60-min bench PASS).
- [design/nand-storage-plan.md](design/nand-storage-plan.md) — NAND scratch gate, bounded raw driver and ring-integration plan (read-only probe/backup done; scratch not flashed/executed).

## Evidence

- [evidence/README.md](evidence/README.md) — index of dated hardware/host verification records, grouped by subsystem.
- Newest record: [evidence/ux-imu-test-firmware-2026-12-19.md](evidence/ux-imu-test-firmware-2026-12-19.md) — UX-test gestures/LED/ambient, IMU bring-up, FIFO 104 Hz recordings, gradient LED and button-triggered mode.
- Per-document files in `docs/evidence/` are immutable dated records; when a later record supersedes one, the index row notes it rather than rewriting history.

## Reference (stock 1.1.5 reverse engineering)

- [reference/README.md](reference/README.md) — reading order and scope caveats for stock firmware, BLE protocol, config fields, shell dump, loader/MCUboot and dump analyses.
- Stock reference is dated/historical input for compatibility and research. It is **not** a description of the currently installed firmware.

## Archive (historical; do not execute blindly)

- [archive/README.md](archive/README.md) — superseded stock-era unlock/exploit/pre-lock research, old build/flash plans, early roadmaps, synthesis snapshots and one-off task briefs.
- Kept for provenance and negative findings; the device is already owned (own loader + signed app), so none of those acquisition steps are required or pending.

## Maintenance rules

- Active docs use stable kebab-case names; date suffixes belong to evidence and dated snapshots/archive.
- One source of truth per topic: state/status only in `GOAL.md`; requirements/contracts in the active docs above; dated proof in `docs/evidence/`.
- Claim labels: `[VERIFIED]` (observed on the owned unit), `[PLAN]` (proposed), `[REFERENCE]` (stock/RE input), `[HISTORICAL]` (superseded).
- Never commit credentials, raw vendor binaries/dumps or private keys. `refs/`, `dumps/` and `build/` remain gitignored.
- Run a relative-link check after moving or renaming docs.
