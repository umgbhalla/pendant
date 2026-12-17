# Stock BLE envelope + StorageBufferMsg/RealTimeAudioData audio framing — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.
Host: macOS Bluetooth with local `.venv` `bleak` + generated protobuf bindings
from `refs/jonathan-tipper__pendant-local/src/pendant_client/proto/`.

## Implementation

`build/custom-fw/src/src/ble.c` now implements the stock Limitless BLE protocol
over the existing open GATT service (`632de001` service, `632de002` write,
`632de003` notify, MTU 247):

- **Incoming envelope:** every GATT write is parsed as
  `BLEMessageFromNativeToPendant` (`index=1`, `ble_fragment_seq=2`,
  `num_fragments=3`, `payload=4`). Fragments are accumulated by message index
  in a 512-byte buffer and the reassembled bytes are decoded as
  `ServerCommandMsg`. Parsed commands: `RequestData` (request_id/do_not_ack),
  `SetCurrentTime`, `DeleteFlashPage` (ack index recorded), and
  `DownloadFlashPages` (batch/realtime flags). Unknown commands are skipped
  without error.
- **Outgoing envelope:** outgoing `PendantAllMsg` protobufs are split into
  `BLEMessageFromPendantToNative` fragments (index monotonic, fragment payload
  sized from the negotiated ATT MTU minus wrapper overhead) and sent as
  notifications; `-ENOMEM`/`-EAGAIN` from `bt_gatt_notify` is retried with
  backpressure.
- **Batch audio:** `DownloadFlashPages{batch=1,realtime=0}` wakes a dedicated
  2560-byte-stack `ble_tx` worker. The worker scans the 5-slot internal-flash
  segment store (`segment_store_init/list`), builds each stored plaintext
  segment with `micsync_build_segment()` (stock `PendantAllMsg.storage_buffer`
  → `StorageBufferMsg{ingest_type=2, session=1, run=1, seq, index,
  flash_page}` → `FlashPage` storage-session start/stop chunks plus
  `PendantAudioData{codec_beamforming_data, num_frames=1}` chunks), and streams
  all fragments. `DeleteFlashPage` only records the ack; it does not erase the
  local segment store.
- **Live audio:** `DownloadFlashPages{batch=0,realtime=1}` wakes the same
  worker, which repeatedly runs the existing 1 s bounded Opus stream job and
  wraps each packet with `micstream_build_realtime_message()` (stock
  `PendantAllMsg.real_time_audio_data`: `stream_id=1`, `first_frame_index`,
  `ts_ms`, 60-byte `opus_packet`, packed `frame_sizes=[320]`) in the stock
  envelope. `DownloadFlashPages{0,0}` or disconnect stops streaming.
- `blestatus` now also reports `rx_frags`, `rx_cmds`, `rx_errors`, `mode`,
  `tx_index`, `tx_frags`, `pages`, `rt_frames`, `last_ack`, `last_rid` and
  `time_ms` for on-device verification.

Shared protobuf builders were factored into `audio_proto.h`
(`micsync_build_segment`, `micstream_build_realtime_message`) so USB and BLE
transports generate identical stock wire messages. No generic shell commands
or loader changes were added.

## Build and upload

- Raw app: **824,764 B** (`0xC95BC`), CRC32 `0x8d51574d`, sha256
  `e61d7b14a17e7332f55ceb1b29ca3820b952a67ea3e912b72ce22ea607fa97b0`.
- Signed app: **824,916 B**, CRC32 `0x488bfcb1`, sha256
  `c097b58374e89f51ca3c1f4dfb88b5284c2815c644b5be1953d591a540045b50`;
  `imgtool verify` passes (digest
  `f12349b57835dfbb4775f6bd1a46fec3772c251772f2f7b13a6dbed3e28583bc`).
- Linker footprint: **FLASH 824,764 / 827,226 B (99.70%, 2,462 B free)**;
  **RAM 448,640 / 450,560 B (99.57%, 1,920 B free)**.
- Loader unchanged: 53,672 B, sha256
  `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`.
- Flashed via app shell `recovery` → loader CDC recovery `2FE3:0110`:
  `build/custom-fw/update-app-ble-proto-2026-12-18.log` shows 824,916 B uploaded
  in 70.0 s, reset response `{'op': 3, 'group': 0, 'id': 5, 'rc': 0}`.

## Hardware test (`bleak`, stock envelope + audio protobufs)

Host script: `build/custom-fw/ble-proto-bleak-test.py`. Log:
`build/custom-fw/ble-proto-bleak-test-2026-12-18.log`:

```text
found 6145FE8C-D5D1-A51B-A2B1-A68ED7961235 Pendant
connected= True mtu= 247
send SetCurrentTime (1, 17, 1)
send SetDeviceName(300B) multi-fragment (2, 314, 2)
send DownloadFlashPages batch (3, 12, 1)
BATCH_MSGS 1
  STORAGE env_idx=1 frags=6 raw_len=1164 ingest=2 session=1 run=1 seq=1 index=1 page_len=1148 chunks=18 audio=16 packets=16 pkts_len60=16 toc_celt=16 num_frames=[1, 1]
BATCH_OK= True
send DeleteFlashPage(1) (4, 12, 1)
send DownloadFlashPages stop (5, 10, 1)
send DownloadFlashPages realtime (6, 12, 1)
RT_MSGS 13
  RT[0] env_idx=2 frags=1 raw_len=76 stream=1 first=0 ts=46419 opus_len=60 toc=0xb8 sizes=[320]
  RT[1] env_idx=3 frags=1 raw_len=76 stream=1 first=1 ts=46439 opus_len=60 toc=0xb8 sizes=[320]
  RT[2] env_idx=4 frags=1 raw_len=76 stream=1 first=2 ts=46459 opus_len=60 toc=0xb8 sizes=[320]
  RT[3] env_idx=5 frags=1 raw_len=76 stream=1 first=3 ts=46480 opus_len=60 toc=0xb8 sizes=[320]
  RT[11] env_idx=13 frags=1 raw_len=76 stream=1 first=11 ts=46639 opus_len=60 toc=0xb8 sizes=[320]
  RT[12] env_idx=14 frags=1 raw_len=76 stream=1 first=12 ts=46660 opus_len=60 toc=0xb8 sizes=[320]
RT_OK= True
send DownloadFlashPages realtime stop (7, 10, 1)
RT_AFTER_STOP_MSGS= 0
RAW_FRAGS= 24
envelope_frag_msgs= 14
BLE_TEST_RC= 0
SHELL blestatus: BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=8 last_len=18 last_first=0x08 notifies=24 notify_rc=0 rx_frags=8 rx_cmds=7 rx_errors=0 mode=0 tx_index=19 tx_frags=24 pages=1 rt_frames=18 last_ack=1 last_rid=1007 time_ms=1797549525296
FINAL_RC= 0
```

What this proves on hardware:

- The host's 314-byte `SetDeviceName` command split into two
  `BLEMessageFromNativeToPendant` writes was reassembled (`writes=8`,
  `rx_frags=8`, `rx_cmds=7`, `rx_errors=0`).
- `DownloadFlashPages{batch=1,realtime=0}` caused the stored plaintext seq1
  segment (`0xDE000`) to be emitted as a stock 6-fragment
  `PendantAllMsg.storage_buffer` message. The generated `server_pb2` and
  `flash_page_pb2` bindings parsed it as `ingest_type=2`, session/run 1,
  seq/index 1, 1148-byte FlashPage with 18 chunks (storage-session start, 16
  audio chunks, storage-session stop) and 16 valid 60-byte CELT Opus packets
  (TOC bit `0x80`, TOC `0xb8`, `num_frames=1`). This matches the USB `micsync 1`
  output (`MICSYNC_PAGE 1 1 1164 16`).
- `DownloadFlashPages{0,1}` caused live `PendantAllMsg.real_time_audio_data`
  notifications with generated protobuf decoding: `stream_id=1`, monotonic
  `first_frame_index` 0..12, ~20 ms `ts_ms` spacing, 60-byte Opus packets, TOC
  `0xb8`, `frame_sizes=[320]`, each wrapped in its own
  `BLEMessageFromPendantToNative` fragment.
- `DeleteFlashPage(1)` was parsed (`last_ack=1`) and `DownloadFlashPages{0,0}`
  stopped both modes: no `RealTimeAudioData` messages arrived after the stop
  drain, and the device finished `mode=0`.

## Reboot persistence and regression

After `kernel reboot cold` (`build/custom-fw/ble-proto-reboot-regression-2026-12-18.log`):

```text
BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=0 ... rx_errors=0 mode=0 ... pages=0 rt_frames=0
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470 hash=589d3a74 rc=0
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
MICSEGMENT_ENTRY slot=0 seq=1 kind=1 frames=15 packets=16 samples=4800 ... flash_offset=0x0de000 crc_ok=1
MICSYNC_PAGE 1 1 1164 16
MICSYNC_DONE pages=1 packets=16 skipped=0 errors=0 rc=0
WLANSCAN_DONE results=14 scan_status=0 scan_done=1 wait_rc=0 rc=0
```

The full host BLE test was then rerun after reboot
(`build/custom-fw/ble-proto-bleak-test-reboot-2026-12-18.log`):

```text
found 6145FE8C-D5D1-A51B-A2B1-A68ED7961235 Pendant
connected= True mtu= 247
BATCH_MSGS 1
  STORAGE env_idx=1 frags=6 raw_len=1164 ingest=2 session=1 run=1 seq=1 index=1 page_len=1148 chunks=18 audio=16 packets=16 pkts_len60=16 toc_celt=16 num_frames=[1, 1]
BATCH_OK= True
RT_MSGS 13
  RT[0] env_idx=2 frags=1 raw_len=75 stream=1 first=0 ts=10834 opus_len=60 toc=0xb8 sizes=[320]
RT_OK= True
RT_AFTER_STOP_MSGS= 0
BLE_TEST_RC= 0
SHELL blestatus: ... connected=0 ... rx_frags=8 rx_cmds=7 rx_errors=0 mode=0 tx_index=19 tx_frags=24 pages=1 rt_frames=18 last_ack=1 last_rid=1007 time_ms=1797549548546
FINAL_RC= 0
```

The stock BLE envelope and both audio framing paths survive app-core reboot and
coexist with the nRF7002 RPU patch/system-mode scan and the durable audio store.

## Notes / remaining

- The GATT transport remains open (no SMP/bonding/encryption); the stock
  `632de002` bond requirement is not yet enforced locally.
- `DeleteFlashPage` does not erase the local segment store; batch mode re-streams
  all stored pages on each request.
- Recipient-key enrollment UX and mapping HPKE `kind=2` containers to stock
  AES-GCM `EncryptedBytes` remain future work.
- Wi-Fi WPA2 association + DHCP + `wlanudp` local transport remains blocked on
  owner-provided test AP SSID/passphrase or hotspot.
