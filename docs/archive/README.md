# Archive — superseded/historical material (do not execute)

These documents are retained for provenance, negative findings and history.
The device is already owned through software:
- own loader `53,672 B`, sha256 `fee2b4dc…d010`, unchanged; recovery USB
  `2FE3:0110`;
- clean current firmware `moment` USB `2FE3:0113`; frozen recovery full-app and
  power images preserved in `build/`.

Do not re-run stock-loader exploits, lock-upgrade flips, probe-free RAM paths,
SWD flashing, or destructive NAND/flash operations described here. Current
state and active plans: [../GOAL.md](../../GOAL.md), [../README.md](../README.md),
[../architecture.md](../architecture.md), [../reference/README.md](../reference/README.md).

## `exploit/` — stock-era acquisition/security research

- **Pre-lock / loader / zcbor research:** `prelock-*.md`,
  `zcbor-idle-hijack-exploit.md`, `adversarial-verify-idle-frame-exploit-2026-12-18.md`,
  `payload-loader-plan.md`, `multistage-attack-tree.md`.
  Note: `adversarial-verify-idle-frame-exploit-2026-12-18.md` is the independent
  negative verdict on the claimed zcbor idle-frame chain; `zcbor-idle-hijack-exploit.md`
  and the prelock payload plan are claim-only/disputed. Offline Renode/Unicorn
  artifacts remain under `docs/evidence/adversarial-idle-frame-verify-2026-12-18/`,
  `sim/` and `build/` (gitignored).
- **Early probe-free proofs:** `ram-exec-proof.md`, `resident-thread-proof.md`,
  `rpc-mailbox-proof.md`, `probe-free-control.md`, `probe-free-firmware-routes.md`,
  `prior-art-flashing.md`, `UNLOCK-ROADMAP.md` — historical route notes; stock
  shell behaviors no longer match the current shell.
- **MCUboot / auth / B0N audits:** `auth-validation-audit-2026-12-18.md`,
  `app-priv-paths-audit-2026-12-18.md`, `spu-flash-lock-findings.md`,
  `b0n-prelock-audit.md`, `b0n-dynamic-harness.md` — offline analyses of the
  replaced stock loader/net core.

## `history/` — dated snapshots and old plans

- [project-summary-2026-12-18.md](history/project-summary-2026-12-18.md) —
  phase-2 ownership closeout snapshot (history; current state in GOAL).
- [architecture-and-roadmap-2026-12-18.md](history/architecture-and-roadmap-2026-12-18.md),
  [swarm-synthesis-2026-12-18.md](history/swarm-synthesis-2026-12-18.md) —
  superseded proposal syntheses; merged active concepts are in
  [../architecture.md](../architecture.md), [../ux-contract.md](../ux-contract.md),
  [../hardware-capabilities.md](../hardware-capabilities.md) and
  [../allrounder-system-requirements-2026-12-19.md](../allrounder-system-requirements-2026-12-19.md).
  Some statuses/budgets in these dated documents are stale.
- [hardware-research-2026-12-18.md](history/hardware-research-2026-12-18.md) —
  initial hardware research before IMU/NAND bring-up; verified facts are in
  [../hardware-capabilities.md](../hardware-capabilities.md).
- [firmware-build.md](history/firmware-build.md),
  [custom-firmware-build-plan.md](history/custom-firmware-build-plan.md),
  [flashing-runbook.md](history/flashing-runbook.md),
  [astra-firmware-plan.md](history/astra-firmware-plan.md) — historical
  build/SWD/loader notes; current operations are in
  [../../REPRODUCE.md](../../REPRODUCE.md).
- [client-runbook.md](history/client-runbook.md) — paused/deprioritized
  Limitful client setup (owner priority change 2026-12-19); see
  [../host-vault.md](../host-vault.md) for the minimal host direction.

## `tasks/` — one-off briefs

`tasks/astra-brief.md`, `tasks/firmware-build-brief.md` — early agent briefs,
superseded by current trackers and reference docs.

## `reference/` vs `archive/`

Durable stock reference material (BLE protocol, config fields, firmware maps,
vendored source recovery, shell dump) remains in
[../reference/README.md](../reference/README.md); only superseded plans,
exploit research and old snapshots are here.
