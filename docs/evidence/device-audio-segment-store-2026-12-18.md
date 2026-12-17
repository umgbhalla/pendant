# Local OPNDOP1 segment framing + durable internal-flash storage — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **Segment framing** (`build/custom-fw/src/src/micaudio_opus.c`,
  `micsegment.c`):
  - Reuses the live PDM → Opus 1.6.1 fixed-point CELT low-delay pipeline
    (16 kHz mono, 24 kbit/s CBR, complexity 3, 60-byte packets, lookahead 40).
  - Serializes the RePendant-compatible **`OPNDOP1` plaintext segment format v1**:
    80-byte little-endian header + `(captured_frames + 1)` × 68-byte records
    (`u16 packet_bytes=60`, `u16 flush_flag`, `u32 packet_index`, 60-byte packet).
  - Appends one zero-PCM Opus flush packet for the 40-sample lookahead:
    `preskip=40`, `end_trim=280`, `valid_samples=captured_frames*320`,
    `codec_profile=2`; final record has `flush_flag=1`.
  - Default 200 ms capture produces 10 frames + 1 flush packet = 828-byte payload;
    maximum 2000 ms produces 100 frames + 1 flush packet = 6,948-byte payload.
  - Every packet is validated with Opus framing APIs and the built segment is
    structure-validated before persistence.
- **Durable flash store** (`build/custom-fw/src/src/segment_store.c`,
  `segment_store.h`):
  - App-only overlay `build/custom-fw/src/sysbuild/app_storage.overlay` shrinks
    `slot0_partition` to `0x14000..0x8FFFF` (`0x7C000` bytes max; linker enforces)
    and defines `pendant_storage` at **`0x90000..0xFFFFF`** (`0x70000` = 448 KiB,
    partition ID 2, 112 × 4 KiB pages) for the app only. The loader's flashed
    partition map is untouched and its binary remains `fee2b4dc…d010`.
  - Store geometry: **56 slots × 8,192 B** (2 pages each): 64-byte commit header
    (`PNDSEG01`, version 1, sequence, payload length, frames/packets/samples,
    profile/lookahead, payload CRC32, flags, created uptime ms, header CRC32) +
    up to 8,128 B payload.
  - Append order: scan headers for `max_seq` → next `seq=max_seq+1`, slot
    `= (seq-1) % 56` → erase 2 pages and verify all `0xFF` → write payload at
    slot+64 → read back and byte-compare → write CRC-protected header → read back
    and compare. An interrupted append leaves an invalid header and is ignored.
  - List/read scan 56 headers, verify payload CRC32 from flash, and `read` also
    validates the `OPNDOP1` header, every 68-byte record, Opus framing, CELT TOC,
    packet order and flush flag.
  - App Kconfig adds `CONFIG_FLASH=y`, `CONFIG_FLASH_MAP=y`,
    `CONFIG_FLASH_PAGE_LAYOUT=y` (`CONFIG_CRC=y` already present).
- **Shell commands:** `micsegment [ms]` (capture/encode/store),
  `micsegment list`, `micsegment read <seq> [dump]`.
- **Final signed app:** **333,927 B** (`0x51867`), sha256
  `9a7340adb291141a5c53d989d1131758ca8fc3bfc3d9419750689a493ce5db61`,
  CRC32 `0x2b346f24`, imgtool validated (digest
  `239a8c303199f7407d4c575323962ecde8ad5afd0293e652b4940d4651210fd0`);
  raw app 333,776 B sha256
  `b844099d4d36448a3783dff2166599ee4011995f31336f2440883ce750f708a6`;
  build RAM 340,068 / 450,560 B (75.48%), flash 333,776 / 507,738 B app slot.
  Flashed via loader recovery image 0 in 28.3 s
  (`build/custom-fw/update-app-segment-store-2026-12-18.log`).

## Hardware verification (USB shell)

```text
uart:~$ help
  ...
  micsegment     : Capture/encode/store OPNDOP1 Opus segments in durable flash
                   (micsegment [ms] | list | read <seq> [dump])
  netstatus      : Show net-core IPC heartbeat and PCD/SPU status

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=23; pcd=0x00000000; extdomain=0x00000012

uart:~$ micsegment list
MICSEGMENT_LIST count=0 max_seq=0 slots=56

uart:~$ micsegment 200
MICSEGMENT_STORED seq=1 slot=0 flash_offset=0x090000 frames=10 packets=11 samples=3200 payload_len=828 payload_crc=0xbc98e11a header_crc=0x1bb28813 flash_verify=1 structure_ok=1 cleanup=0 power_off=1 enc_avg_us=13824 rc=0

uart:~$ micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 frames=10 packets=11 samples=3200 payload_len=828 payload_crc=0xbc98e11a header_crc=0x1bb28813 created_ms=3767 flash_offset=0x090000 crc_ok=1
MICSEGMENT_LIST count=1 max_seq=1 slots=56

uart:~$ micsegment read 1 dump
MICSEGMENT_READ seq=1 slot=0 flash_offset=0x090000 frames=10 packets=11 samples=3200 payload_len=828 payload_crc=0xbc98e11a header_crc=0x1bb28813 flash_crc_ok=1 structure_ok=1 created_ms=3767
MICSEG_PKT 0 0 b87de33f5eaec997effc2d4aa551500135e22a2825a190cf8c0f23adda259c33d4aaba7cee855bcc9dd46de3b89d8297e5ad39d5aaa516eee8ea9456
...
MICSEG_PKT 10 1 b827ed72022750c9b662608a2028c00f220c252f6c9d46e183c1b84376a0d5cc28cc1a3b95967387e7f8592504378e2a3d2574b4b87ae1414b5251ad

uart:~$ micsegment 2000
MICSEGMENT_STORED seq=2 slot=1 flash_offset=0x092000 frames=100 packets=101 samples=32000 payload_len=6948 payload_crc=0x0df01f6e header_crc=0x6b2777c4 flash_verify=1 structure_ok=1 cleanup=0 power_off=1 enc_avg_us=13763 rc=0

uart:~$ micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 ... payload_len=828 ... flash_offset=0x090000 crc_ok=1
MICSEGMENT_ENTRY slot=1 seq=2 ... payload_len=6948 ... flash_offset=0x092000 crc_ok=1
MICSEGMENT_LIST count=2 max_seq=2 slots=56

uart:~$ micsegment read 2
MICSEGMENT_READ seq=2 slot=1 flash_offset=0x092000 frames=100 packets=101 samples=32000 payload_len=6948 payload_crc=0x0df01f6e header_crc=0x6b2777c4 flash_crc_ok=1 structure_ok=1 created_ms=7374
```

### Reboot durability proof

`kernel reboot` was issued over USB; the app re-enumerated as `2FE3:0111` and
printed its normal boot banner. Afterwards:

```text
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=23; pcd=0x00000000; extdomain=0x00000012

uart:~$ micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 frames=10 packets=11 samples=3200 payload_len=828 payload_crc=0xbc98e11a header_crc=0x1bb28813 created_ms=3767 flash_offset=0x090000 crc_ok=1
MICSEGMENT_ENTRY slot=1 seq=2 frames=100 packets=101 samples=32000 payload_len=6948 payload_crc=0x0df01f6e header_crc=0x6b2777c4 created_ms=7374 flash_offset=0x092000 crc_ok=1
MICSEGMENT_LIST count=2 max_seq=2 slots=56

uart:~$ micsegment read 1 dump
MICSEGMENT_READ seq=1 slot=0 flash_offset=0x090000 frames=10 packets=11 samples=3200 payload_len=828 payload_crc=0xbc98e11a header_crc=0x1bb28813 flash_crc_ok=1 structure_ok=1 created_ms=3767
MICSEG_PKT 0 0 b87de33f...
```

The pre-reboot and post-reboot `micsegment read 1 dump` outputs were
**byte-for-byte identical**. `micsegment read 2` also remained
`flash_crc_ok=1 structure_ok=1`. Writing a new segment after reboot continued
the log at `seq=3 slot=2 flash_offset=0x094000 payload_crc=0xe978ae2c
header_crc=0x450e51f3 flash_verify=1`, and `micsegment list` then reported
`count=3 max_seq=3` with all three entries `crc_ok=1`.

### Host-side stored-segment validation

The 11 packets emitted by post-reboot `micsegment read 1 dump` were parsed on
the laptop:

- Reconstructed canonical `OPNDOP1` payload = 80-byte header + 11 × 68-byte
  records (10 normal + 1 flush) = 828 bytes; `zlib.crc32` matched the device
  `payload_crc=0xbc98e11a`.
- Host `libopus 1.6.1` decoded every 60-byte packet successfully to 320 samples
  (11 × 320 = 3,520 samples); trimming `preskip=40` at the head and
  `end_trim=280` at the tail left exactly **3,200 valid samples** matching
  `frames=10 × 320`.
- Trimmed PCM was non-silent: `rms=8353`, `min=-31449`, `max=32767`.

This verifies live PDM capture → CELT Opus → `OPNDOP1` segment framing → durable
internal-flash write/readback verification → reboot persistence → host decode.

Remaining local audio work: transport/protobuf exchange (e.g. BLE sync), HPKE
encryption of stored segments, and local streaming. Remaining phase-2 subsystem:
nRF7002 Wi-Fi.
