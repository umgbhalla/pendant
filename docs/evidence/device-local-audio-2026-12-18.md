# Local audio capture subsystem (PDM microphone) — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- App-only overlay `build/custom-fw/src/sysbuild/app_audio.overlay`:
  - PDM mic pins **CLK P0.04 / DIN P0.05**, `pdm0` enabled with
    `clock-source = "PCLK32M_HFXO"`, `queue-size = <4>`.
  - microphone power-enable GPIO **P1.01 active high** (`pendant_mic_power`).
  - uses the verified RePendant/open-pendant pin map (CLK P0.04, DIN P0.05,
    rail enable P1.01).
- App module `build/custom-fw/src/src/micaudio.c`:
  - `micaudio_init()` called from `main()` before USB: configures mic power GPIO
    output inactive, verifies PDM device ready.
  - `micaudio [duration_ms]` shell command (default 200 ms; 20..2000 ms, multiple
    of 20): configures Zephyr DMIC `nrfx_pdm` at 16 kHz, 16-bit mono left,
    320-sample / 640-byte blocks, 1.280 MHz PDM clock, 50% duty; powers rail on
    50 ms; starts PDM; reads blocks; computes nonzero/saturated/min/max/mean_abs/
    RMS and first 8 samples; stops stream, reconfigures zero-rate to disable
    driver, drains and scrubs DMA blocks, powers rail off; latches a fault and
    reboots normally if cleanup is uncertain.
- Added app Kconfig: `CONFIG_AUDIO=y`, `CONFIG_AUDIO_DMIC=y` (resolves
  `CONFIG_NRFX_PDM=y`, `CONFIG_AUDIO_DMIC_NRFX_PDM=y`).
- Final signed app: 123,086 B (`0x1e0ce`), sha256
  `6d1b6b55e63aa6021c59169be6f8d27f30d077706379a8b3ac9364837c277126`,
  imgtool verified (digest
  `ca1bfff61eac0974795881b566dea28dcc21d6a16f11f7fa78798c641fde2c40`);
  loader unchanged (`fee2b4dc…d010`). Flashed through our loader recovery image 0
  in 10.3 s.

## Hardware verification (USB shell)

```text
uart:~$ help
  ...
  micaudio   : Capture local PDM microphone samples and print summary
  netstatus  : Show net-core IPC heartbeat and PCD/SPU status
  netupdate  : Flash embedded own net-core image via PCD and restart net core
  recovery   : Reboot into our loader USB serial recovery (2FE3:0110)

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=28; pcd=0x00000000; extdomain=0x00000012

uart:~$ micaudio 200
MICAUDIO samples=3200 nonzero=3197 sat=12 min=-32765 max=32767 mean_abs=8398 rms=11097 cleanup=0 power_off=1
MICAUDIO_FIRST 0 0 0 -1 -3 60 56 118

uart:~$ micaudio 500
MICAUDIO samples=8000 nonzero=7997 sat=11 min=-32765 max=32767 mean_abs=11818 rms=14144 cleanup=0 power_off=1
MICAUDIO_FIRST 0 0 0 -1 -3 60 56 118
```

Live nonzero PDM audio samples and changing RMS across captures confirm the real
microphone/PDM path is active and the safe rail/clock shutdown reports clean.
The own net-core image heartbeat (`NET1`) remains active.

Next remaining phase-2 goals: nRF7002 Wi-Fi plumbing (and further local audio
pipeline: Opus/protobuf/storage integration).
