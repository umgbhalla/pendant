# Limitless Pendant BLE protocol (synthesized from community clients)

> **Stock protocol reference (not current product protocol).** Reconstructed mainly from fw 1.1.20/community clients; 1.1.5 caveats apply. Current product/data contracts: [architecture.md](../architecture.md), [kb-integration.md](../kb-integration.md).

Status: desk-research synthesis, 2026-12-17. Nothing here was re-verified against our desk unit (fw **1.1.5 0e21a768aec0**); nearly all hardware evidence in the refs is from fw **1.1.20** (some "1.1.x"). Treat field semantics as solid (they come from the decompiled Android app + firmware disassembly) and behavioural quirks as fw-1.1.20 observations.

Paths below are relative to /Users/zeus/hub/pendant/refs/.

Primary sources, in order of trust:
- jonathan-tipper__pendant-local/proto/*.proto — full schema reconstructed from the decompiled Android app (packages limitless.server / .shared / .common / .flash_page / .real_time_audio); a fork of MAkcanca/pendant-cli (fw 1.1.20, firmware disassembly: handler addresses like FUN_0000e668).
- nikivanoff__unwind/docs/HOW_IT_WORKS.md, docs/PROTOCOL.md, worker/protocol.py, worker/pendant_crypto.py — most hardware-observed quirks (fw 1.1.20, Windows).
- tinatsntx__pendant/docs/keeper-real-page-sync.md, docs/m3-iphone-trial.md — real page dumps, status windows, non-deleting download proof (iPhone).
- andreibondarev__limitful/src/limitful/{protocol,client}.py, docs/pendant.md — macOS pairing behaviour, USB shell observations.
- Golden TX vectors: tinatsntx__pendant/ios/PendantCore/Tests/PendantCoreTests/Fixtures/encoders.json (copied from Omi), andreibondarev__limitful/mobile/test/vectors.json.

---

## 1. GATT layout

| Service | Char | Props | Role |
|---|---|---|---|
| 632de001-604c-446b-a80f-7963e950f3fb (Limitless "audio" service; advertised) | 632de002-604c-446b-a80f-7963e950f3fb | write, write-without-response | TX: host -> pendant commands |
| | 632de003-604c-446b-a80f-7963e950f3fb | notify | RX: pendant -> host (all replies, pages, unsolicited status) |
| 8d53dc1d-1db7-4cd3-868b-8a527460aa84 | da2e7828-fbce-4e01-ae9e-261174997c48 | notify, write-without-response | **Zephyr mcumgr SMP** (standard Zephyr UUIDs). Seen in girlflip's GATT dump (CLAUDE.md §11 follow-up 3, pendant/config.py:22 mislabels it "Pendant Data Channel"); limitful docs/pendant.md also lists an SMP service. No client uses it. Likely BLE DFU/image-management path: an OTA route for our firmware and a security surface (check whether it requires the bond). |
| Nordic UART Service (6e400001-...) | — | — | limitful docs/pendant.md mentions NUS; no UUID captured in any repo. Unconfirmed. |
| 0x180A Device Information | — | — | **Absent** on fw 1.1.20 (tinatsntx docs/m2-protocol-review.md iPhone trial). cipioh download.py tries 0x2A26 and tolerates failure. Firmware version comes from DeviceInfoMsg instead. |

Advertising: name "Pendant" (also matched on "limitless"); advertises 632de001. Address is BLE random static (listen-app README: FD:04:D0:EB:84:88 needs ADDRESS_TYPE_RANDOM on Android). macOS gives a per-host CoreBluetooth UUID, not the MAC. A pendant already connected to a host does not advertise (unwind HOW_IT_WORKS §1).

ATT MTU: official app requests **498** (pendant-local src/pendant_client/__init__.py DESIRED_MTU; girlflip saw 498 negotiated on macOS). Fragment payload ~= MTU-30 (pendant-local ble.py) / maxWriteLen-27 (pcannons SyncEngine) / maxWriteLen-16 (lesslimitless PendantWire). Commands are tiny (<50 B), so TX fragmentation is rarely exercised; Omi always sends seq=0,count=1.

## 2. Pairing / bonding / security

- 632de002 writes require an **encrypted (bonded) link**. Unbonded writes fail with ATT error 0x05 Insufficient Authentication (Windows, pendant-local ble.py:405-430) / 0x0F "Insufficient Encryption" (limitful docs/pendant.md). Battery read does not require it.
- Pairing is LE "Just Works" (mag-pendant HARDWARE.md); no passkey. Bond is triggered by the first encrypted write: macOS shows a system pairing dialog and the pendant may drop the link meanwhile — limitful client.py __aenter__ loops connect -> subscribe -> SetCurrentTime with response=True until it stops failing (PAIRING_TIMEOUT_S=60, retry 2 s, 1 s settle after connect and after subscribe). bleak pair=True is honoured on Windows; on macOS it's a no-op, so the write is the trigger.
- **The pendant keeps exactly one bond.** A new host only pairs after the old bond is cleared:
  - pairing mode = factory reset (press-release then press-hold through purple, blue = ready). **Erases unsynced audio.**
  - USB shell `ble unpair` (limitful; fw 1.1.20 — our 1.1.5 shell lists `dev unpair`, see CLAUDE.md) forgets all bonds, keeps audio.
  - BLE cmd 15 UnpairBluetooth{do_not_reset_device=true} from the currently bonded host.
  After the pendant forgets, the host's stale key causes CBErrorDomain 14 "Peer removed pairing information": remove "Pendant" in System Settings > Bluetooth, toggle BT (lesslimitless docs/PENDANT_HARDWARE.md, limitful docs/pendant.md).
- Disagreement: girlflip (CLAUDE.md §7.2) claims "no pairing needed on macOS". Their failure mode was writes with write-without-response being silently dropped; switching to response=True fixed it. Most likely CoreBluetooth transparently paired on the first acknowledged write (they later hit "Peer removed pairing information", which proves a bond existed). Conclusion: **always write with response=True**; a write-without-response to an unbonded link never surfaces the auth error, and on Windows the wrong write type "silently no-ops" (pendant-local ble.py).
- SetBLEPair (cmd 5, string ble_pair) exists in schema; never exercised by anyone.

## 3. Framing

### 3.1 BLE envelope (both directions)
common.proto BLEMessageFromNativeToPendant / BLEMessageFromPendantToNative:

    1 uint32 index            // message id (host: monotonic per connection; pendant: see quirks)
    2 uint32 ble_fragment_seq // 0..n-1
    3 uint32 num_fragments
    4 bytes  payload          // a slice of the inner message

One GATT write / one notification = one envelope. Reassemble by index; concatenate seq 0..n-1; firmware decodes when seq+1==num_fragments (pendant-local ble.py docstring, FUN_0000e668). Proto3 omits zero fields: index 0 and seq 0 arrive **without** fields 1/2 — parsers must default them to 0 (unwind worker/protocol.py parse_packet).

### 3.2 Inner messages
- Host -> pendant: `limitless.server.ServerCommandMsg` = oneof content (fields 1-29, 31-34) + field 30 RequestData{1 int64 request_id, 2 bool do_not_ack}.
- Pendant -> host: `PendantAllMsg` = oneof content (1-5, 7-10) + field 6 ResponseData{1 int64 request_id, 2 ServerCommandRequestError{1 category, 2 string}}.

### 3.3 Golden TX bytes (Omi, index from 0, request_id from 1)
    SetCurrentTime(1750000000000) idx0 rid1: 08 00 10 00 18 01 22 10 | 32 07 08 80 b8 83 a1 f7 32 | f2 01 04 08 01 10 00
    DownloadFlashPages{0,1} (live) idx1:       080110001801220d 42 04 0800 1001 f201 04 0802 1000
    DownloadFlashPages{1,0} (batch on) idx2:   080210001801220d 42 04 0801 1000 f201040803 1000
    DeleteFlashPage(12345) idx3:               080310001801220c 3a 03 08b960   f201040804 1000
    GetDeviceStatus idx4:                      080410001801220a aa01 00        f201040805 1000
    DownloadFlashPages{0,0} (record to flash): 080610001801220d 42 04 0800 1000 f201040807 1000
Tags: 0x32=cmd6, 0x3a=cmd7, 0x42=cmd8, 0x72=cmd14, 0xaa01=cmd21, 0xd201=cmd26, 0xe201=cmd28, 0xf201=field 30. Omi emits explicit zero varints (10 00) — legal protobuf; the firmware accepts both.

## 4. Command table (ServerCommandMsg oneof)

| # | Message | Fields | Reply / notes |
|---|---|---|---|
| 1 | SetManufacturingMode | 1 bool enabled | factory only |
| 2 | SetMacAddress | 1 bytes mac1, 2 bytes mac2 | factory |
| 3 | SetLed | 1 red, 2 green, 3 blue (bools) | untested |
| 4 | AddWifiCredentials | 1 shared.WiFiCredentials | Wi-Fi radio not populated on desk units |
| 5 | SetBLEPair | 1 string ble_pair | untested |
| 6 | SetCurrentTime | 1 uint64 unix_timestamp_ms | reply PendantAllMsg.3 SetCurrentTimeResponse{1 rtc_sync_relative_timestamp, 2 invalid_rtc_reset_count, 3 rtc_sync_session_number}. Send first on every connect; LED blinks red x3 when time unsynced. |
| 7 | DeleteFlashPage | 1 uint32 older_than_or_equal_to_index | **DESTRUCTIVE, cumulative**: frees every page <= index. No reply. |
| 8 | DownloadFlashPages | 1 bool batch_mode_enabled, 2 bool real_time_mode_enabled | {1,0}=push stored pages; {0,1}=live; {0,0}=back to record-to-flash. No range/seek parameter. |
| 9 | SetIngestToken | 1 string | cloud/Wi-Fi upload |
| 10 | FactoryResetPendant | — | wipes flash + bonds, reboot ~500 ms (FUN_0000eb1c). Starts with byte 0x52. |
| 11 | ResetDevice | — | reboot; keeps pages, bond, keys; bumps storage run. Byte-exact payload 5a 00 (unwind Worker.restart_device). Used to recover the mic fault (§9). |
| 12 | AuthenticateSuccessAckMessage | — | cloud |
| 13 | SetDeviceName | 1 string name | |
| 14 | GetDeviceInfo | — | reply PendantAllMsg.1 DeviceInfoMsg. **Some fw omit request_id echo** -> match by oneof (pendant-local session.py). |
| 15 | UnpairBluetooth | 1 bool do_not_reset_device | true = forget bonds keep data. Link drops before write ack. |
| 16 | SetDebugFeatures | 1 raw_omni,2 raw_pdm,3 raw_beamforming,4 manual_beamform,5 BeamformDirection,6 allow_recording_on_usb,7 print_stopwatch,8 print_ble_conn_info,9 show_debug_led,10 omni_skip_beamforming | raw PCM capture to flash; interesting for RE |
| 17 / 18 | StartRecording / StopRecording | — | mic on/off like the button (pcannons SyncEngine.setRecording; pendant-local VALIDATION: start/stop readback on 1.1.20). limitful claims "no command to pause recording is known" — outdated. |
| 19/20/23 | ConnectToWifi / ConnectToBackend / DisconnectWifi | — | |
| 21 | GetDeviceStatus | — | reply PendantAllMsg.5 DeviceStatus |
| 22 | SetServerInfo | 1 string url, 2 string port | |
| 24 | SetVADThreshold | 1 uint32 vad_threshold_ms | default 5000 (shell config) |
| 25 | ClearPendantStorage | — | wipes all audio |
| 26 | SetLEDBrightness | 1 uint32 brightness 0-100 | visible effect confirmed (unwind, limitful); persistence unknown; DeviceStatus.4 echoes |
| 27 | SetDeviceOnShippingMode | — | power off until USB |
| 28 | SetServerPublicKey | 1 bytes server_pub_key (65 B uncompressed P-256) | enables audio encryption; RAM-only flag (§8). No reply on 1.1.x. |
| 29 / 31 | PrepareForFirmwareUpdate / SyncFirmwareUpdateState{1 enum IDLE/PREPARING/UPLOADING} | | precede SMP DFU |
| 32 | PushOpusFrames | 1 bytes opus_packet, 2 rep int32 frame_sizes, 3 uint64 first_frame_index | host->pendant audio (speaker/haptic path?) |
| 33 / 34 | RealTimeAudioAck / RealTimeAudioData | see real_time_audio.proto | stream_id/first_frame_index/ts_ms/opus_packet/frame_sizes; ack has missing_indices + queue slots. Not observed on BLE in any repo. |

RequestData.do_not_ack=true is what the official app sets on one-way commands (pendant-local _send_oneway, pcannons CommandBuilder). Its firmware effect is unverified; pendant-local's API requires an ack for SetCurrentTime, so don't set it when you want a ResponseData.

## 5. Pendant -> host messages (PendantAllMsg)

| # | Message | Key fields |
|---|---|---|
| 1 | DeviceInfoMsg | 1 uint64 device_id, 2 serial_num, 3 firmware_ver (e.g. "1.1.20 b312ca1efaaa"), 4 storage_version, 5 uint64 storage_instance, 6 storage_run, 7/8 wifi_mac, 9 ble_mac (6 B), 10 oldest_flash_page, 11 newest_flash_page, 12 battery_percent, 13 SetDebugFeatures, 14 DeviceStatus, 15 device_audio_encryption_pub_key (65 B), 16 factory_reset_id |
| 2 | StorageBufferMsg | 1 DeviceIngestType (1 REAL_TIME, 2 BATCH, 3 COMMAND=log records), 2 int32 session, 3 int32 run, 4 int64 seq, 5 int32 index (flash page #), 6 bytes flash_page (serialized FlashPage), 7 FlashPageError (0 none,1 CRC,2 IO) |
| 3 | SetCurrentTimeResponse | see cmd 6 |
| 4 | AuthenticateIngestMessage | 1 ingest_token, 2 language |
| 5 | DeviceStatus | 1 WifiStatus, 2 SetServerInfo, 3 SetVADThreshold, 4 uint32 led_brightness, 5 StorageState{1 oldest_flash_page, 2 int32 newest_flash_page, 3 current_storage_session, 4 free_capture_pages, 5 total_capture_pages}, 6 PendantSyncMode (0 OFF,1 BLE_BATCH,2 BLE_REALTIME,3 WIFI), 7 RecordingStatus{1 state NOT_RECORDING/RECORDING/LISTENING, 2 source BUTTON/AMBIENT_SOUND, 3 vad_level}, 8 bool has_all_fields, 9 BatteryStatus |
| 6 | ResponseData | request_id echo (+error) — sits beside the oneof |
| 7 | BatteryStatus | 1 state (DISCHARGING/CHARGING/FULL), 2 voltage, 3 current, 4 temperature, 5 soc %, 6 capacity, 7/8 over/under temp, 9 usb_state |
| 8 | ButtonStatus | 1 Button (0 none,1 SHORT,2 LONG,3 DOUBLE,4 SHORT_AND_SUPER_LONG), 2 physical_button, 3-5 press counters since boot, 6 uint64 button_event_absolute_timestamp_ms, 7 short_press_duration_ms, 8 long_press_duration_ms |
| 9 / 10 | RealTimeAudioData / RealTimeAudioAck | unobserved |

Battery/button/device_status arrive **unsolicited** during a connection (girlflip "info" got device_status+battery_status+set_current_time_response+device_info together). Button presses are also recorded inside flash pages as Chunk.button_status (pcannons mac/events.py uses BUTTON_SHORT_PRESS chunks as "star" markers). A live button event over BLE as PendantAllMsg.8 is in schema but no repo logs it — verify.

Status parse shortcut used by Omi/limitful/cipioh/listen-app: raw notify bytes 0x22 (envelope payload) -> 0x2a (PendantAllMsg.5) -> 0x2a (DeviceStatus.5 StorageState). Fragile byte-scan; decode properly.

Note: mag-pendant and girlflip carry the **sdelcore/pendant-cli** schema (Android app v2.1.6), which is wrong for DeviceInfoMsg (fields 1-5 strings), ButtonStatus{bool pressed}, Chunk sub-messages, BatteryState enum values, IngestType names, SetVADThreshold(float), DeleteFlashPage(page_index int32). girlflip proved DeviceInfo field 3 = firmware string on real hw, matching pendant-local's schema. Use pendant-local's protos.

## 6. Flash page / storage format

    StorageBufferMsg.flash_page = FlashPage {
      1 uint64 absolute_timestamp_ms   // pendant RTC; == field 2 until clock set; <2020 => unset
      2 uint64 boot_uptime_ms
      3 repeated Chunk {                // multi-purpose; usually one optional set
          1 int32 time_offset_ms
          2 PendantAudioData {
              1 pcm_omni, 2 pcm_directional, 3 pcm_beamforming, 7 pcm_manual_beamforming (bytes)
              4 codec_beamforming_data        // Opus packet(s) — THE normal path
              5 codec_manual_beamforming_data
              6 reserved_1
              8 bool did_start_recording, 9 bool did_stop_recording  // button-initiated boundaries
              10 codec_type, 11 num_frames, 12 degree_of_arrival
              13 EncryptedBytes {1 nonce(12), 2 ciphertext, 3 tag(16), 4 repeated int32 packet_offsets}
          }
          3 ButtonStatus, 4 WifiStatus, 5 BleStatus, 6 BatteryStatus, 7 UsbStatus, 8 ImuData,
          9 RecordingStatus, 10 LogOutput, 11 RuntimeStatus,
          12 StorageStatus {1 did_start_storage_session, 2 did_stop_storage_session},  // official app splits recordings on did_stop_storage_session
          13 CpuStatus
      }
    }
Byte shape on the wire: 08 <ts> 10 <uptime> then 1a <len> [08 <offset>] 12 <len> 22 <len> b8 ... (extractor README "1a XX 08 YY 12 ZZ 22 WW b8").

Observed real pages (tinatsntx keeper-real-page-sync.md, fw 1.1.20): ingest_type 2, 32-76 single-packet audio chunks per page, every packet TOC 0xb8, 37-56 B; pages also carry IMU, log, battery and storage-status chunks; some chunks are flag-only audio records (field 8 or 9 with no packet). Many pages carry no audio at all (logs/status only).

Storage numbers: page ~4 KiB, ~1.45 s audio (limitful PAGE_SECONDS); total_capture_pages **95232** (~38 h); page indexes are global monotonic counters in the millions (2,610,595...2,799,856 observed), session numbers ~270,0xx; run bumps on reboot. Pages are a ring: delete advances oldest.

## 7. Audio format

- Opus, mono, 16 kHz, 20 ms frames (320 samples) — "opusFS320" (Omi via limitless-mic protocol.py).
- TOC 0xb8 = config 23 = **CELT-only wideband 20 ms**, mono, 1 frame/packet (justintormey history.md says "fullband" — wrong). ~37-56 B/packet ≈ 15-22 kbit/s. Parsers also accept 0x78/0xf8/0xb0/0x70/0xf0 (Omi heuristic) but only 0xb8 is seen in practice.
- No Ogg framing on device: raw packets in field 4; wrap in Ogg Opus (pre-skip 312, 48 kHz granule) yourself — limitful/ogg.py, tinatsntx PendantCore/OggOpus.swift, lesslimitless RawOpusArchive.swift.
- Recorder stops during silence (VAD, vad_threshold_ms 5000 default) -> audio is bursty; recording sessions split on StorageStatus.did_stop_storage_session or time gaps.

## 8. Audio encryption (optional)

Verified scheme (pendant-local src/pendant_client/crypto.py with PSA constants from firmware; reimplemented in unwind worker/pendant_crypto.py and used on hw):
1. Read DeviceInfo.15 device pub key (P-256, 65 B; all-zero = unprovisioned).
2. Host generates P-256 keypair, sends cmd 28 SetServerPublicKey(65 B uncompressed).
3. AES-128 key = HKDF-SHA256(ECDH(server_priv, device_pub), salt=None, info=None, L=16).
4. Each audio chunk -> PendantAudioData.13 EncryptedBytes; AES-128-GCM, 12 B nonce, 16 B tag, no AAD; plaintext = concatenated Opus packets split by packet_offsets.
- Encryption flag is **RAM-only** (audio_encryption_enabled @ RAM 0x20017018 on the analysed build): any reboot -> plaintext until key re-pushed. Factory reset regenerates device key. No BLE reply to cmd 28; firmware log line is the only confirmation.
- Disagreement: sdelcore pendant-cli PROTOCOL.md (copied into girlflip CLAUDE.md §7.4 and mag-pendant HARDWARE.md) says "X25519 + ChaCha20-Poly1305". Wrong — firmware uses PSA_ALG_ECDH+HKDF(SHA-256), PSA_ALG_GCM, AES-128.
- All community-tested units (incl. girlflip's, never cloud-keyed after reboot) recorded plaintext field 4. Expect ours to be plaintext too unless the stock app re-armed it this boot.

## 9. Operational flows

### Connect
connect (MTU 498) -> sleep ~1 s -> subscribe 632de003 -> sleep ~1 s -> SetCurrentTime (response=True; this triggers pairing) -> optional GetDeviceInfo (14) + GetDeviceStatus (21). Omi additionally sends DownloadFlashPages{0,1} on connect (encoders.json msg8_realtime_connect); mag-pendant claims realtime must be enabled "before status/batch commands work" — not reproduced by limitful/unwind/pendant-local, which get status without it. Treat as an Omi artifact.

### Download stored audio (non-destructive)
1. GetDeviceStatus -> snapshot [oldest, newest], free/total.
2. cmd 8 {1:1,2:0}. Pendant streams **all** stored pages oldest->newest as StorageBufferMsg (ingest_type 2). No range/seek/cursor; every sync re-streams everything not deleted.
3. Stop when idle (limitful 30 s stall, girlflip 30 s idle / 60 s first page — 5 s was too short, pages come in bursts) or when max(index) >= expected end.
4. cmd 8 {0,0} to return to record-to-flash.
Throughput ~17 pages/s ≈ 60-100 KB/s (girlflip: 95k pages ~95 min; extractor iOS ~100 KB/s; pendant-sync "~10 KB/s" via pendant-cli on mac, outlier). USB shell `ftl read_sector` alternative: ~3 KB/s.
Proven: download without cmd 7 does **not** delete; the same pages come back byte-identical on the next connection (tinatsntx m3-iphone-trial.md, USB readback SHA-256 match).

### Free storage (destructive)
cmd 7 older_than_or_equal_to_index=N, write with response, then re-read status; confirm oldest > N. Ack only the highest index with no gap before it (limitful client.py contiguous_to) and only after fsync. fw 1.1.20: erases ~4500 pages per delete then **reboots**; until oldest passes N it keeps reporting old oldest and re-streams deleted pages -> resend same N (unwind Worker.continue_release). A large erase during recording was followed by the mic fault once (unwind §3).

### Live audio
cmd 8 {0,1}. RX carries StorageBufferMsg-like envelopes (ingest_type REAL_TIME) whose flash_page has the same 2->6->3->2 chunk path (unwind PROTOCOL.md "strict full-envelope path"); Omi also byte-scans for 0x22 len b8.... Live does **not** pause flash recording (limitful: 15 pages/20 s either way). Several community reports of "live-inert"/silent live mode (unwind). Stop with {0,0}.

### LED / VAD / recording
cmd 26 brightness, 24 VAD ms, 17/18 start/stop recording; read back via DeviceStatus.

## 10. Quirks (hardware-observed)

- Reply envelope index for each stored-copy request is 0 (field omitted); the pendant numbers replies and the page stream from **one small shared counter** -> indexes are reused; a 1-fragment status reply #5 can collide with a 9-fragment page message #5. Key reassembly on (index, num_fragments) with a TTL (unwind Reassembler, FRAGMENT_TTL 3 s).
- Status `newest` is the page still being written; it is never delivered in the current batch (occupied = total-free = newest-oldest). Expect oldest..newest-1 (tinatsntx keeper-real-page-sync.md; unwind "openPageOnly").
- fw 1.1.20 can report an oldest page it never sends (unwind note_absent_oldest).
- BLE drops 1-2 pages per ~15,000 on a full read; dedup by (session, run, index, sha256(page)).
- DeviceInfo may not echo request_id; storage pointers in DeviceInfo.10/11 are stale vs. fresh DeviceStatus.
- Clock: absolute_timestamp_ms == uptime until SetCurrentTime; first chunk after reset can be epoch~0 (pendant-sync recording_start fallback).
- Firmware mic fault: mic dies while status says RECORDING; log pages show omni_mic/pdm_mic errors (-12 alloc, -61 PDM read); only reboot (cmd 11) recovers (unwind §5, 2.5 days lost).
- Flag-only audio records (did_start/stop_recording with no packet) are valid, not malformed.
- Pendant will not accept a second host while bonded; macOS keeps stale keys after pendant-side unpair.
- Write type matters: response=True for every TX write.

## 11. Disagreements between repos

| Topic | Claim A | Claim B | Verdict |
|---|---|---|---|
| Pairing on macOS | girlflip: none needed | limitful/pendant-local/unwind/mag-pendant: bond required | Bond required; macOS auto-pairs on first acknowledged write |
| Encryption cipher | sdelcore lineage (girlflip, mag-pendant): X25519+ChaCha20-Poly1305 | pendant-local/unwind: P-256 ECDH+HKDF-SHA256 -> AES-128-GCM | Latter (firmware PSA constants) |
| DeviceInfoMsg | sdelcore: 1 fw,2 hw,3 serial,4 mac,5 name | pendant-local: 3 firmware_ver, 9 ble_mac, 15 pubkey... | pendant-local (confirmed on hw by girlflip) |
| Status before realtime | mag-pendant/Omi enable realtime on connect | others don't | Not required |
| Pause recording | limitful: no command known | pcannons/pendant-local: cmd 17/18 work | 17/18 exist; pendant-local reports start/stop readback on 1.1.20 |
| Ack semantics | limitless-mic/Omi live: ack(BLE envelope index) "so it keeps streaming" | schema: cmd 7 = DeleteFlashPage(page index) | Ack is deletion by **flash page index**; acking an envelope index (tiny) is a no-op delete. Don't. |
| Recording boundary | pendant-local session.py: audio_data.did_stop_recording | pendant-local flash_page.proto: StorageStatus.did_stop_storage_session (official app) | Use storage-session flags; recording flags are button-only |
| Ack policy | pendant-local session.download, pcannons, aldrinjenson (via pendant-cli), listen-app (every 25), cipioh: auto-delete | limitful (off by default), unwind/tinatsntx (proof-gated), girlflip (allowlist) | Default no-delete |
| Opus TOC 0xb8 | extractor: fullband config 23 | RFC 6716 | config 23 = CELT WB 20 ms |

## 12. Repo ranking (protocol quality and usefulness)

1. **nikivanoff__unwind** — most hardware truth; strict parser (worker/protocol.py), encryption (pendant_crypto.py), release proof, quirks doc. Windows/Electron+Python; heavy custody machinery.
2. **jonathan-tipper__pendant-local** (fork of MAkcanca/pendant-cli) — authoritative full .proto set + generated pb2, firmware-verified crypto, bleak transport with MTU/write-type logic, request_id matching. macOS-verified on 1.1.20. Caveat: session.download acks every page (pendant_api/capture.py defaults acknowledge=False).
3. **andreibondarev__limitful** — cleanest small macOS Python bleak client; pairing-retry loop, ack off by default + gap-safe cumulative ack, LED/unpair, USB `ble unpair`, test vectors. Hand-rolled minimal codec (no DeviceInfo/button).
4. **Shadester__lesslimitless** — native Swift/SwiftPM macOS 26 app (PendantKit: PendantWire, FragmentReassembler, FlashPageParser, StoredPageAckTracker, libopus). Best native-mac base.
5. **tinatsntx__pendant** — iOS; best real-page evidence docs, strict FlashPage.swift, Omi golden vectors.
6. **girlflipwebsite-spec__limitless-pendant** — macOS Python, write-with-response finding, timeouts; wrong (sdelcore) schema.
7. **pcannons__limitless-pendant-sync** — SwiftProtobuf from pendant-cli protos, macOS/iOS; deletes every page immediately.
8. **cipioh__Limitless-Pendant-to-Omi-Sync-macOS** — Omi-derived Python; 2000-page chunks, ack clamp, `--no-ack`.
9. **thechrisfischer__mag-pendant** — sdelcore schema, pair=True; realtime-on-connect myth.
10. **justintormey__limitless-pendant-extractor** — USB `ftl read_sector` extraction (useful fallback), Flutter BLE.
11. **faboweb__limitless-mic** — live-only Omi port to BlackHole; acks with envelope index.
12. **enzoduit__listen-app** — Android Omi port; acks every 25 pages; hardcoded MAC; uploads to a third-party webhook.
13. **aldrinjenson__pendant-sync** — shell wrapper over pendant-cli (deletes), whisper pipeline; no protocol code.
14. **enzoduit__pendant-minimal** — broken: uses Arduino example UUIDs 19b10000-e8f2-537e-4f6c-d104768a1214; raw-dumps first notify char.
15. **hugoaap-code__limitless-audio-exporter** — cloud REST only (/v1/lifelogs, /v1/download-audio); no BLE. Dead with the service.

## 13. Recommended base for a local macOS client

Python: **pendant-local's protos + generated bindings** for the schema, **limitful's connection/pairing/sync loop** (client.py) for macOS behaviour, and **unwind's reassembler rules** (index reuse, zero-omitted fields, TTL, conflict checks). Default: no cmd 7; record raw notifications to disk before parsing; dedup by (device_id, storage_instance, session, run, index, sha256). Native alternative: lesslimitless PendantKit.

Minimum command allowlist: 6, 8, 14, 21 (+26, 17/18 optional). Gate 7, 10, 11, 15, 25, 27, 28, 29 behind explicit owner action.

## 14. Open questions for our fw 1.1.5 unit / firmware RE

- Does 1.1.5 implement the same oneof numbers (esp. 17/18, 26, 28) and DeviceInfo fields? Check handler switch in the 1.1.5 image (axAilotl__limitless-pendant-firmware/ota/limitless-pendant-1.1.5-production-release-94d38ea4.img == usb-shell-dumps signed app) around the decode-dispatch equivalent of FUN_0000e668.
- Is 8d53dc1d/da2e7828 the stock mcumgr SMP service exposed unauthenticated over BLE? (DFU path for our firmware; also a security hole.)
- Is there a live ButtonStatus notification, and does real_time_audio_data (9) ever appear?
- Does 1.1.5 echo request_id for cmd 14; does it erase ~4500 pages per cmd 7 and reboot like 1.1.20?
- Does our shell have `ble unpair` (limitful, 1.1.20) or only `dev unpair`?
