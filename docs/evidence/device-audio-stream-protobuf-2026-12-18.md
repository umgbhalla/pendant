# Live local audio protobuf streaming over USB — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **Command:** `micstream [duration_ms 20..2000 step 20]` (default 200 ms)
  captures live PDM audio, encodes Opus on the existing 64 KiB worker, and
  streams one stock-schema protobuf message per 20 ms frame over USB CDC shell.
- **Wire schema:** every `MICSTREAM_PKT` line carries hex-encoded
  `limitless.server.PendantAllMsg` with oneof field 9
  `real_time_audio_data` = `limitless.real_time_audio.RealTimeAudioData`:
  - field 1 `stream_id` = 1
  - field 2 `first_frame_index` = monotonic packet index (0..N-1)
  - field 3 `ts_ms` = device uptime ms when the frame was encoded
  - field 4 `opus_packet` = 60-byte CELT Opus packet
  - field 5 `frame_sizes` = packed proto3 `[320]`
  - Uses the vendored `refs/jonathan-tipper__pendant-local/proto/server.proto`
    and `real_time_audio.proto` schema directly; host validated with the
    generated `pendant_client.proto.server_pb2` bindings.
  - Packet 0 emits an explicit proto3 zero varint for `first_frame_index=0`
    (legal protobuf, same style Omi emits; generated parser canonicalizes it on
    re-serialization).
- **Streaming concurrency:** `micaudio_opus.c` adds an async stream job whose
  encode callback pushes each encoded packet into a 16-entry `k_msgq` without
  blocking the PDM frame budget. The `cmd_micstream` shell thread drains the
  queue and prints `MICSTREAM_PKT` lines while capture/encode continues. Queue
  overflow returns `-ENOMEM` (hard error, no silent drop); normal safe PDM
  cleanup (`cleanup=0 power_off=1`) still runs.
- **Build:** signed app **361,947 B** (`0x585db`), sha256
  `769fb723f53f9d17079b9dd165492643e7246114108867b64b1bda1960ae70d5`,
  CRC32 `0x4aec0e7e`, imgtool validated (digest
  `d7772a66c49d2a02a506416bb0b7eff4c345819c6366a8bb7d8a16ab04f55437`);
  raw 361,796 B sha256
  `4a24dd7f9e25e4a1e16816dcf9229f9ce33cb4ef0e07b2a9526553d714eebfa0`;
  flash 361,796 / 507,738 B (71.26%), RAM 358,620 / 450,560 B (79.59%).
  Loader unchanged (`fee2b4dc…d010`). Flashed via loader recovery image 0 in
  30.7 s (`build/custom-fw/update-app-micstream-2026-12-18.log`).
- Shell serial rings increased to RX 256 B / TX 512 B for long commands and
  smoother stream output; prior flash segments remained intact.

## Hardware verification (USB shell, 1000 ms live capture)

```text
uart:~$ help
  ...
  micstream      : Stream live PDM->Opus audio as stock RealTimeAudioData
                   protobuf frames over USB
  micsegment     : Capture/encode/store OPNDOP1 Opus segments in durable flash
                   and HPKE-seal them ...
  netstatus      : Show net-core IPC heartbeat and PCD/SPU status

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=20; pcd=0xf103ce5d; extdomain=0x00000012

uart:~$ micsegment list
... seq=1..5 kind=1/2 all crc_ok=1 (5 records preserved)

uart:~$ micstream 1000
MICSTREAM_BEGIN stream_id=1 proto=PendantAllMsg.real_time_audio_data frames_expected=50
MICSTREAM_PKT 0 75 3906 320 4a490801100018c21e223cb87de33f5ac6f10c3bbab12f3929a9ec86cdf3b5079ddb267a0d6a55b97cf1f200d6ef5f9d8b64a907a111f862
MICSTREAM_PKT 1 75 3926 320 4a490801100118d61e223cb86dca3268035f47a1514a6db0658ef1ada9153dbb0c1b724f23f6dadcb2653318d918b555b381bdbbba42ea0f
...
MICSTREAM_PKT 49 75 4886 320 4a4908011031189626223cb87eb640b17bfc45b883e6694a8a2c9829a11008f21e0b2e1d91be3f23560ee84feb8233b9b9495b7d2b6aed78002409c9978b64786e0fdb90acaa382a02c002
MICSTREAM_DONE stream_id=1 frames=50 sent=50 samples=16000 elapsed_ms=1102 cleanup=0 power_off=1 enc_avg_us=13763 enc_max_us=14251 rc=0
```

Host received the 50 `MICSTREAM_PKT` lines **while the command was still running**:

- First packet line arrived 0.128 s after command start (after 50 ms rail settle +
  first 20 ms block/encode), last packet at 1.115 s, `MICSTREAM_DONE` 29 ms after
  the last packet; packet arrival span **0.988 s** for 1000 ms of audio.
- Median host receive interval **20.1 ms**; device `ts_ms` range **3906..4886**
  with median step **20 ms**.
- No drops: `frames=50 sent=50 samples=16000 rc=0`, `cleanup=0 power_off=1`,
  encode average 13,763 us / max 14,251 us per 20 ms frame.

## Host protobuf + libopus validation

Using the vendored generated `pendant_client.proto.server_pb2` parser on all 50
hex payloads:

```text
PROTOBUF STREAM OK: packets=50 noncanonical_zero_field_packets=[0] stream_id=1 indices=0..49 ts_ms_range=3906..4886 ts_step_median=20ms arrive_span=0.988s arrive_step_median=20.1ms begin_to_done=1.122s done_to_last=0.029s decoded_samples=16000 rms=4018 min=-31465 max=32767
```

- Every line parsed as `PendantAllMsg` with oneof
  `real_time_audio_data`; `stream_id=1`, `first_frame_index` exactly `0..49`,
  `ts_ms` matching the line tag, `frame_sizes=[320]`, 60-byte CELT TOC packet.
- Host `libopus 1.6.1` decoded all 50 packets to 50 × 320 = **16,000** samples
  matching device `samples=16000`; decoded PCM non-silent (`rms=4018`).

This covers live local **protobuf-framed streaming over USB**. Still
unimplemented: batch `FlashPage`/`StorageBufferMsg` protobuf sync transport,
BLE GATT transport (requires a net-core BLE controller image), and nRF7002
Wi-Fi bring-up.
