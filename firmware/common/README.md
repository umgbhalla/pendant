# Shared firmware state machines

Hardware-agnostic C11 behavior core for clean Pendant profiles. No Zephyr or
hardware dependencies; profiles wire events/actions to drivers. The verified
`power-monitor` profile is intentionally not modified by these modules.

```text
capture_fsm   IDLE ──tap──▶ MOMENT_REC ──hold──▶ IDLE
              IDLE ──ambient_enable──▶ AMBIENT_ARMED ──hold──▶ PAUSED
              tap during session = durable STAR request (state unchanged)
              any ──fault──▶ FAULT (latched; only recover_ok exits)

storage_fsm   IDLE → ACQUIRING → SEALING → COMMITTING → IDLE
              plaintext dropped before sealed commit; seal/commit failure → FAULT
              invariant: plaintext_committed is never true

power_fsm     BATTERY_OK / CHARGING / LOW_BATTERY / CRITICAL_BATTERY /
              THERMAL_FAULT (latched) / STANDBY
              low SOC requests auto-save; critical/thermal/standby stop capture

ux_fsm        deterministic LED pattern priority:
              fault/recovery > low battery > storage full > star flash >
              syncing > capture state > charging > off
              button gesture: <1.5 s = TAP, >=1.5 s = HOLD

features.h    opt-in profile capability flags; invariant macros for no covert
              ambient + loader recovery. Auth/security work is intentionally
              de-prioritized per owner; ambient/NAND/OTA/haptic/macOS-mic off.
```

Host check: `firmware/tests/run_host_tests.sh` (compiles with `cc`, no device).
Integration: `firmware/moment/` now wires these FSMs to real button/gauge/LED,
native PDM→Opus capture, and RAM-seal-before-encrypted-commit storage. Reusable
tracked firmware building blocks also live under `common/audio/` (DMIC + pinned
Opus 1.6.1 fixed-point), `common/storage/` (OPNDOP1 slot store + OPNDES1 header + host-tested seal-only
`nand_ring` log-structured ring/FTL), and `common/crypto/` (HPKE PSA sender).
Host NAND power-cut harness: `firmware/tests/run_nand_tests.sh` (simulated
4096 B × 64-page blocks, no device access). Bounded single-block raw driver +
mock tests: `firmware/common/storage/nand_bounded.{h,c}` and
`firmware/tests/run_nand_bounded_tests.sh` (hard scratch-block guard, no feature
writes, host-only). Full behavioral digital-twin
simulator (`firmware/sim/pendant_sim.c`, `firmware/tests/run_sim_tests.sh`) links
these real FSMs + NAND ring with virtual button/time/power/seal/power-cut/star
journal scenarios (including accelerated 60-min); see `firmware/sim/README.md`
and `docs/evidence/pendant-simulator-2026-12-18.md`. Auth/security remains
minimal per owner.
