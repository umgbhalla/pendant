# Pendant 1.1.5 — static firmware tag map, storage, crypto and net-core paths

Static reverse engineering of the signed app core \`pendant-1.1.5\` (build \`0e21a768aec0\`), loaded at flash base \`0x14000\`. No device, network or cloud was touched; this is pure binary analysis of the owner's own firmware (see [CLAUDE.md](../../CLAUDE.md)).

## Inputs and method

- Target: \`refs/axAilotl__limitless-pendant-firmware/usb-shell-dumps/pendant-1.1.5-signed-app-0x14000-0x93D43.bin\` (523,587 B, SHA-256 \`94d38ea4f7cc8a273081ec6f5b76c87ab8b12bb11af08dd50c7c0016cd146eeb\`).
- MCU: nRF5340 app core, ARM Cortex-M33, little-endian, Thumb-2.
- Image layout: 512-byte (\`0x200\`) MCUboot header; **vector table at \`0x14200\`**; file offset = flash address − \`0x14000\`.
- Tools: Ghidra 12.1.3 headless (\`analyzeHeadless\`, JDK 21), project at \`/private/tmp/claude-501/s/682436182802/scratchpad/ghidra_proj\` (processor \`ARM:LE:32:Cortex\`, base \`0x14000\`, auto-analysis clean exit); cross-checked with \`arm-none-eabi-objdump\` (\`-m armv8-m.main -M force-thumb\`) and \`xxd\`.
- Protobuf schema from \`refs/jonathan-tipper__pendant-local/proto/server.proto\` (reconstructed from the decompiled Android app). The \`ServerCommandMsg\` oneof field numbers **are** the command tags.
- Instruction addresses below have the Thumb bit cleared. This consolidates and independently re-verifies [firmware-re-deep.md](firmware-re-deep.md) and [astra-firmware-plan.md](../archive/history/astra-firmware-plan.md); everything in the tag table was confirmed this session against the binary by decoding the live jump table.

## BLE RX path and command dispatch

Host commands arrive on GATT **service 632de001 / characteristic 632de002** (TX, encrypted write); replies and pages leave on **632de003** (notify). Attribute table is in [astra-firmware-plan.md](../archive/history/astra-firmware-plan.md).

| Stage | Address | Role |
|---|---|---|
| 632de002 write callback | \`0x222A0\` | GATT ATT write handler. Copies the fragment, calls the reassembler/decoder \`0x6E82E\`, checks the connection, then \`blx\` to the registered RX message handler. |
| Envelope reassembly / protobuf decode | \`0x6E82E\` | Decodes \`BLEMessageFromNativeToPendant\`, reassembles fragments by index, decodes the inner \`ServerCommandMsg\`. |
| **Command dispatch** | \`0x20164\` | Main command handler. Reads the decoded oneof tag, \`subs r2, tag, #1\`, \`cmp r2, #30\`, \`bhi 0x20A34\` (default), then \`tbh [pc, r2, lsl #1]\` at **\`0x201DA\`**. |
| Jump table | \`0x201DE\` | 31 halfword (TBH) entries, indexed by \`tag − 1\` (valid tags 1..31). |
| Default / unknown-command case | \`0x20A34\` | Reached by undispatched tags (2, 5, 12) and by the \`RequestData\` field 30. Builds the generic ack / no-op reply. |
| Command descriptor (nanopb) | \`0x780F8\` | \`field data -> 0x78190\`, \`submessage pointer array -> 0x78110\`. The submessage pointer array is in oneof-field order and resolves each tag to its payload descriptor (verified: tag 9 \`0x77F8C\`, 10 \`0x77F6C\`, 11 \`0x77F4C\`, 12 \`0x784A4\`, 13 \`0x77F24\`, ...). |

The jump table was dumped and decoded this session; every case target below is the literal TBH destination.

## Command tag table

Wire key = \`(tag << 3) | 2\` (length-delimited). "Empty" payload = a submessage with no declared fields. String sizes are nanopb C buffer capacities (NUL included). Known tags (6,7,8,14,15,17,18,21,26) are included for completeness.

| Tag | Message | Wire key | Case addr | Descriptor | Reads / writes, args | Destructive |
|---:|---|---|---|---|---|:--:|
| 6 | SetCurrentTime | \`32\` | \`0x20244\` | \`0x783..\` | field 1 uint64 unix_ms → RTC; replies SetCurrentTimeResponse | no |
| 7 | DeleteFlashPage | \`3A\` | \`0x202B2\` | — | field 1 uint32 \`older_than_or_equal_to_index\`; \`0x202B2→0x1EDA4→0x1E930\` trims every page ≤ cutoff, advances oldest | **YES** (cumulative) |
| 8 | DownloadFlashPages | \`42\` | \`0x203A4\` | — | field 1 bool batch, 2 bool real_time; sets/clears BLE download flags | no |
| 9 | **SetIngestToken** | \`4A\` | \`0x20624\` | \`0x77F8C\` | field 1 string (40 B buf) → config \`+0x2C\`; settings save \`0x1E054\`. String "Set ingest token to %s" / "ingest_token". Cloud/Wi-Fi upload token. | no |
| 10 | **FactoryResetPendant** | \`52\` | \`0x203F4\` | \`0x77F6C\` | empty. Queues ack, schedules event \`0x17\` at uptime +500 ms via \`0x234FC\`; reboot wipes flash + bonds. | **YES** |
| 11 | **ResetDevice** | \`5A\` | \`0x20434\` | \`0x77F4C\` | empty. Sleeps 1000 ms (\`0x67220\`), then \`0x1B884\` requests AIRCR system reset. Keeps pages, bond, keys; bumps storage run. No storage-clear in this case. | no (reboot) |
| 12 | **AuthenticateSuccessAckMessage** | \`62\` | \`0x20A34\` (default) | \`0x784A4\` | empty. Declared in the decoder only; dispatch routes to the unknown/no-op path. Cloud auth handshake. | no |
| 13 | **SetDeviceName** | \`6A\` | \`0x2048C\` | \`0x77F24\` | field 1 string (64 B buf) → name setter \`0x221AC\`; success reads name back, failure builds an error reply. | no |
| 14 | GetDeviceInfo | \`72\` | \`0x20504\` | — | empty; replies DeviceInfoMsg | no |
| 15 | UnpairBluetooth | \`7A\` | \`0x206E4\` | — | field 1 bool do_not_reset_device; forgets bonds | no (bonds) |
| 16 | **SetDebugFeatures** | \`82 01\` | \`0x20660\` | \`0x77EA0\` | bools 1–4, 6–9 + field 5 one-byte beamform-direction enum (schema field 10 absent). Saves capture/beamform config, applies debug controls via \`0x20D78\` and \`0x232B0\`. Enables raw PCM/PDM capture to flash. Same descriptor reused in DeviceInfo. | no (changes capture behaviour) |
| 17 | StartRecording | \`8A 01\` | \`0x2072E\` | — | empty; mic on | no |
| 18 | StopRecording | \`92 01\` | \`0x20776\` | — | empty; mic off | no |
| 19 | **ConnectToWifi** | \`9A 01\` | \`0x207A8\` | \`0x77DFC\` | empty. Logs the request and falls through to the generic ack path. No Wi-Fi connect call in this build. | no |
| 20 | **ConnectToBackend** | \`A2 01\` | \`0x20830\` | \`0x77DDC\` | empty. Clears both BLE download flags (\`0x67240→0x22A40\`) and persists sync mode 3 (WIFI). Backend connect unverified. | no |
| 21 | GetDeviceStatus | \`AA 01\` | \`0x208A8\` | \`0x77DBC\` | empty; builds DeviceStatus (reply field 5), descriptor \`0x783C4\` fields 1–9 | no |
| 22 | **SetServerInfo** | \`B2 01\` | \`0x20866\` | \`0x77D8C\` | field 1 URL (33 B buf), field 2 port string (6 B buf); copies both, saves config, may send status update. | no |
| 23 | **DisconnectWifi** | \`BA 01\` | \`0x20856\` | \`0x77D6C\` | empty. Logs the request and falls through to the generic ack path. No Wi-Fi disconnect call in this build. | no |
| 24 | **SetVADThreshold** | \`C2 01\` | \`0x207BA\` | \`0x77D48\` | field 1 uint32 ms. Values < 1000 take the error path ("Tried to set vad threshold to less than 1 second"). Accepted values → config \`+0x60\`, save, then branch to reboot \`0x207D0→0x1B884\`. | no (reboots) |
| 25 | **ClearPendantStorage** | \`CA 01\` | \`0x2093E\` | \`0x77F04\` | empty. Storage reset \`0x2093E→0x1F61C\` (under storage mutex), waits for thread shutdown, reboots. Wipes all audio. | **YES** |
| 26 | SetLEDBrightness | \`D2 01\` | \`0x208F0\` | — | field 1 uint32 brightness 0–100 | no |
| 27 | **SetDeviceOnShippingMode** | \`DA 01\` | \`0x20990\` | \`0x77D04\` | empty. Shipping-state path \`0x1BC10(0)\`. "Setting device on shipping mode..." Powers off until USB. | no (powers off) |
| 28 | **SetServerPublicKey** | \`E2 01\` | \`0x209AC\` | \`0x77CDC\` | field 1 fixed 65-byte P-256 point → \`0x217F8\` (ECDH import; see crypto). "server_pub" / "server_pub_len: %zu". Enables audio encryption (RAM gate). | no |
| 29 | **PrepareForFirmwareUpdate** | \`EA 01\` | \`0x209FC\` | \`0x77E80\` | empty. Clears batch + live BLE download flags (\`0x67240→0x22A40\`). Precedes SMP DFU. | no |
| 30 | **RequestData** (not a command) | \`F2 01\` | \`0x20A34\` (default) | \`0x7833C\` | field 1 int64 request_id, 2 bool do_not_ack — sits beside the oneof. Decode fills reply metadata for \`0x20164\`; numeric case is the default. | no |
| 31 | **SyncFirmwareUpdateState** | \`FA 01\` | \`0x20A16\` | \`0x77CB8\` | field 1 varint stored as 8-bit enum via \`0x1B860\` → RAM \`0x20014FA9\` (0 idle, 1 preparing, 2 uploading). | no |

Undispatched (decoder-declared, routed to default \`0x20A34\` — factory/legacy): **tag 2 SetMacAddress**, **tag 5 SetBLEPair**, and tag 12 above. Tags 1 (SetManufacturingMode), 3 (SetLed), 4 (AddWifiCredentials) have their own cases (\`0x2021C\`, \`0x202EA\`, \`0x20366\`). Tags 32–34 (PushOpusFrames / RealTimeAudio) are in the schema but out of the 1..31 TBH range, so they hit the default in this build.

Differences from [ble-protocol.md](ble-protocol.md): tag 12 is decoder-only; tag 16 lacks the later schema's field 10; tag 24 enforces a 1000 ms minimum and reboots on accept; tag 25 also reaches reboot; tags 19/23 are log-and-ack stubs here (no radio action).

## Storage / FTL (SPI-NAND page layout)

Path: command handlers → storage queues → storage worker + page CRC → logical 4 KiB sectors → Dhara map/journal → SPI-NAND (\`spi@a000\`, \`nand_flash@0\`). Geometry (from unit FTL report): 4096 B/page, 64 pages/block, 2048 blocks.

| Layer | Addresses | Evidence |
|---|---|---|
| Start / recover storage | \`0x1EA9C\`, \`0x1E5EC\`, \`0x1E72C\`, \`0x1E868\` | Looks up FTL device, prepares area layout, loads state page, checks magic/version/geometry/CRC; valid path increments storage run, else recovers. Info-page writes at \`0x1E798\`. |
| Persistent settings | \`0x1E340\`, worker cases \`0x1F0A0\` | Cache edit bounds-checked (string "settings_storage.c", assertion "item − settings_storage_cache + old_size <= settings_storage_cache_size"). |
| Storage worker + integrity | \`0x1F0A0\`, \`0x6B22E\` | Consumes queued writes and read/trim requests; validates area/index; CRC over \`0xFFC\` bytes of each \`0x1000\` page, stored in the last word; separate read-fail and CRC-fail paths. |
| Cumulative delete (cmd 7) | \`0x202B2→0x1EDA4→0x1E930\` | Selects area 2; \`0x1EDA4\` checks cutoff within oldest-inclusive/newest-exclusive range; queues a trim per index through the cutoff and advances oldest. |
| Clear capture (cmd 25) | \`0x2093E→0x1F61C\` | Under storage mutex, rebuilds area/state via \`0x1E5EC\`, commits via \`0x1E868\`; handler then shuts threads and resets. |
| NAND device / geometry | device \`0x76EA4\`, flash API \`0x7BC04\`, erase entry \`0x4CF58\` | \`nand_flash@0\`; erase checks offset/length alignment. Flash-area table \`0x7B19C\`: NAND area IDs 3 and 9 = app/NET staging, capture area ID 14 at logical \`0x300000\`. |
| SPI-NAND + Dhara resume | \`0x4D67C→0x73F88→0x73AC4/0x73ADA\` | Inits SPI-NAND, sets up Dhara map, attempts journal resume. Strings "dhara resume/read/write/trim/map sync failed: %d, error: %d". |
| Dhara logical I/O | read \`0x4D6F8→0x73B44\`, write \`0x4D880→0x73CF4\` | Hold FTL mutex, advance by \`0x1000\` per logical sector; read wrapper can reuse a cached sector. |
| Trim / checkpoint | \`0x4DC30→0x73D4C\`, \`0x4DCE8→0x73BA0\`; shell checkpoint \`0x4DD50\` | Trim invalidates the cached sector and updates logical map entries; sync invalidates cache and checkpoints the map. |

Audio FlashPages: \`FlashPage\` protobuf (absolute_timestamp_ms, boot_uptime_ms, repeated Chunk of PendantAudioData/status), one per ~4 KiB logical sector (~1.45 s). Indexes are global monotonic counters; pages form a ring, delete (cmd 7) advances the oldest pointer, clear (cmd 25) rebuilds the whole state. The storage layer addresses **logical** sectors only — restoring internal flash does not reconstruct the external map/journal/settings/audio; preserve NAND separately.

## Audio crypto (P-256 ECDH + AES-128-GCM)

PSA Crypto with hardware-backed storage. Device identity key, server point and derived AES key use three persistent PSA key IDs.

| Step | Addresses | Evidence |
|---|---|---|
| Crypto / boot key checks | \`0x19F92→0x2149C\`, HUK \`0x210A8\`, PSA init \`0x57ABC\` | Inits hardware key storage + PSA. Device key at PSA ID **\`0x101\`** checked/generated via \`0x21434\` (ID word present 11×). Server pubkey ID **\`0x102\`** and derived AES key ID **\`0x103\`** checked separately (each present 2×). |
| Server point import (cmd 28) | \`0x209C4→0x217F8→0x213C4\` | Fixed 65-byte uncompressed P-256 point; imports via \`0x7614E\` with persistent PSA attributes at ID \`0x102\`. |
| Derive session storage key | \`0x2164C\`, \`0x578BC\`, \`0x579AC\`, \`0x76502\`, \`0x76374\` | PSA key agreement uses literal **\`0x09020109\`** (verified present 2×) = \`PSA_ALG_KEY_AGREEMENT(ECDH, HKDF-SHA256)\`. Combines device private key + 65-byte server point; info selector \`0x203\`, zero-length info, no salt observed. Output AES type \`0x2400\`, 128 bits, GCM policy \`0x05500200\`, persistent ID \`0x103\`. Strings "Storage AES key derived successfully" / "...is ready" / "Failed to derive storage AES key: %d". |
| Enable gate | \`0x217DE\` set, \`0x21938\` read | Successful import/derive sets RAM byte \`0x20017012\`; audio-encryption enable gate is in RAM (separate from persisted key), so a persisted AES key does not auto-enable encryption after reboot. |
| Pack + encrypt audio | \`0x1F898→0x21158→0x76236\` | Capture caller selects key ID \`0x103\`, nonce length 12, tag length 16. \`0x2112C\` builds the nonce from two runtime values + an incrementing RAM word. AEAD uses no additional data; \`0x21158\` splits the 16-byte tag from the ciphertext; packet offsets preserved for the encrypted chunk (\`EncryptedBytes\`: nonce/ciphertext/tag/packet_offsets). |

This is the **audio-data** key path. MCUboot image signing uses a **separate** ECDSA P-256 key (trust-root SPKI in the app-core bootloader; the app binary carries no signing private key). String "Sending LE P256 Public Key command failed" belongs to the BLE link-layer pairing, not this path.

## Net core / IPC

- The app core talks to the running NET controller over Nordic **IPC/RPMsg** (HCI transport); shell shows \`mbox@2a000\` + \`ipc0\`. Commands 29/31 coordinate DFU state on the app side.
- **PCD shared-memory mailbox at RAM \`0x20000000\`** is the app↔net firmware-update handshake (magic COPY \`0xB5B4B3B6\` / FAIL \`0x25BAFC15\`). Update of the net image flows through MCUboot recovery, not the BLE command set:
  - Recovery dispatch (app-core loaders): \`0x3BCC\`; completion hook \`0x3E14\` → net image dispatch \`0x7BA0\`.
  - PCD handoff (both app loaders): \`0x7BA0→0x79EC/0x7A34→0x78F8\`; \`0x78F8\` writes the shared command at \`0x20000000\` with staged payload address, length and NET flash offset.
  - Copy (NET B0N): \`0x010005CC→0x01002608\`; opens a stream-flash writer at the requested NET offset (normal dest \`0x01008800\`) and writes in place.
  - Validation (NET B0N): \`0x010040AE→0x01004052\`; compares payload SHA-256 against its validation record. **Stock B0N has no ECDSA step** (hash-only), which is why an own-built net image with a recomputed hash boots.
  - Failure: NET B0N \`0x01002680\` writes the FAIL state; callers \`0x01000622\`/\`0x0100065C\` then spin.
- PCD writes **in place** at \`0x01008800\` (no fallback copy) and erases sector \`0x01008000\`, which destroys the net provision at \`0x010085A8\` — harmless with the stock hash-only B0N, dangerous with a future ECDSA-validating B0N. See [firmware-re.md §7](firmware-re.md) for the brick risk.

## What was verified this session (vs. carried from prior deep analysis)

Independently confirmed against the binary: the dispatch function at \`0x20164\` and its \`tbh\` at \`0x201DA\`; all 31 jump-table targets decoded from \`0x201DE\` (every tag's case address in the table above is the literal TBH destination); the nanopb command descriptor at \`0x780F8\` with submessage pointer array \`0x78110\` (tag→descriptor mapping) and field data \`0x78190\`; the GATT 632de002 write callback at \`0x222A0\`; the crypto algorithm constant \`0x09020109\` (2×) and PSA key IDs \`0x101\`/\`0x102\`/\`0x103\`; and corroborating strings (ingest_token, "Tried to set vad threshold to less than 1 second", shipping_mode, server_pub, "Storage AES key derived successfully", dhara/nand_flash@0/spi@a000, settings_storage.c). Storage, crypto-internal and net-core offsets are carried from [firmware-re-deep.md](firmware-re-deep.md) and the Ghidra project under the scratchpad, consistent with the strings above. No command was ever sent to the pendant.
