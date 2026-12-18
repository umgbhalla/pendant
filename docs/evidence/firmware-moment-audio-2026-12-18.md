# Clean moment profile: real PDM→Opus→seal-before-commit capture (2026-12-18)

The clean `firmware/moment/` profile now captures real PDM audio on the device
using the native best path: **nRF DMIC hardware (PDM) → Opus 1.6.1 fixed-point
CELT (24 kbit/s, 60 B/20 ms) → OPNDOP1 plaintext in RAM only → HPKE OPNDES1
container in RAM → sealed container committed to internal flash**. The plaintext
is never written to flash; `seal-before-commit` invariant stayed `inv_ok=1`.
No extra capture post-processing/transcode was added; host work is verification
only. Owner direction: keep native on-mic capture.

## Tracked sources added

- `firmware/common/audio/` — `micaudio.c/.h`, `micaudio_opus.c/.h`,
  `opus_fatal.c`, `opus_silk_fatal_override.h`, `opus.cmake` (pinned Opus 1.6.1
  fixed-point from local `refs/` source; configurable `PENDANT_OPUS_SOURCE`).
- `firmware/common/storage/` — `segment_store.c/.h` (5 × 8 KiB encrypted slots at
  `0xDE000..0xE8000`), `encrypted_segment_header.c/.h` (`OPNDES1`).
- `firmware/common/crypto/` — `recording_hpke.c/.h`,
  `recording_hpke_psa.c/.h` (RFC 9180 P-256/HKDF-SHA256/AES-256-GCM via PSA).
- `firmware/moment/src/moment_audio.c/.h` — RAM-only segment buffer state
  (`EMPTY → PLAINTEXT → SEALED`), HPKE seal in RAM, sealed commit, shell
  `sealed list|read <seq>`, RAM-only `ownerkey [hex]` override (lab default
  recipient public key matches local gitignored host test key; private key never
  in firmware). `main.c` audio worker (16 KiB stack; Opus runs on its verified
  64 KiB worker), button/power/FSM wiring, no heap.

## Build (no loader rebuild)

```text
FLASH: 500,268 B / 827,226 B (60.48%)    RAM: 317,860 B / 440 KiB (70.55%)
Image digest: 3cecb907566952b7a8e7e234d3118f5f51d48ca93fa29f3365e15199475223d3
raw 500,268 B   signed 500,419 B     imgtool verify OK
```

Uploaded through unchanged loader recovery `2FE3:0110` in **42.5 s**; loader
unchanged `fee2b4dc…d010`; device enumerates USB `2FE3:0113` “Pendant Moment”.
Preserved artifact: `build/moment-fw/moment.signed.bin`; build cache purged.

## Hardware capture test (USB shell, real PDM + speaker speech)

```text
$ ownerkey
OWNERKEY set=1
$ fsm tap
MOMENT_FSM: capture ev=1 act=1 state=MOMENT_REC ...
MOMENT_AUDIO: capture worker started segment_ms=2000
MOMENT_FSM: storage ev=1 act=0 state=ACQUIRING ... plaintext=1 inv_ok=1
MOMENT_UX: pattern=MOMENT_GREEN_SOLID rgb=0,255,0 rc=0
$ state   (after ~2.6 s, while still capturing next segment)
STATE capture=MOMENT_REC storage=ACQUIRING ... committed=1 ... audio_busy=1 audio_segments=1
$ state   (after ~4.8 s total)
STATE capture=MOMENT_REC storage=ACQUIRING ... committed=2 ... audio_busy=1 audio_segments=2
$ fsm hold
MOMENT_FSM: capture ev=2 act=2 state=IDLE ...
MOMENT_AUDIO: stop requested; finalizing segment
MOMENT_UX: pattern=OFF rgb=0,0,0 rc=0
$ state   (after ~3.2 s finalize)
STATE capture=IDLE storage=IDLE ... committed=3 ... plaintext=0 sealed=0 plaintext_committed=0 audio_busy=0 audio_segments=3
$ sealed list
SEALED_ENTRY seq=4 slot=3 flags=2 kind=encrypted len=7160 frames=100 packets=101 samples=32000 crc_ok=1
SEALED_ENTRY seq=5 slot=4 flags=2 kind=encrypted len=7160 ... crc_ok=1
SEALED_ENTRY seq=6 slot=0 flags=2 kind=encrypted len=7160 ... crc_ok=1
```

Old plaintext seq=2/3 from earlier full-app tests remain in the other slots;
new captures write only `flags=2 encrypted` containers. Each 2 s segment has
OPNDOP1 plaintext 6,948 B → OPNDES1 container 7,157 B → aligned stored 7,160 B
(≤ 8 KiB slot); 3 consecutive 2 s segments were captured while streaming.

## Host HPKE Open + OPNDOP1 validation (`tools/audio/sealed_read.py`)

```text
$ sealed_read.py --seq 4 --out-wav build/moment-fw/seq4.wav --out-ogg build/moment-fw/seq4.ogg
SEALED_OPEN_OK seq=4 container_len=7157 stored_len=7160 plaintext_bytes=6948
  packets=101 frames=100 matches_OPNDOP1=True ciphertext_contains_OPNDOP1=False
  key_fingerprint=ed5da45fa490f01e... binding_seq=4 generation=1
WAV ... (2.020 s, 16000 Hz mono PCM, PyAV)
OGG ... (101 packets)
```

seq=5 and seq=6 opened identically (`matches_OPNDOP1=True`,
`ciphertext_contains_OPNDOP1=False`); decoded WAVs are non-silent 16 kHz mono
(seq4/5/6 RMS 2911/2729/2693, 32,320 samples each). Local `whisper-cli` on the
decoded sealed audio produced partial speech phrases (`"Remember to pick up the
web."`, `"The Santa meeting at noon."`) — real on-device capture → seal →
commit → host decrypt/decode path verified. Shell `sealed read`/`sealed list`
and `recover`/`reboot` remain available; old `fsm storage` manual path still
exists for FSM tests when no audio session is active.

## Remaining gaps

- Internal 5 × 8 KiB ring holds ~8 s of sealed audio after overwrite; NAND scratch
  ring is the next gate for multi-hour/ambient storage (see
  `docs/nand-scratch-gate-plan-2026-12-18.md`).
- No star marker persistence into the sealed record yet (star event flashes LED
  and increments counter; durable marker record design pending).
- Owner-key enrollment UX not implemented (RAM-only lab default/`ownerkey`).
- 60-min continuous overrun bench and NAND power-cut tests not yet run.
- Auth/security remains de-prioritized by owner; only safety invariants kept.
