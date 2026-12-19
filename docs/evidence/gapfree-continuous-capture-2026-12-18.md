# Gap-free continuous PDM→Opus capture + async seal/commit (2026-12-18)

Status: **PASS — implementation complete; short benches and forced marker-wrap
stress PASS; final 60-minute bench on the fixed build PASSED on 2026-12-19
(1,801 sealed segments, 3,601.8 s audio over 3,601.9 s window, 0 faults/drops/
plaintext commits, 59 durable stars).** The first 60-minute attempt on the
pre-fix 5-slab build aborted at 52 min; root cause was fixed and the final
re-bench verified. No loader changes were made.

## What changed

- `firmware/common/audio/micaudio.c`: added `micaudio_stream_capture()` (PDM
  configured/powered once; existing safe STOP/drain/scrub/rail-off cleanup once
  at session end). Continuous capture uses **200 ms PDM DMA blocks** (3200
  samples / 6400 B) split into 10 × 20 ms encoder callbacks, **7 slab blocks**
  (2 active + 5 queued, ~1 s queue), and copies each block into a static aligned
  staging buffer, returning the slab buffer **before** stats/callback encoding.
  On stop the worker issues `DMIC_TRIGGER_STOP` immediately and drains
  already-completed queued blocks before finalizing the last partial segment.
- `firmware/common/audio/micaudio_opus.c`: continuous CELT session worker keeps
  the encoder open across segments, emits OPNDOP1 v1 payloads every 100 frames
  (and a final partial), resets encoder state between segments, and reports
  boundary/encode timing. Bitrate remains 24 kbit/s / 60 B CELT packets,
  lookahead 40; complexity is 1 and is recorded truthfully in the OPNDOP1 v1
  header. Worker stack 64 KiB, priority 14. Coordinator thread priority 12.
- `firmware/moment/src/moment_audio.c` + `main.c`: two static 8 KiB plaintext
  slots. Worker hands off a completed segment into a free slot nonblocking;
  coordinator waits, seals HPKE `OPNDES1` in RAM, commits only ciphertext, then
  frees the slot. `seal_ms`/`commit_ms` and session wall/audio/frames/encoder
  timing are logged per record/session.
- `firmware/moment/sysbuild/app_audio.overlay`: DMIC `queue-size = <32>`.
- `tools/audio/sealed_read.py`: accepts OPNDOP1 complexity values 1..10
  (previously required exactly 3) while keeping other format constants strict.

## Key hardware findings and fixes during bring-up

1. **20 ms PDM blocks silently lost ~6 % of samples.** With coordinator/worker
   overlap and serial logging, a 12 s test showed 45 callback gaps totaling
   ~2.0 s (max 226 ms) and only 575–580 frames instead of ~610. Zephyr's
   `dmic_nrfx_pdm` driver ignores `NRFX_PDM_ERROR_OVERFLOW`; 20 ms blocks give
   only ~40 ms of hardware slack while internal flash erase/write blocks
   interrupt service for up to ~226 ms. Switching continuous capture to
   200 ms PDM DMA blocks fixed the loss (12 s test: 630 frames = 12.6 s audio
   over a 12.6 s window, no fault).
2. **Early `-11` stream faults after first segment.** The original DMIC
   `queue-size=4` (80 ms) filled at the first Opus boundary flush/reset;
   increasing queue/slab depth and adding stop drain fixed it.
3. **Equal-priority time slicing overloaded the coordinator** (seal/commit wall
   inflated ~4–8×, session faulted). Restored coordinator priority 12 above
   worker 14; 200 ms DMA blocks absorb the ~388 ms seal/commit burst.
4. **52-minute 60-minute attempt faulted on PDM slab exhaustion edge.** On the
   first long run (pre-fix build, 5 slab blocks, buffer held through encoding),
   the session ran cleanly until wall `3122.6 s`, having sealed `1561` records
   with `dropped=0` / `plaintext_committed=0`, then hit `dmic_read err=-11`
   (timeout) and latched capture/storage FAULT. The fault occurred immediately
   after star marker #52 (`marker_seq=129`, the first marks-journal wrap erase)
   while the coordinator was sealing/committing around a segment boundary. The
   pre-fix worker held a 200 ms slab buffer through callback encoding while the
   higher-priority coordinator could preempt for ~388 ms; with only 5 slabs and
   transient preemption, the DMIC driver's nonblocking slab allocation could
   fail and stop PDM (Zephyr's driver does not surface this as a read error).
   Fix: copy the PDM block out and return the slab buffer **before**
   stats/callbacks, and raise slab count 5 → 7. Device remains FATAL-safe on
   real overflow/error; it does not silently commit plaintext.

## Hardware results

### Short benches on pre-fix 200 ms-block build (5 slabs, in-place encode)

- 30 s (`bench-gapfree14-30s-2026-12-18.log`): `frames=1590` = 31.8 s audio
  over a 31.95 s capture window; 16 sealed segments (15 full 2 s + 1 partial);
  `dropped=0`, `fault=0`, `plaintext_committed=0`, all sealed entries
  `flags=2`, `crc_ok=1`, `flash_verify=1`; `seal_ms=98`, `commit_ms=263`.
- 120 s (`bench-gapfree14-120s-2026-12-18.log`): `frames=6090` = 121.8 s audio
  over a 121.999 s capture window; 61 sealed records (60 full 2 s + partial,
  2.0 s cadence); `dropped=0`, `fault=0`, `plaintext_committed=0`, all
  `crc_ok=1`; `enc_ms_max=15`, `boundary_ms_max=387`.

### First 60-minute attempt (pre-fix 5-slab build; FAILED at 52 min)

- Log: `bench-gapfree14-3600s-2026-12-18.log` / run log
  `bench-gapfree14-3600s-run.log`; started 16:17:55+0530, finished
  17:18:01+0530 (`elapsed_s=3605.78`).
- `1561` sealed records before fault; session `frames=156130`
  (`audio_ms=3122600`, `wall_ms=3123338`, `cap_end=3332843` ms); `dropped=0`,
  `plaintext_committed=0`; latest sealed ring `valid=5 max_seq=3202` all
  `flags=2`, `crc_ok=1`.
- Fault: `MICAUDIO_STREAM: dmic_read err=-11 samples=49961600 stop=0` →
  capture/storage FAULT; happened immediately after `marker_seq=129` journal
  wrap erase during a sealing/commit boundary.
- Sealed record `seq=3202` from the aborted run was pulled over USB and opened
  locally with `tools/audio/sealed_read.py`: `SEALED_OPEN_OK`, container 7157 B,
  stored 7160 B, plaintext 6948 B, 101 packets/100 frames, `OPNDOP1` match,
  ciphertext does not contain `OPNDOP1`, host decode produced a 2.020 s
  16 kHz mono WAV (local transcript empty/`[BLANK_AUDIO]` at end of bench).
- Marks journal wrap itself worked: partition erased and restarted at `slot=0`,
  `marker_seq=129`, `crc_ok=1`.

### Fixed build verification (7 slabs + staged PDM copy-out)

- Build (`build-gapfree15-2026-12-18.log`): signed **511,008 B** / raw
  **510,856 B**, flash 61.76 % (510,856/827,226), RAM **396,996 B** (88.11 % of
  440 KiB), image digest
  `7ea79dd5f0c27f3fb99902bd2d4fab70aa68a21008c1bf5d947e5a2d889c73ad`;
  signed sha256
  `257bae200ace63c689363ca1ec0e00b0a5391b8012d3db223b5d69efa192ad88`,
  raw sha256
  `5631f38c27df751ec1af548479944310f1d98a685243684db30eb7b2f0f65825`.
  Flashed through unchanged loader recovery in 43.4 s
  (`upload-gapfree15-2026-12-18.log`); preserved as
  `build/moment-fw/moment.signed.bin`.
- **Forced marks-wrap-during-capture stress PASS**
  (`build/moment-fw/wrap-stress-2026-12-18.log`): started a capture session,
  sent 132 `fsm tap` markers during capture (`marker_seq` 130..261), forcing the
  journal to fill and erase/restart at `marker_seq=257` while audio continued.
  Final state: `capture=IDLE storage=IDLE stars=132 session=1 dropped=0
  committed=35 fault=0 plaintext=0 plaintext_committed=0 capture_allowed=1
  audio_busy=0`; marks `seq=257..261` all `crc_ok=1`, `MARKS_COUNT count=5
  slots=128`; latest sealed ring `valid=5 max_seq=3237`, all `flags=2`
  `crc_ok=1` (e.g. `seq=3237 len=5800 frames=80 packets=81 samples=25600`).
- **Final 60-minute re-bench on the fixed build: PASS (2026-12-19).**
  Logs: `build/moment-fw/bench-gapfree15-3600s-2026-12-19.log` /
  `bench-gapfree15-3600s-2026-12-19-run.log`. Started 2026-12-19T11:21:40+0530,
  finished 12:21:49+0530 (`elapsed_s=3607.77`).
  - Session `segments=1801` (1800 full 2 s + final partial 90 frames):
    `frames=180090` (`audio_ms=3601800` = 3,601.8 s) over
    `wall_ms=3601913` (3,601.913 s) — **99.997 % audio/wall**
    (`cap_start=64638533`, `first=64638789`, `last=68240424`,
    `cap_end=68240446`); `segments=1801`, `drain_blocks=0`.
  - Durable counters: final `capture=IDLE storage=IDLE power=BATTERY_OK
    ux=OFF stars=191 session=2 dropped=0 committed=1836 fault=0 plaintext=0
    sealed=0 plaintext_committed=0 audio_busy=0 audio_segments=1836`
    (baseline was committed=35 / stars=132 → 1,801 new committed segments,
    59 new stars). `errors=[]`, `error_lines=0`.
  - Encoder/coordinator timing: `enc_ms_total=2520443` (≈14.0 ms/frame),
    `enc_ms_max=17 ms`; `boundary_ms_max=426 ms`, `boundary_count=1800`;
    `gap_count=6108`, `gap_ms_total=955743`, `gap_ms_max=445` (inter-block/
    scheduling waits, not lost samples; 18009 PDM blocks × 200 ms = 3,601.8 s).
  - Final ring: `SEALED_LIST valid=5 max_seq=5038 slots=5`; latest entries
    `seq=5034..5038`, all `flags=2 kind=encrypted`, `len=7160` full /
    `seq=5038 len=6480 frames=90 packets=91 samples=28800`, all `crc_ok=1`.
  - Host open of final partial record `seq=5038` with `sealed_read.py`:
    `SEALED_OPEN_OK`, container 6477 B, stored 6480 B, plaintext 6268 B,
    91 packets/90 frames, `OPNDOP1` match, ciphertext has no `OPNDOP1`;
    decoded WAV 1.820 s 16 kHz mono PCM
    (`build/moment-fw/gapfree15-5038.wav`; gitignored/private).
  - Durable marks: `MARKS_COUNT count=64 slots=128` (baseline 5 + 59 new;
    no wrap in this run because wrap was separately stress-tested above), all
    reported markers `crc_ok=1`.
  - Device final state idle; `state` rechecked after `sealed read`:
    `capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF stars=191 session=2
    dropped=0 committed=1836 fault=0 plaintext_committed=0 audio_busy=0`.
  - Acceptance met: 0 faults/drops/plaintext commits, continuous audio ≈ wall,
    all sealed entries `crc_ok=1`, loader/recovery untouched.

## NAND compile-gate check (offline; not flashed)

- Scratch-enabled moment build with `PENDANT_NAND_SCRATCH_BLOCK=0
  PENDANT_NAND_SCRATCH_CS=3` compiles cleanly:
  `build/moment-fw/build-gapfree15-scratch-check.log`; signed **517,083 B** /
  raw **516,932 B**, flash 62.49 % (516,932/827,226), RAM **414,452 B**
  (91.99 %), digest
  `e4e557725cb18ae299ce93bcfd47c2faaf2ae0ba66274e8d9e886b3f8dbc3560`;
  raw sha256
  `f97cb8b602b9f6a6423d398768fdafbb053e458316051f7edf974182cde529f7`,
  signed sha256
  `b6c6d6389beee528d7cd3f6bfdfa8d59b3fc5a1e6f414209d136cb487647bc56`.
  This is an offline compile check only — **no device erase/program/load/write
  was performed**, and no scratch image was flashed. Default build has the
  command disabled (`PENDANT_NAND_SCRATCH_BLOCK=-1`).

## Host regression checks

Re-run 2026-12-18 after fixes:

- `run_host_tests.sh`: `PENDANT_STATE_MACHINES_OK`
- `run_sim_tests.sh`: all scenarios PASS including 60 min virtual
  (`segments=1800 records_sealed=1800 marks=59 latest_seq=1800`), `PENDANT_SIM_OK`
- `run_nand_tests.sh`: `NAND_RING_SIM_OK` (sealed-only, power-cut boundaries,
  wrap/bad blocks, 60 s geometry)
- `run_nand_bounded_tests.sh`: `NAND_BOUNDED_SIM_OK` (hard single-block guard,
  no feature writes/forbidden opcodes, erase/program/readback, fail/ECC/timeout)
- Python compile checks for `sealed_read.py`, `moment_bench.py`,
  `nand_read_backup.py`, `nand_scratch_run.py`; synthetic-manifest dry-run
  validation of `nand_scratch_run.py` passes (accepts 64-page valid backup,
  rejects non-twice-read and missing pages).

## Evidence files (gitignored under `build/`)

- `build/moment-fw/bench-gapfree14-30s-2026-12-18.log` (+run log)
- `build/moment-fw/bench-gapfree14-120s-2026-12-18.log` (+run log)
- `build/moment-fw/bench-gapfree14-3600s-2026-12-18.log` (+run log; aborted)
- `build/moment-fw/wrap-stress-2026-12-18.log`
- `build/moment-fw/build-gapfree15-2026-12-18.log`,
  `build/moment-fw/upload-gapfree15-2026-12-18.log`
- `build/moment-fw/build-gapfree15-scratch-check.log`
- `build/moment-fw/bench-gapfree15-3600s-2026-12-19.log` (+run log; final PASS)
- `build/moment-fw/moment.signed.bin` / `moment.bin` (fixed normal build)
- `build/moment-fw/gapfree14-3202.wav` (host-decoded last record from aborted
  run; private sample)
- `build/moment-fw/gapfree15-5038.wav` (host-decoded final partial record of
  final PASS run; private sample)
