# HPKE encryption of stored OPNDOP1 audio segments — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **Vendored RFC 9180 HPKE sender integration:** copied the untouched
  RePendant/OpenPendant modules into the app:
  - `encrypted_segment_header.c/.h` (`OPNDES1\0` 128-byte binding header,
    161-byte HPKE info, 65-byte SEC1 `enc`, 16-byte AEAD tag),
  - `recording_hpke.c/.h` (one-shot base-mode sender:
    DHKEM(P-256, HKDF-SHA256)=0x0010, HKDF-SHA256=0x0001,
    AES-256-GCM=0x0002, no AAD),
  - `recording_hpke_psa.c/.h` (volatile PSA keys, fresh ephemeral P-256 key per
    seal, cleanup fence, no private export, one long-lived context per boot).
- **PSA crypto configuration:** `CONFIG_PSA_CRYPTO=y`,
  `CONFIG_PSA_WANT_ALG_GCM/HMAC/SHA_256/ECDH=y`,
  `CONFIG_PSA_WANT_ECC_SECP_R1_256=y`,
  `CONFIG_PSA_WANT_KEY_TYPE_HMAC/AES/ECC_PUBLIC_KEY/ECC_KEY_PAIR_{IMPORT,EXPORT,GENERATE}=y`,
  `CONFIG_PSA_WANT_GENERATE_RANDOM=y`, `CONFIG_MBEDTLS_HEAP_SIZE=4096`,
  `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT=16`, shell stack 16 KiB and command buffer
  384 B. PSA/CC3XX RNG, Oberon AES-GCM/HMAC/SHA-256/ECC-ECDH are selected in
  `.config` (`CONFIG_PSA_CRYPTO_SYS_INIT=y`).
- **Segment store extension** (`segment_store.c/.h`):
  - Record header now carries `kind=1` (plaintext `OPNDOP1`) or `kind=2`
    (encrypted `OPNDES1` container); existing kind=1 records remained readable.
  - Encrypted containers are padded with zero bytes to a 4-byte flash write
    boundary; `stored_len` is saved in metadata and CRC32-protected.
- **Shell command** `micsegment seal <source_seq> <pubkey_hex>`:
  - accepts a 65-byte uncompressed P-256 recipient key as 130 hex chars;
  - reads and validates the intact plaintext `OPNDOP1` source segment;
  - builds binding header with `key_fingerprint=SHA-256(recipient)`, fixed
    visible test identities `PENDANT-DEV-0001` / `PENDANT-VOL-0001` /
    `PENDANT-REC-0001`, `generation=1`, `segment_sequence=source_seq`,
    `plaintext_bytes=payload_len`;
  - moves plaintext right by 193 bytes in the 8 KiB static buffer, builds the
    128-byte header + 161-byte info, calls
    `recording_hpke_psa_seal_in_place()` to produce `ciphertext||tag` and the
    65-byte ephemeral public key `enc`, then stores
    `header||enc||ciphertext||tag` as a new kind=2 record;
  - `micsegment read <seq> [dump]` validates kind=2 header/container structure
    and emits `MICSEG_CONTAINER <offset> <hex>` 48-byte chunks when `dump` is
    requested.
- **Final signed app:** **359,611 B** (`0x57cbb`), sha256
  `1b86ebda036643ba9e5a2fbfac2d9962c4348ec4cb8437675353804df0f6c217`,
  CRC32 `0x94203ddb`, imgtool validated (digest
  `f23357c8f93c4c5aacf758399dbacdfdb8bae35c23d8765c029f1c14837dde05`);
  raw app 359,460 B sha256
  `f144d1a4b704d21b6cf5d2e21de541c76fab5684b7e09eb09089925d236604ba`.
  Build sizes: flash 359,460 / 507,738 B (70.80%), RAM 356,588 / 450,560 B
  (79.14%). Loader unchanged (`fee2b4dc…d010`). Flashed via loader recovery image
  0 in 30.5 s (`build/custom-fw/update-app-hpke-2026-12-18.log`).

## Hardware verification (USB shell)

Existing plaintext records survived the app update:

```text
uart:~$ micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 kind=1 ... payload_len=828 ... crc_ok=1
MICSEGMENT_ENTRY slot=1 seq=2 kind=1 ... payload_len=6948 ... crc_ok=1
MICSEGMENT_ENTRY slot=2 seq=3 kind=1 ... payload_len=828 ... crc_ok=1
MICSEGMENT_LIST count=3 max_seq=3 slots=56

uart:~$ micsegment seal 1 <130-hex recipient key>
MICSEGMENT_SEALED source_seq=1 seq=4 slot=3 flash_offset=0x096000 frames=10 packets=11 samples=3200 plaintext_bytes=828 container_len=1037 stored_len=1040 payload_crc=0xb9f1f86a header_crc=0xb7d366b0 flash_verify=1 rc=0

uart:~$ micsegment list
MICSEGMENT_ENTRY slot=3 seq=4 kind=2 frames=10 packets=11 samples=3200 payload_len=1040 payload_crc=0xb9f1f86a header_crc=0xb7d366b0 created_ms=164592 flash_offset=0x096000 crc_ok=1
MICSEGMENT_LIST count=4 max_seq=4 slots=56

uart:~$ micsegment read 4 dump
MICSEGMENT_READ seq=4 slot=3 kind=2 encrypted=1 flash_offset=0x096000 frames=10 packets=11 samples=3200 container_len=1037 plaintext_bytes=828 payload_len=1040 payload_crc=0xb9f1f86a header_crc=0xb7d366b0 flash_crc_ok=1 structure_ok=1 created_ms=164592
MICSEG_CONTAINER 0 4f504e4445533100000100800010000100020000ed5da45fa490f01e94a776d679e34329657fa27dfe8a905c69380a3e
...
MICSEG_CONTAINER 1008 a3d6342d29d5ead33253e52d98b4f5c3eb841db109c39860d55c49d597

uart:~$ micsegment seal 2 <130-hex recipient key>
MICSEGMENT_SEALED source_seq=2 seq=5 slot=4 flash_offset=0x098000 frames=100 packets=101 samples=32000 plaintext_bytes=6948 container_len=7157 stored_len=7160 payload_crc=0x6e96da16 header_crc=0x74020d26 flash_verify=1 rc=0
```

The 828-byte plaintext produced a 1,037-byte container; the maximum 6,948-byte
plaintext produced a 7,157-byte container padded to 7,160 bytes, fitting the
8,128-byte slot payload bound.

### Reboot durability proof

After `kernel reboot`, the app re-enumerated normally and `micsegment list`
still showed all five records (`count=5 max_seq=5`, kind=1 and kind=2, all
`crc_ok=1`). `micsegment read 4 dump` was **byte-for-byte identical** before and
after reboot; the `kind=2` entry still reported `flash_crc_ok=1 structure_ok=1`
and the same container header/CRC. `netstatus` remained active (`NET1`,
`extdomain=0x12`).

### Host-side HPKE Open + Opus verification

The host generated a local P-256 recipient key pair
(`build/custom-fw/hpke-recipient-2026-12-18.pem`, gitignored; public key
SHA-256 fingerprint `ed5da45fa490f01e…`), sent only the 65-byte uncompressed
public key to the device (paced 16-byte serial chunks because the shell backend
RX ring is 64 B), reassembled the 1,037-byte `MICSEG_CONTAINER` hex dump, and
performed RFC 9180 base-mode Open with `cryptography` (P-256 ECDH + labeled
HKDF-SHA256 extract/expand + AES-256-GCM):

```text
HPKE OPEN OK: seq=4 kfp=ed5da45fa490f01e… container_len=1037 plaintext_bytes=828 matches_original_OPNDOP1=True packets=11 decoded_all=3520 trimmed=3200 expected=3200 rms=8353 ciphertext_contains_OPNDOP1=False payload_crc_ok=True
```

Checks performed by the host script:

- Header fields: `OPNDES1\0`, version 1, 128-byte header, suite IDs
  16/1/2, reserved zeros, key fingerprint equal to SHA-256(recipient public key),
  visible identities `PENDANT-DEV-0001` / `PENDANT-VOL-0001` /
  `PENDANT-REC-0001`, generation 1, segment sequence 1, plaintext bytes 828.
- Reassembled `enc` (65 B, SEC1 prefix `04`) and decrypted ciphertext+tag; the
  recovered 828-byte plaintext was **byte-for-byte identical** to the original
  `OPNDOP1` payload from plaintext seq=1 (CRC32 `0xbc98e11a`).
- The ciphertext did not contain the plaintext magic `OPNDOP1`.
- Host `libopus 1.6.1` decoded all 11 packets (3,520 samples); trimming 40/280
  produced exactly 3,200 valid samples (`rms=8353`).

Remaining local audio work: protobuf/BLE sync transport, local streaming, and
enrollment/key-exchange UX for recipient public keys. Remaining phase-2
subsystem: nRF7002 Wi-Fi.
