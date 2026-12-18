# Gap-free moment capture worker redesign (planned, 2026-12-18)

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
