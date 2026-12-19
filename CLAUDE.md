# pendant — agent operating brief

Owner's own Limitless Pendant (nRF5340 + nRF7002). Goal: understand the stock
firmware, run owner-controlled local-first firmware, then feed private captures
into the owner's local memory/KB system. This file holds the working rules and
current context; status/plans live in [GOAL.md](GOAL.md) and the doc map starts
at [docs/README.md](docs/README.md).

## Working rules & stance

- **Owner's device; right to repair.** Reverse engineering, re-keying and
  reflashing are legitimate. Never publish vendor binaries/dumps/keys; `refs/`,
  `dumps/`, `build/` are gitignored. Keep repo private.
- **Local only.** No cloud/remote agents or services for this project; all RE,
  builds, tests, dumps and the KB (`ssh beam`) stay in owner-controlled local
  infrastructure. Raw private KB/vendor data must not be sent to external
  services.
- **No SWD/probe/hardware mods.** Own loader + signed images + USB recovery
  (`2FE3:0110`, loader unchanged 53,672 B sha256 `fee2b4dc…d010`) are the path.
  Never touch the loader without a verified reason and recovery plan.
- **Raw-capture / host-processing policy (owner, 2026-12-18).** Device is a
  durable raw-near sensor/capture logger (PDM→Opus sealed audio, stars, optional
  IMU context); conversion, transcription, beamforming/array processing and
  algorithms run on the host. No heavy DSP/LLM on-device.
- **Visible recording truth.** LED must indicate any mic capture state
  (recording/ambient/paused/fault); no covert mode. See
  [docs/ux-contract.md](docs/ux-contract.md).
- **Priority (owner, 2026-12-19):** focus device firmware — capture/storage/NAND,
  power/sensor behavior, minimal provisioning/transfer, OTA later. **Limitful
  integration and host companion `pendantd` vault/UI/index/STT/search/recall are
  de-prioritized**; keep host tools minimal (verification, backups, provisioning
  and KB feed helpers).
- **Safety:** one device client at a time (`PendantShell` lock); only the main
  session touches hardware. Destructive device/NAND/flash/settings operations
  require explicit owner approval and backup first (owner's own-data tools only;
  stock shell destructive list is historical — see
  [docs/reference/README.md](docs/reference/README.md)). Subagents for research
  use `opencode-go/deepseek-v4.1-flash` and never touch hardware.
- **Docs source of truth:** status/roadmap only in [GOAL.md](GOAL.md); contracts
  in `docs/` active docs; evidence dated in `docs/evidence/`; stock RE in
  `docs/reference/`; superseded material in `docs/archive/`. Commit explicit
  paths only.

## Current state (2026-12-19)

- **Owned:** own loader + signed app; frozen recovery images preserved:
  full app `build/custom-fw/build/src/zephyr/zephyr.signed.bin` (824,588 B,
  USB `2FE3:0111`) and power monitor
  `build/power-fw/build/src/zephyr/zephyr.signed.bin` (264,943 B, `2FE3:0112`).
- **Current normal firmware:** clean gap-free `moment` image
  `build/moment-fw/moment.signed.bin` (511,008 B signed, digest
  `7ea79dd5…c73ad`), USB `2FE3:0113`. Final 60-min bench PASS: 1,801 sealed
  segments, 3,601.8 s audio over 3,601.913 s, 0 faults/drops/plaintext,
  59 new stars; physical button PASS (tap start, tap star, hold save/stop).
  Evidence index: [docs/evidence/README.md](docs/evidence/README.md).
- **Test images (compile-gated, separate):**
  `build/moment-ux-test-fw/moment.signed.bin` (UX-test gestures/LED/ambient)
  and `build/moment-imu-test-fw/moment.signed.bin` (UX+IMU: LSM6DSM @0x6A,
  104 Hz FIFO recordings, orientation→LED gradient, button single-tap starts
  120 s gradient mode in test image only). Last documented hardware flash is
  the combined test image, left idle with LED off; restore the normal image via
  loader recovery (`REPRODUCE.md`). Details:
  [docs/evidence/ux-imu-test-firmware-2026-12-19.md](docs/evidence/ux-imu-test-firmware-2026-12-19.md).
- **Next device work:** private target-block NAND backup then explicit owner
  approval for single-block scratch test; NAND ring integration; persist
  owner-key/settings/time; embed star markers in sealed records; power/IMU/
  sound-floor truth and low-power; minimal USB/BLE provisioning + local Wi-Fi
  transfer; NAND-staged signed OTA with loader fallback.
- **KB integration:** Beam KB at `/Users/beam/hub/kb` (`ssh beam`) with
  `~/hub/kb-mcp` MCP service (`kb.umgbhalla.xyz/mcp`, `KB_ENABLE_WRITES=1`);
  plan/source schema in [docs/kb-integration.md](docs/kb-integration.md),
  thin host pipeline in [docs/host-vault.md](docs/host-vault.md).
- **Paused/deprioritized:** Limitful client (`docs/archive/history/client-runbook.md`),
  true macOS virtual-mic HAL/BlackHole, on-device STT. `vendor/limitful` is our
  fork submodule installed in `.venv` but not priority.

## Where truth lives

- Live tracker/plan: [GOAL.md](GOAL.md)
- System architecture: [docs/architecture.md](docs/architecture.md)
- UX/gesture/LED contract: [docs/ux-contract.md](docs/ux-contract.md)
- Hardware capabilities/pins/IMU: [docs/hardware-capabilities.md](docs/hardware-capabilities.md)
- Detailed requirements: [docs/allrounder-system-requirements-2026-12-19.md](docs/allrounder-system-requirements-2026-12-19.md)
- Build/flash/test/recover: [REPRODUCE.md](REPRODUCE.md)
- Evidence: [docs/evidence/README.md](docs/evidence/README.md)
- Stock RE reference: [docs/reference/README.md](docs/reference/README.md)
- Archive: [docs/archive/README.md](docs/archive/README.md)
- Local layouts: `build/custom-fw`, `build/custom-ble-net`, `build/power-fw`,
  `build/moment-fw`, `build/moment-ux-test-fw`, `build/moment-imu-test-fw` are
  gitignored local artifacts; keys stay in `build/custom-fw/keys/`.
