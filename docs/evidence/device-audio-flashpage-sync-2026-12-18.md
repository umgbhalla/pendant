# Stored-page FlashPage/StorageBufferMsg protobuf sync over USB — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **Command:** `micsync [seq]` (no arg = all stored plaintext segments in
  ascending sequence; numeric arg = one segment).
- **Stock-schema wire format** (validated against the vendored
  `refs/jonathan-tipper__pendant-local/proto` definitions and generated
  `server_pb2`/`flash_page_pb2` bindings):
  - `PendantAllMsg.storage_buffer` (oneof field 2) containing:
    - `StorageBufferMsg.ingest_type = 2` (`DEVICE_INGEST_TYPE_BATCH`)
    - `session = 1`, `run = 1`, `seq = segment seq`, `index = segment seq`
    - `flash_page_error = 0`
    - `flash_page = serialized FlashPage`
  - `FlashPage`:
    - `absolute_timestamp_ms` and `boot_uptime_ms` = stored segment
      `created_uptime_ms`
    - chunks: storage-session start `Chunk.storage_status.did_start_storage_session=1`,
      one audio `Chunk` per `OPNDOP1` packet record
      (`time_offset_ms=i*20`, `Chunk.audio_data.codec_beamforming_data` = the
      60-byte Opus packet, `num_frames=1`, `codec_type=0`,
      `degree_of_arrival=0`), then storage-session stop
      `Chunk.storage_status.did_stop_storage_session=1`.
  - Every stored plaintext `OPNDOP1` segment is CRC-checked and framing/Opus
    validated before emission; all records (including the lookahead flush
    packet) are preserved in packet order. Encrypted `kind=2` HPKE containers
    are reported via `MICSYNC_SKIP <seq> <kind>` rather than mislabeled as
    stock AES-GCM chunks.
- **USB line protocol** (to avoid oversized shell lines):
  - `MICSYNC_BEGIN`
  - `MICSYNC_PAGE <seq> <index> <envelope_len> <packet_count>`
  - `MICSYNC_CHUNK <seq> <offset> <hex>` (48-byte chunks; host reassembles)
  - `MICSYNC_SKIP <seq> <kind>`
  - `MICSYNC_DONE pages=<n> packets=<n> skipped=<n> errors=<n> rc=<n>`
- **Build:** signed app **364,343 B** (`0x58f37`), sha256
  `67c4eb3572075f6f8abd903d2ef77f15b782e1f662aedfd0dc2fcec149c77968`,
  CRC32 `0x14441632`, imgtool validated (digest
  `03e048cd440adf02165425435c81147302485dcc4c900e676f3fd2b44ee16fdd`);
  raw 364,192 B sha256
  `a4f0acdc4df202c1ec06aede460f783dc79d72905a3ce103a9c5ff19c16118f0`;
  flash 364,192 / 507,738 B (71.73%), RAM 383,132 / 450,560 B (85.03%).
  Loader unchanged (`fee2b4dc…d010`). Flashed via loader recovery image 0 in
  30.8 s (`build/custom-fw/update-app-micsync-2026-12-18.log`).

## Hardware verification

```text
uart:~$ help
  ...
  micsync        : Sync stored plaintext OPNDOP1 segments as stock
                   FlashPage/StorageBufferMsg protobufs over USB

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=20; pcd=0x00000000; extdomain=0x00000012

uart:~$ micsegment list
... seq=1..5 kind=1/2 all crc_ok=1 (5 records preserved)

uart:~$ micsync
MICSYNC_BEGIN
MICSYNC_PAGE 1 1 809 11
MICSYNC_CHUNK 1 0 12a6060802100118012001280132990608b71d10b71d1a04620208011a421240223cb87de33f5eaec997effc2d4aa551
...
MICSYNC_PAGE 2 2 7199 101
...
MICSYNC_PAGE 3 3 809 11
...
MICSYNC_SKIP 4 2
MICSYNC_SKIP 5 2
MICSYNC_DONE pages=3 packets=123 skipped=2 errors=0 rc=0
```

`micsync 4` (an HPKE `kind=2` record) emitted
`MICSYNC_SKIP 4 2` / `MICSYNC_DONE pages=0 packets=0 skipped=1 errors=0 rc=0`.

## Host protobuf + libopus validation

The host reassembled all `MICSYNC_CHUNK` segments (contiguous offsets verified)
and parsed every envelope with the vendored generated
`pendant_client.proto.server_pb2.PendantAllMsg` and
`pendant_client.flash_page.parse_flash_page`:

```text
PAGE seq=1 envelope_len=809 flash_page_len=793 chunks=13 audio_chunks=11 packets=11 ts=3767 decoded_samples=3520 rms=8036
PAGE seq=2 envelope_len=7199 flash_page_len=7183 chunks=103 audio_chunks=101 packets=101 ts=7374 decoded_samples=32320 rms=3971
PAGE seq=3 envelope_len=809 flash_page_len=793 chunks=13 audio_chunks=11 packets=11 ts=5035 decoded_samples=3520 rms=8151
MICSYNC HOST OK: pages=3 total_audio_packets=123 total_decoded_samples=39360 seq1_packets_match_stored_OPNDOP1=True skipped_kind2=2
```

Checks performed:

- `PendantAllMsg.WhichOneof("content") == "storage_buffer"`; `ingest_type=2`,
  `session=1`, `run=1`, `seq=index=page seq`, `flash_page_error=0`.
- Each `FlashPage` has start marker chunk, exactly `packet_count` audio chunks
  (`num_frames=1`, `time_offset_ms=i*20`, no recording-button flags/encryption),
  and stop marker chunk.
- Page 1’s 11 extracted packets were **byte-identical** to the Opus packets in
  stored plaintext segment `seq=1` (`OPNDOP1`, CRC32 `0xbc98e11a`).
- Host `libopus 1.6.1` decoded all 123 carried packets (3 pages) to 39,360
  non-silent samples (11×320, 101×320, 11×320).

This covers stored-page protobuf sync transport over **USB**. The same
`StorageBufferMsg`/`FlashPage` messages are ready for a future BLE GATT
transport (needs a net-core BLE controller image). Remaining: BLE transport,
mapping HPKE `kind=2` containers to stock AES-GCM `EncryptedBytes` if desired,
and nRF7002 Wi-Fi bring-up.
