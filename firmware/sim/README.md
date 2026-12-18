# Pendant behavioral digital-twin simulator

Host-only scenario simulator for clean firmware behavior. It links the **real
tracked C modules** and models hardware/time around them; no device, USB,
serial, or flashing access is used.

```text
real tracked modules linked:
  firmware/common/state/capture_fsm.c   button/moment/ambient/fault states
  firmware/common/state/storage_fsm.c   acquire → seal → commit → index/fault
  firmware/common/state/power_fsm.c     charging/low/critical/thermal/standby
  firmware/common/state/ux_fsm.c        LED priority + gesture classify
  firmware/common/storage/nand_ring.c   seal-only log ring/FTL (4 KiB×64 pages×8)

modeled around them in firmware/sim/pendant_sim.c:
  virtual clock/segment events (2 s PDM→Opus CELT segments)
  durable 128-slot star-marker journal + wrap/erase behavior
  HPKE seal result + seal-before-commit storage events
  NAND erase/program/power-cut injection (partial/full byte prefix)
  battery/VBUS/charging/temp samples → power FSM + auto-save capture policy
  LED pattern transitions (star flash 120 ms) + fault/recovery latch
```

## Run

```sh
firmware/tests/run_sim_tests.sh
```

Builds two host binaries with `cc -std=c11 -Wall -Wextra -Werror` (default
feature flags + `PENDANT_FEATURE_AMBIENT_CAPTURE=1`) and runs all scenarios.

```sh
build/firmware-tests/pendant_sim --scenario moment --verbose
build/firmware-tests/pendant_sim --scenario powercut
build/firmware-tests/pendant_sim_ambient --scenario ambient
```

## Scenarios

- `moment`: tap start → 2 s streaming segments → star marker/flash → hold
  finalizes in-flight segment → 3 sealed records exact in NAND ring, LED OFF,
  `plaintext_committed=0`.
- `power`: charging → low battery (auto-save request) → critical (capture
  stopped/saved, capture disallowed) → thermal latch/recover → standby/wake →
  invalid sample ignored; LED priorities checked.
- `faults`: injected capture/seal/commit failures latch both capture + storage
  FAULT, never commit plaintext, block input while faulted, recover cleanly and
  allow a new session.
- `wrap`: 130 star markers wrap the 128-slot journal (seq continues, count 2,
  seq130) + 15 six-second-equivalent segments wrap the 8-block NAND ring
  (valid=8, latest seq15..16 exact, old evicted).
- `powercut`: 10 trials cut power at every mutating NAND boundary
  (erase/payload1/payload2/header/commit × partial/full prefix) during active
  capture; prior sealed records + star marker survive reboot, no corrupt record
  accepted, recovery append succeeds.
- `60min`: accelerated virtual 3,600,000 ms continuous capture = 1,800 × 2 s
  segments sealed (1,800 commits), 59 stars at 60 s intervals, ring keeps latest
  8 exact records, 0 faults/dropped, `plaintext_committed=0` — host counterpart
  while the real-time hardware bench runs.
- `ambient`: default feature off rejects opt-in event/LED stays OFF; ambient
  build verifies visibly armed blue breathing pattern → paused amber → resumed
  → disabled idle.

## Limits

This is a behavioral twin, not a cycle-accurate MCU/radio/PDM model. Real
scheduling, PDM rails, Opus stack, PSA entropy/crypto timing, flash electrical
behavior, NAND ECC, and BLE/Wi-Fi radios still need device verification (the
host `nand_ring` harness + device read-only probe/bench cover those gates).
Extend `pendant_sim.c` with new scenarios when profile behavior changes.
