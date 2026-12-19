# Host digital-twin simulator + firmware behavior fixes (2026-12-18)

Hardware-free work while the real 60-min device bench is running (bench holds
`PendantShell` lock; no device/USB/serial/flash access used in this slice).

## Simulator (`firmware/sim/pendant_sim.c`, `firmware/tests/run_sim_tests.sh`)

Links the real tracked C modules: `firmware/common/state/{capture,storage,power,ux}_fsm.c`
and `firmware/common/storage/nand_ring.c`. Models virtual clock/button/2 s
capture segments, seal-before-commit events, 128-slot durable star journal,
BQ27427 power samples/policy, LED priority/star flash, and 4 KiB×64-page×8-block
NAND with power-cut injection. Docs: `firmware/sim/README.md`.

```text
$ firmware/tests/run_sim_tests.sh
PENDANT_SIM ambient_feature=0 scenario=all
[scenario] moment: ... PASS committed=3 sealed_records=3 marks=1 plaintext_committed=0 led_transitions=4
[scenario] power: ... PASS charging/low/critical/auto-save/thermal-latch/recover/standby/wake
[scenario] faults: ... PASS capture/seal/commit failure latch both FSMs, no plaintext commit, recover+clean session ok
[scenario] wrap: ... PASS marks 130→count=2 seq=130, NAND ring valid=8 latest=15..16 exact; old evicted
[scenario] powercut: ... PASS trials=10 cuts at erase/2payload/header/commit x partial/full; prior records + star marker survived, no invalid accepted, recovery append ok
[scenario] 60min: ... PASS virtual_ms=3600000 segments=1800 records_sealed=1800 marks=59 ring_valid=8 latest_seq=1800 plaintext_committed=0 faults=0 dropped=0
[scenario] ambient: ... PASS default feature off -> opt-in event rejected, LED remains OFF
PENDANT_SIM_OK scenario=all
PENDANT_SIM ambient_feature=1 scenario=ambient
[scenario] ambient: ... PASS opt-in armed visible blue > paused amber > resumed > disabled idle
PENDANT_SIM_OK scenario=ambient
```

The 60min scenario is the accelerated host behavioral counterpart to the
real-time device bench (still running); it validates state/timing/ring behavior
over 1800 virtual segments without claiming hardware timing/PDM/PSA proof.

## Firmware behavior fixes applied from simulator/review findings (source rebuilt offline)

- `firmware/common/state/power_fsm.c`: valid samples now always retain latest
  vbus/charging/soc/temp while in STANDBY/THERMAL_FAULT; `wake()` and
  `recover_thermal()` classify from current fields instead of stale pre-sleep
  values; high temp in standby latches thermal; recover refuses while latest
  temp is still >= limit. Host state-machine checks pass.
- `firmware/moment/src/main.c`:
  - capture/seal/commit failures now latch **both** capture and storage FAULT
    (previously storage SEAL_FAIL/COMMIT_FAIL left capture in MOMENT_REC with
    no worker, making `recover` unable to clear storage).
  - `START_AMBIENT`/`PAUSE_AMBIENT`/`RESUME_AMBIENT` audio worker wiring added;
    pause stops/finalizes worker, resume restarts it.
  - Power policy wired: on `REQUEST_AUTO_SAVE` or `!capture_allowed` (low/
    critical/thermal/standby), active MOMENT_REC/AMBIENT_ARMED capture gets a
    stop/save (HOLD) through the capture FSM so final segment seals/commits.
  - Star marker write failure no longer produces an optimistic STAR flash.
  - `nearest_seq`/per-boot session_id reset caveats remain for later marker
    schema v2; auth/security remains de-prioritized.
- Offline rebuilt moment profile (includes prior read-only `nandprobe`):
  raw **504,556 B** / signed **504,706 B**, FLASH **60.99%** (504,556/827,226),
  RAM **317,916 B** (70.56%), `imgtool verify` OK digest
  `2f9510fe8a37c9a89c93fad59412aee9ab9b1003cb94bea512378d836413013f`;
  preserved `build/moment-fw/moment.signed.bin`. **Not flashed yet** — device is
  busy with the 60-min bench; flash/test `nandprobe` + these fixes after bench.

## Agent swarm usage

- Read-only simulator matrix subagent (`opencode-go/deepseek-v4.1-flash`)
  proposed scenario/invariant matrix and caught the main.c power/fault/ambient
  gaps above; applied high-value fixes and parked deeper schema changes
  (star marker v2, ring read error semantics) for later host work.
- Read-only web research subagent produced hardware facts/links persisted in
  `docs/archive/history/hardware-research-2026-12-18.md` (NAND part/single-die hypothesis, IMU
  I2C1, no verified haptic pin, battery/FCC data, community emulator survey,
  anomaly-135 / native_sim / MCUboot references).
