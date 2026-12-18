# Durable star markers + 60-minute continuous capture bench (started 2026-12-18)

Clean `firmware/moment` profile extended with durable star markers and a
continuous capture bench harness. No loader change; flashed updated app through
the unchanged loader recovery `2FE3:0110` (42.6 s).

## Durable star markers

- Added dedicated `pendant_marks` internal-flash partition `0xFE000..0x100000`
  (8 KiB carved from unused nRF70-patch region in the moment overlay; loader map
  untouched). Module `firmware/moment/src/star_marks.c` writes fixed 64-byte
  `PNMARK1` records: `marker_seq`, `uptime_ms`, `session_id`, `star_index`,
  `frame_index` (elapsed/20 ms), `nearest_seq`, CRC32, readback-verified.
  Supports 128 records; full journal erases only marks partition and wraps.
- Shell command `marks list`; `PENDANT_CAP_ACT_WRITE_STAR` now writes a durable
  marker (button or shell tap) while holding the audio-capture/commit lock so
  star-marker flash I/O serializes with sealed-audio flash writes.
- Build: raw 502,128 B, signed 502,279 B, FLASH 502,128/827,226 B (60.70%),
  RAM 317,900 B / 440 KiB (70.56%), `imgtool verify` OK digest
  `b83041b1f1b79e42d230fa585503b5ca15fcf7b4a720f90d45dec5e0acfe19b9`; preserved
  artifact `build/moment-fw/moment.signed.bin`; build cache purged.

Hardware test (`build/moment-fw/star-marker-test-2026-12-18.log`):

```text
$ marks list
MARKS_COUNT count=0 slots=128
$ fsm tap
MOMENT_FSM: capture ev=1 act=1 state=MOMENT_REC ...
MOMENT_AUDIO: capture worker started segment_ms=2000
...
$ fsm tap
MOMENT_FSM: capture ev=1 act=3 state=MOMENT_REC stars=1 session=1
MOMENT_MARK: marker_seq=1 session=1 star=1 frame=128 uptime_ms=5862 nearest_seq=1 rc=0
MOMENT_STAR: count=1 session=1
...
$ fsm hold; ... state
STATE capture=IDLE storage=IDLE ... committed=2 ... audio_busy=0 audio_segments=2
$ marks list
MARK seq=1 slot=0 uptime_ms=5862 session=1 star=1 frame=128 nearest_seq=1 crc_ok=1
MARKS_COUNT count=1 slots=128
$ reboot
(reboot disconnect; re-open shell)
$ marks list
MARK seq=1 slot=0 uptime_ms=5862 session=1 star=1 frame=128 nearest_seq=1 crc_ok=1
MARKS_COUNT count=1 slots=128
```

Durable marker survived reboot with identical fields/CRC; old plaintext slots
remain untouched by this test; sealed audio segments continue using slots ring.

## Continuous capture bench (3600 s, running in background)

Harness `tools/audio/moment_bench.py` starts one real capture session
(`fsm tap`), continuously drains serial logs, sends a durable star every 60 s
(`fsm tap`), polls `state` every 300 s, then `fsm hold` finalizes the last
segment and logs final state, `marks list`, `sealed list`, summary JSON.

```sh
.venv/bin/python tools/audio/moment_bench.py --seconds 3600 \
  --star-every 60 --state-every 300 \
  --log build/moment-fw/bench-60min-2026-12-18.log
```

Started in background at 2026-12-18 ~13:59 local (PID 43427, shell job
`sh_288467c48001LEsGlp0jsvyPk6`), log
`build/moment-fw/bench-60min-2026-12-18.log`. First lines confirmed clean
baseline (`capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF stars=0 ... 
audio_busy=0 audio_segments=0`), `fsm tap` started `MOMENT_REC`, capture worker
started and first `BEGIN_SEGMENT` entered `ACQUIRING plaintext=1 inv_ok=1`
with `MOMENT_UX=MOMENT_GREEN_SOLID`.

**Status at last update: IN PROGRESS** (60-minute duration; do not open a
second device shell while bench holds `PendantShell` lock). Pass criteria for
finalization: `final_state` has `fault=0`, `dropped=0`,
`plaintext_committed=0`, `audio_busy=0`; `audio_segments` reflects continuous
2 s segments for the full hour; `BNECH_SUMMARY`/log shows zero capture/commit
errors; durable marker count increases with each star sent; `sealed list` shows
encrypted `flags=2` ring entries. Final result will be appended when the
background job completes.
