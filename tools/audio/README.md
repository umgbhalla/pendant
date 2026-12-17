# Decode Pendant recordings locally

Run from the repository root. The decoder uses PyAV in the project `.venv` when available and falls back to an installed `ffmpeg` on `PATH`. It writes a new 16 kHz mono WAV with signed 16-bit PCM.

## Decode and play

Pass Limitful's `pendant.db` from its data directory (`~/Limitful` by default), or use the recording database already under `dumps/verify/` on this machine. The decoder reads `pages.raw` in `pages.id` order and opens the database read-only.

```sh
.venv/bin/python tools/audio/decode.py dumps/verify/pendant.db -o dumps/verify/decoded.wav
afplay dumps/verify/decoded.wav
```

For a raw dump, pass one serialized FlashPage per file in playback order. If the dump retains the reassembled `PendantAllMsg` around each page, add `--pendant-message`. In that mode each file holds one complete message after BLE fragment reassembly.

```sh
.venv/bin/python tools/audio/decode.py dumps/page-001.pb dumps/page-002.pb -o dumps/recording.wav
.venv/bin/python tools/audio/decode.py --pendant-message dumps/message-001.pb -o dumps/message.wav
```

The tool joins the stored audio in order. It ignores status and recording markers and leaves out time gaps between recorded packets. Encrypted audio produces an error. Use a new output path for each run.

## Frame format

`DownloadFlashPages` responses put serialized `FlashPage` bytes in `PendantAllMsg` field 2 (`StorageBufferMsg`), field 6 (`flash_page`). The FlashPage contains repeated `Chunk` messages in field 3. A chunk contains `PendantAudioData` in field 2. The normal Opus packet is in audio field 4, with field 5 used when manual beamforming supplies the only packet. Protobuf length prefixes give the packet boundaries.

Each packet carries 20 ms of mono Opus audio, which yields 320 samples at 16 kHz. The usual first byte is `0xb8` for one CELT wideband frame. The files contain raw Opus packets. The FFmpeg fallback wraps those packets in temporary Ogg Opus using Limitful's writer.

See [BLE protocol sections 6–8](../../docs/ble-protocol.md#6-flash-page--storage-format) and [Limitful's Ogg writer](../../vendor/limitful/src/limitful/ogg.py).
