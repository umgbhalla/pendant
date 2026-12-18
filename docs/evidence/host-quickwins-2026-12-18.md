# Host quick wins — hardware-verified (2026-12-18)

Five host-first quick wins from the swarm synthesis were implemented and
exercised against the owned device over USB/BLE without firmware changes.
Device ran the clean **Pendant Power Monitor** build (`F6:CE:36:12:34:58`,
USB `2FE3:0112`) for telemetry/baseline tests, then the full **Pendant Own
App** build (`F6:CE:36:12:34:56`, USB `2FE3:0111`) for the live-audio and
memo-export tests (restored via loader `recovery` + `upload_app.py`, loader
unchanged).

## 1. `tools/host/pendantctl.py` — USB control / watch / JSON-RPC

```text
$ pendantctl.py status
[power-monitor] uptime=970.2s seq=484 cpu=0.0% net=9698 bat=4243mV 0mA
100% 27.05C valid=1 chg=0 ble_ready=1 adv=0 conn=0 mtu=0

$ pendantctl.py status --json
{ "battery": {"charging": 0, "current_ma": 0, "errors": 0, ...},
  "blestatus": {"addr": "F6:CE:36:12:34:58", "ready": 1, ...},
  "led": {"b": 0, "g": 0, "r": 0, "ready": 1},
  "netstatus": {"net1": true, ...}, "profile": "power-monitor", ... }
```

Verified: text status, parsed JSON, `watch --csv` samples, and line-delimited
JSON-RPC (`status`, `battery`, `led`) over `/dev/cu.usbmodem101`.

## 2. `tools/audio/pendant_mic.py` — live USB microphone bridge

Parses `MICSTREAM_PKT` (`PendantAllMsg.real_time_audio_data` → `opus_packet`),
decodes CELT Opus to 16 kHz mono s16 PCM, and streams to null/WAV/UDP/FIFO/
CoreAudio sinks; `--seconds` loops 2 s `micstream` chunks.

```text
$ pendant_mic.py --seconds 1.5 --chunk-ms 1000 --sink null --record live.wav
MICSTREAM_BEGIN ... frames_expected=50
live pkt=50 idx=49 ts_ms=207337 opus=60B pcm=640B elapsed=1.57s
MICSTREAM_DONE ... frames=50 sent=50 samples=16000 ... cleanup=0 power_off=1 rc=0
MICSTREAM_HOST_OK packets=75 samples=24000 duration_s=1.500 bytes=48000 sink=null

$ pendant_mic.py --seconds 0.6 --chunk-ms 600 --sink udp --udp-port 47801
MICSTREAM_HOST_OK packets=30 samples=9600 duration_s=0.600 bytes=19200
sink=udp datagrams=31
UDP_RX datagrams=31 bytes=19200 sizes=[32, 608, 640]

$ pendant_mic.py --seconds 0.4 --chunk-ms 400 --sink coreaudio --coreaudio-device 5
MICSTREAM_HOST_OK packets=20 samples=6400 duration_s=0.400 bytes=12800
sink=coreaudio    (ffmpeg AudioToolbox output exited rc=0)
```

Live capture with speech played through the LG ULTRAFINE monitor speakers
(AudioToolbox index 0) produced non-silent decoded PCM; after conditioning the
local STT recognized partial words of the test phrase
(`"Pick up the red mint with the food and eat it here."`), confirming the live
USB Opus path reaches a microphone-style PCM stream. The monitor speaker setup
is low-SNR for the pendant mic (mic power-on transient dominates the first
frame); transcript accuracy is not a hardware-quality claim. No loopback HAL
driver is installed on this Mac, so system-wide "virtual mic" injection needs
a loopback device (e.g. BlackHole) consuming the UDP/FIFO stream.

## 3. `tools/audio/memo_export.py` — stored memo → Ogg/WAV + Markdown

Pulls `micsync [seq]` pages, reassembles `PendantAllMsg` envelopes, validates
the packet count, extracts Opus packets, and writes `memo.ogg` (Limitful
`write_ogg_opus`), `memo.wav` (PyAV), and `memo.md` (metadata + local
`whisper-cli` transcript; encrypted `kind=2` records reported skipped).

```text
$ memo_export.py --out-dir memo-seq3 --seq 3
MEMO_EXPORT_OK pages=1 packets=101 samples=32320 duration_s=2.020 skipped=0
TRANSCRIPT_CHARS 7
# Transcript engine: whisper-cli (ggml-base.bin, local, 0.4s, filter=...)
# Transcript: [Music]

$ memo_export.py --out-dir memo-all --no-transcribe
MEMO_EXPORT_OK pages=3 packets=218 samples=69760 duration_s=4.360 skipped=0
```

For test speech played via the monitor speakers, the stored 2 s segment
(`micsegment 2000`, seq=3) decoded to WAV/Ogg and local STT emitted a
transcript marker (`[Music]`) rather than the spoken phrase at this low SNR;
the same local `whisper-cli` + `ggml-base.bin` transcribed the clean source
speech WAV exactly (`"Remember to pick up the red notebook before the meeting
at noon."`). So the export, protobuf/Opus decode, Ogg/WAV writers, and local
STT invocation are all verified; transcription quality is bounded by pendant
mic acoustic SNR, which stays a P0 hardware-truth item.

## 4. `tools/host/mqtt_bridge.py` — BLE telemetry → MQTT / Home Assistant

BLE connect to `632de011`, parse 32-byte telemetry packet, publish scalar
sensors + retained state + HA Discovery configs. Tested against the loopback
MQTT 3.1.1 test broker (`tools/host/mqtt_test_broker.py`) because no
Mosquitto/HA broker is installed.

```text
bridge connected to 25F2BF6C-C8C2-BC7B-8A55-F55723297E60 Pendant broker=127.0.0.1:18884
publish seq=520 soc=100% mv=4238 cpu=0.1% net=10423 published=17
publish seq=523 soc=100% mv=4238 cpu=0.0% net=10469 published=44
MQTT_BRIDGE_DONE published=45
```

Broker captured HA Discovery config topics (`homeassistant/sensor/.../config`,
`homeassistant/binary_sensor/.../config`) plus sensor, `telemetry`, `state`,
and retained `availability` messages (45 publishes total); wire logs:
`build/mqtt-test-broker-2026-12-18.log` / `.jsonl`,
`build/mqtt-bridge-test-2026-12-18.log` (gitignored).

## 5. `tools/host/power_baseline.py` — low-power regression checker

Validated against the two captured battery baselines (181 s and 132 s):

```text
PASS build/power-fw/battery-log-onbattery-3min-2026-12-18.csv
  samples=91 duration_s=180.61 cpu_max_permille=1 cpu_avg_permille=0.341
  net_hz=9.933 mv=4101->4093 slope_mv_per_min=-2.66 temp=29.75->26.95C
  charging_samples=0
PASS build/power-fw/battery-log-led-ab-2026-12-18.csv
  samples=67 duration_s=132.45 cpu_max_permille=1 cpu_avg_permille=0.09
  net_hz=9.989 mv=4209->4200 slope_mv_per_min=-4.08 temp=27.65->26.15C
  charging_samples=0
```

Exit code 0 = PASS, 1 = FAIL; JSON output available with `--json`.

## Vendor fork fix

`vendor/limitful` was previously committed as a plain copied snapshot. It is
now a real **git submodule** pointing at our fork
[`umgbhalla/limitful`](https://github.com/umgbhalla/limitful) (commit `4d38b11`,
parent `andreibondarev/limitful`, MIT): `.gitmodules` + gitlink replace the 139
tracked copies, `.gitignore` no longer hides `vendor/limitful/.github/`, and
README/CLAUDE/client-runbook/tools-audio docs reference the fork/submodule.
