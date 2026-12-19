# Firmware behaviour mods — SetDebugFeatures over USB (probe-free, reversible)

Modify how the stock firmware captures and behaves, live, over the USB shell (`/dev/cu.usbmodem101`) — no probe, no flash write, no exploit. These are the vendor's own `SetDebugFeatures` (BLE tag 16, handler `0x20660`) config fields, settable with `config set`. Proven on fw 1.1.5 on 2026-12-17: `should_output_manual_beamforming false→true` and `beamforming_direction 0→2` applied and reverted cleanly.

Each is reversible with `config set <field> <original>`. Set with:
```sh
.venv/bin/python tools/usb/pendant.py config set <field> <value>
.venv/bin/python tools/usb/pendant.py config get <field>        # one field at a time
.venv/bin/python tools/usb/pendant.py config list               # all fields + current values
```

## Capture / DSP (the interesting ones)
| field | values | effect | side effect |
|---|---|---|---|
| `should_output_raw_omni_data` | false/true | emit the raw omni mic stream (unprocessed) | changes capture stream |
| `should_output_raw_pdm_data` | false/true | emit raw PDM straight off the mic | changes capture stream |
| `should_output_uncompressed_beamforming` | false/true | beamformed audio without Opus compression | larger data |
| `should_store_raw_mic_data` | false/true | store raw mic to flash | **fills NAND faster** |
| `should_output_manual_beamforming` | false/true | take manual control of the beamformer | — |
| `beamforming_direction` | 0..N | **steer the mic array** (needs manual_beamforming) | — |
| `allow_recording_on_usb` | false/true | keep recording while plugged into USB | **mic is live on USB** |
| `vad_threshold_ms` | ms (min 1000) | voice-activity gate; lower = captures more | setting <1000 is rejected |

## Housekeeping
| field | values | effect |
|---|---|---|
| `led_brightness` | 0..100 | LED brightness |
| `show_debug_led` | false/true | debug LED |
| `show_vad_status_led` | false/true | LED reflects VAD state |
| `sync_mode` | 0 off, 1 BLE batch, 2 BLE realtime, 3 Wi-Fi(stub) | how audio leaves; 3 is dead (nRF7002 unbound) |
| `upload_method` / `upload_period_sec` / `server_name` / `port_num` / `ingest_token` | — | vendor cloud upload (leave empty for local-only) |

## Recipes
```sh
# raw PCM over USB (unprocessed mic), recording while plugged in:
pendant.py config set should_output_raw_pdm_data true
pendant.py config set allow_recording_on_usb true
# steer the array to direction 3:
pendant.py config set should_output_manual_beamforming true
pendant.py config set beamforming_direction 3
# revert everything:
pendant.py config set should_output_raw_pdm_data false
pendant.py config set allow_recording_on_usb false
pendant.py config set should_output_manual_beamforming false
pendant.py config set beamforming_direction 0
```

## Notes
- All reversible; a value read back after `config set` confirms it applied (the set prints `{old,new}`).
- Raw capture + `allow_recording_on_usb` means **the mic is actively capturing** — owner's device, owner's call; mind local recording-consent law if others are present.
- This is behaviour/config modification, not firmware replacement. Replacing the firmware image to survive a power cycle still needs a one-time SWD probe (see [UNLOCK-ROADMAP.md](../archive/exploit/UNLOCK-ROADMAP.md), [spu-flash-lock-findings.md](../archive/exploit/spu-flash-lock-findings.md)). Runtime behaviour, though, is fully yours here.
