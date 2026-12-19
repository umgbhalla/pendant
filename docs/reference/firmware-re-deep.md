# Pendant 1.1.5 command, storage, crypto and PCD paths

Static analysis of the signed `1.1.5 0e21a768aec0` app at flash base `0x14000`. Archive SHA-256 `94d38ea4f7cc8a273081ec6f5b76c87ab8b12bb11af08dd50c7c0016cd146eeb`. Used GNU Arm objdump, `strings` and Ghidra 12.1.3. Instruction addresses below have the Thumb bit cleared. The [first pass](../archive/history/astra-firmware-plan.md) documents the GATT path and address mapping. No commands were sent to the pendant.

## Remaining BLE command tags

The command descriptor at `0x780F8` points to field data at `0x78190` and a submessage pointer array at `0x78110`. The table maps their entries to the `TBH` cases in `0x20164`. “Empty” means the payload is a protobuf submessage with no declared fields. String lengths are nanopb C buffer capacities, including the NUL.

| Tag | Wire key | Case / descriptor | Payload and handler |
|---:|---|---|---|
| 9 | `4A` | `0x20624` / `0x77F8C` | **SetIngestToken**. Field 1 string, 40-byte buffer. Copies to config at +`0x2C` and calls the settings save at `0x1E054`. |
| 10 | `52` | `0x203F4` / `0x77F6C` | **FactoryResetPendant**, empty. May queue an ack first. Schedules event `0x17` at uptime +500 ms via `0x234FC`. |
| 11 | `5A` | `0x20434` / `0x77F4C` | **ResetDevice**, empty. Sleeps 1000 ms at `0x67220`, then `0x1B884` requests a system reset via AIRCR. No storage-clear call in this case. |
| 12 | `62` | `0x20A34` / `0x784A4` | **AuthenticateSuccessAckMessage**, empty. Declared in the decoder. The case goes to the unknown-command path. |
| 13 | `6A` | `0x2048C` / `0x77F24` | **SetDeviceName**. Field 1 string, 64-byte buffer. Calls name setter `0x221AC`; success reads back the name, and failure builds an error reply. |
| 16 | `82 01` | `0x20660` / `0x77EA0` | **SetDebugFeatures**. Bools 1–4 and 6–9. Field 5 is a one-byte stored enum/varint. Saves capture and beamform config, applies debug controls via `0x20D78` and `0x232B0`. The later schema's field 10 is absent. This descriptor is also used in DeviceInfo. |
| 19 | `9A 01` | `0x207A8` / `0x77DFC` | **ConnectToWifi**, empty. Logs the request and falls through to the generic ack path. No Wi-Fi connect call in this case. |
| 20 | `A2 01` | `0x20830` / `0x77DDC` | **ConnectToBackend**, empty. Clears both BLE download flags via `0x67240 -> 0x22A40` and persists sync mode 3. Backend connection success is unverified. |
| 21 | `AA 01` | `0x208A8` / `0x77DBC` | **GetDeviceStatus**, empty. Builds DeviceStatus, reply field 5. The DeviceStatus descriptor at `0x783C4` contains fields 1–9. |
| 22 | `B2 01` | `0x20866` / `0x77D8C` | **SetServerInfo**. Field 1 URL, 33-byte buffer. Field 2 port string, 6-byte buffer. Copies both, saves config and can send a status update. |
| 23 | `BA 01` | `0x20856` / `0x77D6C` | **DisconnectWifi**, empty. Logs the request and falls through to the generic ack path. No Wi-Fi disconnect call in this case. |
| 24 | `C2 01` | `0x207BA` / `0x77D48` | **SetVADThreshold**. Field 1 uint32 ms. Values below 1000 take the error path. Accepted values go to config +`0x60`, save and branch to the reboot at `0x207D0 -> 0x1B884`. |
| 25 | `CA 01` | `0x2093E` / `0x77F04` | **ClearPendantStorage**, empty. Calls the storage reset at `0x1F61C`, waits for shutdown and reboots. Destructive. |
| 27 | `DA 01` | `0x20990` / `0x77D04` | **SetDeviceOnShippingMode**, empty. Calls the shipping state path `0x1BC10(0)`. |
| 28 | `E2 01` | `0x209AC` / `0x77CDC` | **SetServerPublicKey**. Field 1 fixed 65-byte P-256 point. Calls `0x217F8`; see audio crypto below. |
| 29 | `EA 01` | `0x209FC` / `0x77E80` | **PrepareForFirmwareUpdate**, empty. Clears batch and live BLE download flags via `0x67240 -> 0x22A40`. |
| 30 | `F2 01` | No content case / `0x7833C` | **RequestData**, beside the oneof. Field 1 int64 request ID and field 2 bool `do_not_ack`. Decode fills the metadata used by `0x20164`; the numeric jump-table entry itself is the default case at `0x20A34`. |
| 31 | `FA 01` | `0x20A16` / `0x77CB8` | **SyncFirmwareUpdateState**. Field 1 varint stored as an 8-bit enum. `0x1B860` writes it to RAM `0x20014FA9`. State values in the recovered schema are 0 idle, 1 preparing and 2 uploading. |

Compared with [ble-protocol.md](ble-protocol.md), tag 12 is decoder-only, tag 16 lacks field 10, tag 24 has a minimum of 1000 ms and reboots on the accepted path, and tag 25 also reaches reboot. Tags 19 and 23 are log-and-ack paths in this app. Tags 29 and 31 coordinate application state. The code that copies a network image lives in the bootloader binaries below.

## Storage and FTL

```text
storage queues -> storage worker and page CRC -> logical 4 KiB NAND sectors
                                                        |
                                                        v
                                          Dhara map and journal -> SPI NAND
```

| Layer | 1.1.5 addresses | Static evidence |
|---|---|---|
| Start and recover storage | `0x1EA9C`, `0x1E5EC`, `0x1E72C`, `0x1E868` | Looks up the FTL device, prepares the area layout, loads a state page and checks magic/version, area geometry and CRC. The valid path increments the storage run. The function proceeds through recovery on an invalid saved state. Info-page writes are at `0x1E798`. |
| Persistent settings | `0x1E340` | Cache edit path cross-references `settings_storage.c` and enforces bounds on the cached item. The storage worker's cases at `0x1F0A0` also read and update the logical info pages. |
| Storage worker and integrity | `0x1F0A0`, `0x6B22E` | Consumes queued writes and read/trim requests. Validates area/index, computes CRC over `0xFFC` bytes of a `0x1000` page and stores/checks the last word. Read failures and CRC failures have separate paths. |
| Cumulative delete | `0x202B2 -> 0x1EDA4 -> 0x1E930` | Command 7 selects area 2. `0x1EDA4` checks that the cutoff is within the current oldest-inclusive, newest-exclusive range. It queues a trim for every index through the cutoff and advances oldest. Static proof is for the loop, with no live measurement of erase batch size. |
| Clear capture | `0x2093E -> 0x1F61C` | Under the storage mutex, rebuilds area/state via `0x1E5EC` and commits state via `0x1E868`. The command handler then shuts down threads and resets. The full NAND reinitialization shell route is distinct. |
| NAND device / geometry | `0x76EA4` device, `0x7BC04` flash API, `0x4CF58` erase entry | Device name `nand_flash@0`. The erase entry checks offset and length alignment. The stock flash-area table at `0x7B19C` assigns NAND area IDs 3 and 9 to app and NET staging, with capture area ID 14 at logical offset `0x300000`. The [unit-state capture](our-unit-state.md) records four chip responses and the expected degraded device state. |
| SPI NAND and map resume | `0x4D67C -> 0x73F88 -> 0x73AC4/0x73ADA` | Initializes SPI NAND, sets up the Dhara map and attempts journal resume. The saved unit geometry is 4096 bytes per page, 64 pages per block and 2048 blocks in the FTL report. |
| Dhara logical I/O | `0x4D6F8 -> 0x73B44` read, `0x4D880 -> 0x73CF4` write | Wrappers hold the FTL mutex and advance the buffer by `0x1000` per logical sector. The read wrapper can reuse a cached sector. |
| Trim / checkpoint | `0x4DC30 -> 0x73D4C`, `0x4DCE8 -> 0x73BA0` | Trim invalidates the cached sector and updates logical map entries. Sync invalidates cache and calls the map checkpoint routine. The `ftl` shell checkpoint wrapper at `0x4DD50` calls sync. |

The storage layer addresses logical sectors. Restoring the internal flash does not reconstruct the external map, journal, settings or audio. Preserve NAND separately.

## Audio crypto

| Step | 1.1.5 addresses | Evidence |
|---|---|---|
| Crypto and boot-time key checks | `0x19F92 -> 0x2149C`, `0x210A8` HUK, `0x57ABC` PSA init | Initializes hardware-backed key storage and PSA. Checks or generates the device key at PSA ID `0x101` via `0x21434`. Separately checks server public key ID `0x102` and derived AES key ID `0x103`. |
| Server point import | `0x209C4 -> 0x217F8 -> 0x213C4` | Field 1 supplies a fixed 65-byte point. Import calls `0x7614E` with persistent PSA key attributes at ID `0x102`. |
| Derive session storage key | `0x2164C`, `0x578BC`, `0x579AC`, `0x76502`, `0x76374` | PSA derivation setup uses literal `0x09020109` (P-256 ECDH with HKDF-SHA256). It combines the device private key with the 65-byte server point. Call `0x76502` receives info selector `0x203` and zero-length info. The observed path supplies no salt. Output attributes are AES type `0x2400`, 128 bits, GCM policy `0x05500200`, persistent ID `0x103`. |
| Enable gate | `0x217DE` and `0x21938` | Successful import/derivation sets the byte at RAM `0x20017012`. `0x21938` reads it. Boot-time key checks can find a persisted AES key, while the app's audio-encryption enable gate is in RAM. This separates key persistence from automatic encryption after reboot. |
| Pack and encrypt audio | `0x1F898 -> 0x21158 -> 0x76236` | The capture caller selects key ID `0x103`, nonce length 12 and tag length 16. `0x2112C` constructs the nonce using two runtime values and an incrementing RAM word. AEAD receives no additional data, and `0x21158` separates the appended 16-byte tag from the ciphertext. The caller preserves packet offsets for the encrypted chunk. |

This is the audio data path. MCUboot uses a separate ECDSA P-256 image-signing key. The crypto constants, key attributes and caller evidence agree with the P-256/HKDF/AES-GCM format in [ble-protocol.md §8](ble-protocol.md). The enable-byte address in that document is from another build.

## Network-core PCD

The archived app image and the bootloader images are separate inputs. I checked both stock APP-side loader variants and the common B0N with objdump. The loader dump with hash prefix `bd35f61d` matches the extraction manifest. The separately archived 1.1.5 release loader has hash prefix `dae019a2`. B0N hash prefix `3686abd4`, mapped at `0x01000000`. None of these hashes identifies the desk unit's loader until its flash is read.

| Step | Image and address | Observed behavior |
|---|---|---|
| Controller runtime | 1.1.5 APP | The app has IPC/RPMsg transport for the running NET controller. It uses the application command handlers above for update preparation/state. |
| Recovery dispatch | APP loaders `0x3BCC`; completion call `0x3E14` | MCUboot recovery's image writer calls an upload-completion hook. The hook is `0xDA96` in the extraction-matched loader and `0xDA9A` in the 1.1.5 release loader. It dispatches the NET image to `0x7BA0`. |
| PCD handoff | Both APP loaders `0x7BA0 -> 0x79EC / 0x7A34 -> 0x78F8` | Obtains the staged image from the RAM flash simulator, reads the MCUboot header and chooses async or waiting PCD initiation. `0x78F8` writes the shared command at `0x20000000`, with the staged payload address, length and NET flash offset. |
| Copy | NET B0N `0x010005CC -> 0x01002608` | Dispatches the shared PCD status. The copy helper opens a stream-flash writer at the requested NET offset (normal destination `0x01008800`) and writes the staged payload in place. |
| Validation | NET B0N `0x010040AE -> 0x01004052` | Checks firmware metadata and compares the payload SHA-256 with its validation record. The stock path has no ECDSA verification step in this B0N. The separately built own B0N configuration enables signature verification. |
| Failure state | NET B0N `0x01002680`, callers at `0x01000622` and `0x0100065C` | The helper writes the failure state and returns. These two callers immediately spin at `0x01000626` or `0x01000660`. |

PCD writes in place. The archive also identifies the shared erase sector at `0x01008000` as a risk to provisioning near `0x010085A8` during NET updates. Treat that as a source/code inference. The SWD workflow stages B0N, provision and radio together and uses neither PCD nor the NAND secondary. See the archive's `bootloader/NET-CORE-UPDATE.md` for its separate hardware evidence and [the own firmware plan](../archive/history/astra-firmware-plan.md) for the intended first install.

## Offline closeout

- The built NCS v3.4.0 RePendant APP uses slot `0x20000`. The archived stock APP uses `0x14000`. The built APP's signed HEX and BIN carry the same signed payload and independently generated ECDSA signatures. Both signatures verified against the embedded loader key.
- The built HCI validation record starts at `0x01027414` and occupies 176 bytes. Its first two magic words are `0x281EE6DE` and `0x86518483`. The HCI signature and the 16-byte key hash in B0N provisioning verified against the owner NET public key.
- Offline fixtures verified the six-region backup manifest, rejection of corrupted snapshots and populated flash words, NET-before-APP programming order, the APP SPU write gate and full readback comparisons. Physical SWD access, programming and boot remain unverified. See the [SWD toolkit](../../tools/swd/README.md).
