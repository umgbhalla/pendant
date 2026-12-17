# Local Opus encoding of live PDM microphone audio — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **Codec:** pinned unmodified Opus 1.6.1 fixed-point source (`libopus 1.6.1-fixed`)
  from `refs/COREkunas__RePendant/third_party/opus-1.6.1`, integrated via
  `build/custom-fw/src/opus.cmake`:
  - `OPUS_FIXED_POINT`, `OPUS_ASSERTIONS`, `OPUS_HARDENING`,
    `OPUS_STACK_PROTECTOR`, `OPUS_VAR_ARRAYS`, `OPUS_DISABLE_INTRINSICS=ON`;
  - inline Thumb DSP macros (`OPUS_ARM_INLINE_ASM/EDSP/MEDIA=1`) with
    `-mcpu=cortex-m33 -mthumb -mfloat-abi=soft`;
  - `-O3` per-source override on the pinned codec C units (verified in
    `compile_commands.json`: final optimization flags `-Os -O3`), plus
    `-fno-fast-math -fno-strict-aliasing -fstack-usage -UNDEBUG`;
  - `OVERRIDE_celt_fatal`/SILK fatal redirect to `celt_fatal` in
    `src/opus_fatal.c`, which cold-reboots and never logs codec pointers;
  - app Kconfig adds `CONFIG_STACK_CANARIES_STRONG=y` and
    `CONFIG_ENTROPY_GENERATOR=y` (selects `CONFIG_ENTROPY_CC3XX=y`); `CONFIG_LOG=n`,
    `CONFIG_FPU=n`, `CONFIG_SMP=n`.
- **Encoder worker:** `build/custom-fw/src/src/micaudio_opus.c` uses a dedicated
  **64 KiB** Zephyr thread stack (`opus_worker`) because fixed-point Opus uses
  large VLA stack scratch. Encoder state is a static 32 KiB union sized from
  `opus_encoder_get_size(1)`; no Opus heap allocation or `opus_encoder_create()`.
  Encoder state and packet scratch are wiped at the end of every capture.
- **Codec settings:** 16 kHz, mono, 24 kbit/s CBR, complexity 3, VBR=0, DTX=0,
  signal=voice, in-band FEC=0, packet-loss=0. Packet framing is verified with
  `opus_packet_get_nb_samples()==320`, `opus_packet_get_nb_channels()==1`, and
  `opus_packet_parse()>0`; 60-byte packet size is enforced.
- **Profiles:** default is **CELT low-delay** (`profile=2`,
  `OPUS_APPLICATION_RESTRICTED_LOWDELAY`, lookahead 40) — real-time capable at
  ~13.8 ms/frame. Optional `voip` (`profile=1`, `OPUS_APPLICATION_VOIP`, lookahead
  104) produces valid/decodeable 60-byte packets, but at complexity 3 takes
  ~81 ms/frame on this core and is not real-time (capture reports `-ETIMEDOUT`).
- **Shell command:** `micaudio_opus [duration_ms 20..2000 step 20] [celt|voip] [dump]`.
  Capture uses the existing safe PDM sequence in `micaudio.c` (rail off configure →
  rail on 50 ms → PDM start → bounded 320-sample/640-byte blocks → encoder callback
  → STOP/zero-rate disable/drain/scrub → rail off). `dump` emits each 60-byte
  packet hex after capture/cleanup, never while the PDM clock/rail is active.
- **Final signed app:** 326,567 B (`0x4fba7`), sha256
  `4ffa1ea42b3b00e96d6a9a94d07ec9c4d843dcaddc63a09fc095fabd5b90d735`,
  CRC32 `0x39f59898`, imgtool validated (digest
  `d3b17b1ca6e3075528fc95e00add9abb48d8e992766a852eddd2614a18559840`);
  raw app 326,416 B sha256 `74eab02b9dc39aa584ec3444f3d4aa8075788503fe0183ecc616a4eef6b4d7d7`;
  loader unchanged 53,672 B (`fee2b4dc…d010`). Flashed via our loader recovery
  image 0 in 26.8 s (`build/custom-fw/update-app-opus-final-2026-12-18.log`).

## Hardware verification (USB shell, final flashed build)

```text
uart:~$ help
  ...
  micaudio       : Capture local PDM microphone samples and print summary
  micaudio_opus  : Capture local PDM audio and encode Opus 1.6.1 fixed-point
                   packets (default: CELT low-delay)
  netstatus      : Show net-core IPC heartbeat and PCD/SPU status
  netupdate      : Flash embedded own net-core image via PCD and restart net core
  recovery       : Reboot into our loader USB serial recovery (2FE3:0110)

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=23; pcd=0x00000000; extdomain=0x00000012

uart:~$ micaudio 200
MICAUDIO samples=3200 nonzero=3197 sat=16 min=-32765 max=32767 mean_abs=8624 rms=11793 cleanup=0 power_off=1
MICAUDIO_FIRST 0 0 0 -1 -3 60 56 118

uart:~$ micaudio_opus 200
MICAUDIO_OPUS profile=2 lookahead=40 frames=10 samples=3200 nonzero=3197 sat=12 min=-32765 max=32767 pkt_min=60 pkt_max=60 pkt_total=600 hash=0x6f0d2711 cleanup=0 power_off=1 enc_avg_us=13763 enc_max_us=13977 rc=0 codec_rc=0

uart:~$ micaudio_opus 1000
MICAUDIO_OPUS profile=2 lookahead=40 frames=50 samples=16000 nonzero=15997 sat=13 min=-32765 max=32767 pkt_min=60 pkt_max=60 pkt_total=3000 hash=0x30c65442 cleanup=0 power_off=1 enc_avg_us=13824 enc_max_us=14373 rc=0 codec_rc=0
```

A 2000 ms capture on the same CELT path also completed with `frames=100
samples=32000 pkt_total=6000 rc=0 codec_rc=0 cleanup=0 power_off=1`.

`micaudio_opus 200 dump` emitted 10 60-byte packets
(`hash=0x9b6d08ec`, `rc=0`, `cleanup=0`, `power_off=1`). Host-side validation used
macOS `libopus 1.6.1` via ctypes:

- FNV-1a hash recomputed from the 10 hex packets matched `0x9b6d08ec`;
- `opus_decode` returned **320 samples for every packet** (10/10), total **3200**
  decoded samples matching device `samples=3200`;
- decoded PCM was non-silent (`rms=7894`, `min=-31608`, `max=32767`), proving the
  live microphone audio survived PDM → Opus packetization → host decode.

Cleanup reported `cleanup=0 power_off=1` on every capture, and the own net-core
`NET1` heartbeat remained active after the audio work.

Remaining local audio work: protobuf/segment framing, durable flash/NAND storage,
and local streaming/transport. Remaining phase-2 subsystem: nRF7002 Wi-Fi.
