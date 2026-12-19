# Gap-free moment capture worker redesign (planned, 2026-12-18)

> **Status (2026-12-19): implemented and verified.** Final 60-min bench PASS is recorded in [gapfree-continuous-capture-2026-12-18.md](../evidence/gapfree-continuous-capture-2026-12-18.md); active contracts are [architecture.md](../architecture.md) and [hardware-capabilities.md](../hardware-capabilities.md). Design text below is historical planning context.

Measured 60-min bench: 1463 sealed 2 s segments over 3606.1 s = ~2.465 s per
segment (~81% duty, ~19% inter-segment gap, ~0.465 s/segment). Root causes in
current sequential path:

1. `micaudio_capture(2000)` powers PDM rail on + 50 ms settle, starts DMIC, reads
   100 blocks, then STOPs/drains/configures rate 0, scrubs, powers rail off.
2. `micaudio_opus_capture_segment` opens/reopens Opus encoder and encodes the
   20 ms flush packet, builds OPNDOP1 payload, then returns.
3. `moment` audio thread synchronously performs storage BEGIN→SEAL_OK (HPKE in
   RAM)→flash commit/verify (and logging/UX) before starting the next segment.

Design to eliminate the gap while preserving OPNDOP1 v1 compatibility and native
PDM→Opus fixed-point CELT (24 kbit/s, 60 B/20 ms, no extra audio processing):

```text
audio worker (64 KiB Opus stack, continuous session)
  mic_session_start(): rail on 50 ms settle, DMIC configure/start ONCE
  loop while session_active:
    read 20 ms PCM block -> encode CELT packet -> 100-packet segment buffer
    on frame 100:
      encode 1 flush packet (existing encode_flush_packet) + build OPNDOP1 v1
      reset Opus encoder state (OPUS_RESET_STATE / reinit encoder_counters)
      push {buffer_slot, info} to seal queue (K_NO_WAIT; 2-slot ownership)
      continue reading next PCM block immediately (PDM never stops)
  on stop/error: final partial segment flush/encode (if any) -> push, then
    mic_session_stop(): existing STOP/drain/scrub/rail-off cleanup
seal/commit worker (separate 16 KiB stack; owns no PDM)
  pop segment -> storage FSM BEGIN/SEGMENT_READY/SEAL/SEAL_OK/COMMIT/COMMIT_OK
  HPKE seal in RAM + flash commit/verify (currently ~0.1–0.2 s) overlaps next
  2 s capture segment; release buffer slot back to audio worker via semaphore
```

Required changes:
- `firmware/common/audio/micaudio.c`: split `micaudio_capture` setup/cleanup into
  reusable `micaudio_session_start()` / `micaudio_session_stop()` plus
  `micaudio_session_read_frame()` loop; existing one-shot API keeps same behavior
  by calling start/loop/stop.
- `firmware/common/audio/micaudio_opus.c`: add continuous session job (new
  `micaudio_opus_session_start/stop/join`) that loops PCM frames on the existing
  64 KiB worker, builds OPNDOP1 v1 payload per 100 frames using existing
  `build_segment_payload()`/flush packet, emits completed descriptors through a
  2-slot buffer queue. Existing one-shot/stream APIs unchanged (full-app compat).
- `firmware/moment/src/moment_audio.c` + `main.c`: allocate two static 4352+?
  plaintext buffers (SEGMENT_MAX_PAYLOAD each, ~16 KiB total) and descriptors;
  move HPKE seal + `segment_store_append` to seal worker; storage FSM transitions
  stay same but no longer block capture path; capture thread waits only on free
  buffer semaphore (2 slots > 1 segment commit, so normally never blocks).
- Memory/flash estimate: +16 KiB buffers + ~2 KiB stack/code; current moment RAM
  331,476 B (73.57% of 440 KiB) → ~350 KiB (<80%); flash ~+3–5 KiB. Check
  `imgtool verify` + build footprint; if RAM tight, reuse existing 8 KiB
  `segment_max` buffer slots or reduce to 2×8192 (OPNDOP1 2 s=6,948 B plaintext
  fits 8 KiB; sealed container peak 7,157 B <8 KiB).
- Safety: PDM rail still off when idle; stop/cleanup scrubs blocks and rail; Opus
  fatal path unchanged cold reboot; buffer ownership enforced by semaphores;
  seal-before-commit invariant unchanged; error latches both FSMs + no plaintext
  commit; star markers record current segment/nearest seq.
- Test plan: host simulator model gap-free mode (no artificial 2 s idle; assert
  segment start times contiguous) + hardware short 60 s bench then ≥60 min bench:
  expect ~1800 segments/3600 s (vs 1463), duty ~99%+ (minus flush boundary
  overhead), frames/packets/samples exact per segment, no queue overflow/drops,
  0 faults, `plaintext_committed=0`. Accept only if hardware bench proves
  cadence close to 2.0 s/segment and loader untouched.

## Implementation status (2026-12-18)

Implemented in the clean moment profile while preserving OPNDOP1 v1 and the
seal-before-commit invariant:

- `micaudio.c`: `micaudio_stream_capture()` configures/powers PDM once, loops
  until the stop flag, then runs the existing STOP/drain/scrub/rail-off cleanup.
  Continuous mode uses **200 ms PDM DMA blocks** split into 10 × 20 ms encoder
  callbacks. This was necessary because nRF PDM 20 ms double-buffering gives
  only 40 ms of hardware slack, while internal-flash erase/write bursts block
  interrupt/vector service for up to ~226 ms (a 12 s test with 20 ms blocks lost
  ~6 % of samples in 45 stalls, max 226 ms, because Zephyr's `dmic_nrfx_pdm`
  driver ignores `NRFX_PDM_ERROR_OVERFLOW`). With 200 ms blocks (2 × 200 ms
  hardware double buffer, 5-block slab queue) a 12 s test captured 630 frames =
  12.6 s audio over a 12.6 s window with zero loss. On stop, the worker issues
  `DMIC_TRIGGER_STOP` immediately and nonblocking-drains already-completed
  blocks before finalizing the last partial segment.
- `micaudio_opus.c`: added continuous session worker (`micaudio_opus_session_*`)
  that keeps the CELT encoder open across segments, emits OPNDOP1 v1 payloads
  at 100 frames (plus final partial), resets encoder state between segments, and
  records boundary/encode timing. Bitrate remains 24 kbit/s/60-B CELT, lookahead
  40; complexity lowered to 1 (reported truthfully in OPNDOP1 v1; host
  `sealed_read.py` accepts complexity 1..10). Worker stack 64 KiB, priority 14.
- `moment_audio.c` + `main.c`: two static 8 KiB plaintext slots; worker fills a
  free slot nonblocking; coordinator thread (priority 12) waits, seals HPKE
  OPNDES1 in RAM and commits only ciphertext, then frees the slot. Stop drains
  and flushes a final partial segment. Coordinator diagnostics report
  `seal_ms`/`commit_ms` and session wall/audio/frames/encoder timing.
- Hardware short benches on the first 200 ms-block build (5 slabs): 30 s
  captured 1590 frames = 31.8 s audio over a 31.95 s window; 120 s captured
  6090 frames = 121.8 s audio over a 121.999 s window; 0 faults/drops/plaintext
  commits, all sealed entries `flags=2`/`crc_ok=1`; 61 sealed records in 120 s
  (60 full 2 s segments + 1 partial, 2.0 s cadence).
- First 60-minute attempt on that 5-slab build ran cleanly to 3122.6 s / 1561
  sealed records with 0 drops/plaintext, then faulted (`dmic_read err=-11`)
  immediately after a marks-journal wrap erase near a segment boundary. Edge
  cause: the worker held a slab buffer through callback encoding while the
  higher-priority coordinator could preempt ~388 ms; with 5 slabs, transient
  slab exhaustion could make the DMIC driver's nonblocking allocation fail and
  stop PDM. Fixed by copying each PDM block out and returning its slab buffer
  **before** stats/callbacks, and raising slab count 5 → 7. The fixed build
  (signed 511,008 B, RAM 396,996 B/88.11 %) passed a forced marks-wrap stress
  during active capture (132 markers, erase/restart at `marker_seq=257`, 35
  sealed segments, 0 fault/drops, marks/sealed `crc_ok=1`). **Final 60-minute
  re-bench PASSED (2026-12-19):** 1,801 sealed segments, 180,090 frames =
  3,601.8 s audio over a 3,601.913 s window (99.997 %), dropped=0, fault=0,
  plaintext_committed=0, 59 new durable stars, final ring max_seq=5038 all
  flags=2 `crc_ok=1`; final partial seq5038 host-opened/decoded to 1.820 s WAV.
  See `docs/evidence/gapfree-continuous-capture-2026-12-18.md`.
