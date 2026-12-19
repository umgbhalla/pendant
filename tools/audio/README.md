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

See [BLE protocol sections 6–8](../../docs/reference/ble-protocol.md#6-flash-page--storage-format) and [our Limitful fork's Ogg writer](https://github.com/umgbhalla/limitful/blob/main/src/limitful/ogg.py).

## Live USB microphone bridge

`pendant_mic.py` streams live audio from the full Pendant app over USB
(`micstream [ms]`, stock `RealTimeAudioData` protobuf), decodes the Opus
packets to 16 kHz mono PCM, and feeds a sink:

```sh
# decode + record WAV only
.venv/bin/python tools/audio/pendant_mic.py --seconds 2 --sink null --record build/live.wav

# raw s16le mono 16 kHz datagrams (20 ms / 640 B) to a local consumer
.venv/bin/python tools/audio/pendant_mic.py --seconds 5 --sink udp --udp-port 47800

# play through a CoreAudio output device (index from --list-devices)
.venv/bin/python tools/audio/pendant_mic.py --list-devices
.venv/bin/python tools/audio/pendant_mic.py --seconds 5 --sink coreaudio --coreaudio-device 5
```

On macOS, no loopback HAL driver is installed by default; route the UDP/FIFO
stream through a loopback device (e.g. BlackHole) if a system "virtual
microphone" input is needed. `--chunk-ms` ≤ 2000 loops `micstream` chunks to
reach `--seconds`; `--sink fifo --fifo PATH` writes raw PCM to an existing FIFO.

## Voice memo export + local transcript

`memo_export.py` pulls stored plaintext segments from the full app over USB
(`micsync [seq]`), reassembles the stock `FlashPage` envelopes, and writes
`memo.ogg` (Ogg Opus), `memo.wav` (16 kHz mono PCM), and `memo.md` (metadata +
local transcript). Transcription runs locally with `whisper-cli` and a local
GGML model (`~/.whisper-models/ggml-base.bin` by default, no network); pass
`--no-transcribe` to skip. An FFmpeg-filtered temporary analysis copy is used
for STT only; the exported WAV is untouched.

```sh
.venv/bin/python tools/audio/memo_export.py --out-dir build/memo-seq3 --seq 3
.venv/bin/python tools/audio/memo_export.py --out-dir build/memo-all --no-transcribe
```

Encrypted (`kind=2`) records are reported as skipped rather than misdecoded.

## Sealed container read + host HPKE Open

`sealed_read.py` reads an encrypted `OPNDES1` container from the clean
`firmware/moment` profile over USB (`sealed read <seq>`), opens RFC 9180 base
mode on the host with the local owner private key
(`build/custom-fw/hpke-recipient-2026-12-18.pem`, gitignored), validates the
OPNDOP1 plaintext, and optionally decodes to WAV/Ogg:

```sh
.venv/bin/python tools/audio/sealed_read.py --seq 4 \
  --out-wav build/moment-fw/seq4.wav --out-ogg build/moment-fw/seq4.ogg
```

The device keeps plaintext in RAM only; host decrypt/decode is verification,
not part of the capture path.
