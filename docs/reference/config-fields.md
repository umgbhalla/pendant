# Config fields — definitive reference (stock fw 1.1.5, our unit)

Every field from `config list` on our unit, mapped to its BLE command, protobuf field number, handler address (from our binary RE), type, default, exact firmware effect, and interactions. Settable probe-free over the USB shell (`pendant.py config set <field> <value>`) or over BLE via the listed command tag. Quick how-to + recipes: [firmware-mods.md](firmware-mods.md). Command dispatch + handlers: [firmware-re-static.md](firmware-re-static.md). Wire schema: [ble-protocol.md](ble-protocol.md).

Each `config set` prints `{old,new}` = the firmware confirming it applied. All reversible unless noted. Live-verified 2026-12-17: manual beamforming + direction set and reverted cleanly.

## SetDebugFeatures group (BLE tag 16, handler `0x20660` / `0x77EA0`; applies via `0x20D78` + `0x232B0`; saved to settings)
The `82 01` protobuf message. Bools are fields 1–4, 6–9; field 5 is a one-byte stored enum (beamform direction); field 10 (omni_skip_beamforming) exists in the later schema but is **absent** in 1.1.5. The same descriptor is echoed back inside DeviceInfo (tag 14 → field 13).

| config field | tag16 field | type | default | firmware effect | produces (AudioData field) |
|---|---|---|---|---|---|
| `should_output_raw_omni_data` | 1 raw_omni | bool | false | emit the **raw omnidirectional mic** stream, unprocessed | `1 pcm_omni` (raw bytes) |
| `should_output_raw_pdm_data` | 2 raw_pdm | bool | false | emit **raw PDM** bitstream straight off the mic hardware | `1 pcm_omni`-class raw PDM |
| `should_output_uncompressed_beamforming` | 3 raw_beamforming | bool | false | beamformed audio **without Opus** | `3 pcm_beamforming` (raw PCM) vs normal `4 codec_beamforming_data` |
| `should_output_manual_beamforming` | 4 manual_beamform | bool | false | take **manual control** of beam steering (pairs with direction) | `7 pcm_manual_beamforming` / `5 codec_manual_beamforming_data` |
| `beamforming_direction` | 5 BeamformDirection | 1-byte enum | 0 | **steer the mic array** to a fixed direction (needs manual_beamform) | affects `2 pcm_directional` |
| `should_store_raw_mic_data` | (capture-config) | bool | false | persist raw mic to flash (NAND) | **fills NAND faster** |
| `allow_recording_on_usb` | 6 allow_recording_on_usb | bool | false | keep the mic **recording while on USB** (normally USB = idle) | mic live on USB |
| `show_vad_status_led` | — | bool | false | LED reflects voice-activity-detect state | — |
| `show_debug_led` | 9 show_debug_led | bool | false | debug LED on | — |
| (not exposed in shell) | 7 print_stopwatch | bool | — | firmware prints timing to the shell log | shell log |
| (not exposed in shell) | 8 print_ble_conn_info | bool | — | firmware prints BLE connection params to the log | shell log |

**Audio-stream shape (StorageBufferMsg → FlashPage → AudioData):** normal path is `4 codec_beamforming_data` = 16 kHz mono Opus, 20 ms frames. The raw toggles above switch the device to emit `1 pcm_omni` / `2 pcm_directional` / `3 pcm_beamforming` / `7 pcm_manual_beamforming` as raw PCM/PDM instead — bigger, unprocessed, what you want for your own DSP.

## Capture gating / timing
| config field | BLE tag | type | default | effect |
|---|---|---|---|---|
| `vad_threshold_ms` | 24 SetVADThreshold | uint32 ms | 5000 | voice-activity gate: silence longer than this stops capture. **Minimum 1000**; the handler rejects <1000 and **reboots on the accepted path** (`0x207BA`). Lower = captures more aggressively. |
| `sync_mode` | DeviceStatus field 6 (PendantSyncMode) | enum | 1 | how audio leaves: **0 OFF, 1 BLE_BATCH, 2 BLE_REALTIME, 3 WIFI**. 3 is a dead stub on our unit (nRF7002 unbound, tags 19/23 are no-ops). |

## Cloud / upload (leave empty for local-only)
| config field | BLE tag | type | effect |
|---|---|---|---|
| `server_name` | 22 SetServerInfo field 1 (url) | string | upload server URL (empty = none) |
| `port_num` | 22 SetServerInfo field 2 (port) | string | upload server port |
| `upload_method` | — | enum | `STREAM` (default) etc. — how audio is pushed |
| `upload_period_sec` | — | uint | batch upload period (default 300) |
| `ingest_token` | 9 SetIngestToken field 1 | string | cloud ingest auth token (empty = none) |

## Housekeeping
| config field | BLE tag | type | default | effect |
|---|---|---|---|---|
| `led_brightness` | 26 SetLEDBrightness | uint32 | 78 | LED brightness, 0–100 |

## Related commands (not config fields, but act on the same state)
- **17 StartRecording / 18 StopRecording** (`0x…`): mic on/off like the button. (limitful wrongly claims no pause command exists — it's tags 17/18.)
- **21 GetDeviceStatus** → DeviceStatus reply (battery, storage, recording state, VAD level, sync mode).
- **14 GetDeviceInfo** → DeviceInfo (device_id, serial, fw ver, wifi_mac, ble_mac, flash-page range, battery, **audio_encryption_pub_key**, factory_reset_id, and an echo of SetDebugFeatures).
- **DESTRUCTIVE** (never without explicit go): 7 delete-pages, 10 FactoryReset, 25 ClearPendantStorage, 15 Unpair, 27 ShippingMode.

## Persistence note
These fields are saved to the settings partition, so they survive reboot (it's config, not a firmware image). Replacing the firmware *image* to survive a power cycle still needs a one-time SWD probe — see [UNLOCK-ROADMAP.md](../archive/exploit/UNLOCK-ROADMAP.md). Behaviour via these fields, though, is fully owner-controlled here with no probe.
