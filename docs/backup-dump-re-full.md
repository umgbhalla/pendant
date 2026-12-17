# Backup-dump full reverse engineering — 1 MiB app-core flash

Date: 2026-12-18. Scope: **offline static analysis only** of the owner's stock 1.1.5
Limitless Pendant app-core backup `dumps/flash/app_00000000-00100000.bin`
(1,048,576 B, SHA-256 `35e53f26030646a477e7f0ac6f79ae94fc08eb757a90782debb99ea39bfe19a2`).
No device, USB, BLE, network, SWD or flashing was touched; `refs/` and `dumps/` were read
only. Tools: Python, `arm-none-eabi-objdump`, `strings`, `xxd`, OpenSSL, and a read-only copy
of the existing Ghidra project (`base 0x14000`, analyzed from the signed app file) plus the
archive's NCS/MCUboot sources under `/private/tmp/mcuboot-2.0.99-ncs1` and `~/ncs/v3.4.0`
for structure names. All offsets below are **flash addresses = file offsets** in the dump
(loader at 0, app image at `0x14000`); Thumb bit is cleared where code pointers are shown.

Inputs compared: loader archive `nrf5340-appcore-boot-0x0-0x14000.bin`, signed app
`pendant-1.1.5-signed-app-0x14000-0x93D43.bin`, old-tail archive
`pendant-1.0.1-partial-0x94000-0xF23D7.bin`, OTA/factory images, FICR/UICR dumps.

---

## 1. Carved layout

| Region | Flash range | Len | Content / evidence |
|---|---|---:|---|
| Loader code/rodata | `0x00000–0x11E53` | 73,300 | Ends at last non-FF byte `0x11E53`. Whole `0x0–0x14000` = 0 diffs vs `nrf5340-appcore-boot-0x0-0x14000.bin`; SHA-256 `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`. |
| Loader erased pad | `0x11E54–0x13FFF` | 8,620 | All `0xFF`. |
| App MCUboot header | `0x14000–0x141FF` | 512 | `ih_magic 0x96F3B83D`, load `0`, `hdr_size 0x200`, `protect_tlv_size 0`, `img_size 0x7FAAC` (522,924), flags `0`, version `1.1.5.0`. Header padding `0x14020–0x141FF` is all `0xFF`. |
| App vectors + body + TLV | `0x14000–0x93D42` | 523,587 | Identical to archived signed app; SHA-256 `94d38ea4f7cc8a273081ec6f5b76c87ab8b12bb11af08dd50c7c0016cd146eeb`. Vector table at `0x14200` (`SP 0x200359E0`, reset `0x00035011`). TLV area starts `0x93CAC`, ends `0x93D42`. |
| Gap after app | `0x93D43–0x93FFF` | 701 | All `0xFF`. |
| Stale old-firmware tail | `0x94000–0xF23D2` | 386,003 | Residual tail of the factory **1.0.1 build `04bc28843289` full/Wi-Fi image** (see §4). Last non-FF `0xF23D2`; TLV at `0xF233C`. |
| Erased middle | `0xF23D3–0xFFFEF` | 56,349 | All `0xFF`. |
| Slot trailer magic | `0xFFFF0–0xFFFFF` | 16 | `77c295f360d2ef7f3552500f2cb67980` = MCUboot `boot_img_magic` (identical constant at loader `0x10D68`), at `fa_size-16` of app slot (area 5). Every preceding trailer/status byte (`0xFF000–0xFFFEF`) is still `0xFF`. |

### 1.1 App TLV and signature (verified independently)

`0x93CAC`: magic `0x6907`, total `0x97` (151). Entries:
- type `0x10` SHA-256 (32): `5b47290074e9904fad0007e1d5aed49800adc0c7044538917afa924c9ab233ab`
  = SHA-256 of app bytes `0x14000–0x93CAB` (header + payload);
- type `0x01` keyhash (32): `95126e317331ae1921dbcb4338a4821d92e2d0bf9a1503c5dd524e2c222b4634`
  = SHA-256 of the 91-byte SPKI at loader `0x1125F` (production key);
- type `0x22` ECDSA P-256 DER signature (71 B).

ECDSA signature over the embedded digest verifies against the loader SPKI. There is **no
protected/encrypted TLV** (`protect_tlv_size=0`, no `0x6908` TLV), so the body is plain
code/rodata (zlib ratio ~0.67), not an encrypted/compressed blob.

### 1.2 NCS `fw_info` record at `0x14400` (new structural detail)

Immediately after the vector table, inside the signed app image, is an NCS `struct fw_info`
(60 bytes at `0x14400–0x1443F`):
- magic words `0x281EE6DE, 0x8FCEBB4C, 0x00003502`,
- `total_size 0x3C`, `size 0x7FAAC` (same as app payload), `version 1`,
- `address 0x14200`, `boot_address 0x14200`,
- `valid 0x9102FFFF`, `ext_api_num 0`, `ext_api_request_num` 0.

This is the only additional vendor header structure in the app slot; it is hashed/signed
with the image, not a hidden second image. (The same magic word also occurs in unrelated
constant data at `0x77B60`/`0x77B6C` and in the old tail — only `0x14400` is an actual
`fw_info`.) The 9 occurrences of `0x96F3B83D` in the dump are the app header at `0x14000`,
loader literal constants (`0xC94, 0xFE4, 0x41D0, 0x4368, 0x7BEC`) and app header-check
constants (`0x36858, 0x36F88, 0x41668`); no hidden app/NET headers or partitions were found.

### 1.3 Stale 1.0.1 TLV (verified independently)

`0xF233C`: magic `0x6907`, total `0x97` (151):
- type `0x10` digest `3cad83307770d3d722ad0b29a88a02d1136f43c8f7daed3ed19b5c504aac0eed`;
- type `0x01` **same production keyhash** `95126e31…63a4`;
- type `0x22` 71-byte DER ECDSA signature — verifies against loader `0x1125F` SPKI.

Stale TLV bytes are identical to the archived `pendant-1.0.1-partial-0x94000-0xF23D7.bin`
TLV. Over the whole stale range our dump differs from that archive at 231 bytes in 62 short
runs, all **before** `0xF19AC` and mostly single-word shift/read artifacts (e.g. ours
`081c03f5` vs archive `1c03f500`), with zero TLV diffs; the identities/digest/signature are
therefore the same. The old image implied header+payload size is `0xF233C-0x14000 =
0xDE33C` (910,140 B; signed total `0xDE3D3` = 910,291 B), while the public OTA 1.0.1 file
is only `0x7C5EE` (509,422 B) — see §4.

---

## 2. Secret / key / configuration material audit

### 2.1 Keys, certificates, tokens, credentials
- **No PEM blocks** (`-----BEGIN` = 0 hits), **no X.509 certificates**, **no private key**,
  and **no DER key other than the loader's signing SPKI** at `0x1125F` (91 B, OIDs
  `id-ecPublicKey` at `0x11263`, `prime256v1` at `0x1126C`). The only other key-like bytes
  are the public keyhash/signature TLVs and the public-key/PSA runtime data.
- **No hardcoded cloud URL, host, API key, ingest token, SSID or password** in the dump:
  `https?://`, `wss://`, `limitless`, `api.`, `.com`, `.io`, `cloud` all 0 hits. App strings
  `server_name`, `port_num`, `ingest_token` are field names/default-empty settings; the only
  email string is `wpa_supplicant`'s copyright `j@w1.fi` in the stale tail. Old 1.0.1 tail
  contains wpa_supplicant option keywords (`ca_cert`, `client_cert`, `private_key`,
  `private_key_passwd`, `psk`, …) but **no actual cert/key/passphrase values**.
- `APP-VERSION`/`VER` strings only identify builds (`1.1.5 0e21a768aec0`,
  `1.0.1 04bc28843289`); device ID/MAC are generated/read at runtime, not embedded.
- No secrets found in FICR either: `0xFF0204/0xFF0208` hold `0xF709FDA6/0xCEEC651D`
  (known device ID `CEEC651DF709FDA6`), `0xFF0200` INFO, `0xFF0300` trim config,
  `0xFF0450` NFC calibration, `0xFF0C00` TRNG90B calibration.

### 2.2 UICR (clarifies earlier “KMU key-slot area” note)
`dumps/flash/uicr_00ff8000-00ff9000.bin`:
- `0xFF8000 APPROTECT = 0x50FA50FA` (debug open), `0xFF801C SECUREAPPROTECT =
  0x50FA50FA`, `0xFF8020 ERASEPROTECT = 0xFFFFFFFF`; `0x100–0x3FF` (OTP) all `0xFF`
  (no NSIB/BL_STORAGE provisioning).
- `0xFF8410–0xFF842F` are four populated `UICR.KEYSLOT.CONFIG` entries (CONFIG[2..5],
  8 bytes each):
  - `0xFF8410`: `DEST=0x50845400`, `PERM=0xFFFFFFFC`
  - `0xFF8418`: `DEST=0x50845410`, `PERM=0xFFFFFFFC`
  - `0xFF8420`: `DEST=0x50845400`, `PERM=0xFFFFFFFC`
  - `0xFF8428`: `DEST=0x50845410`, `PERM=0xFFFFFFFC`

  Both destinations are inside the CryptoCell aperture (`crypto@50844000`), consistent with
  vendor-provisioned HUK/KMU slot routing into CC312 key registers.
- `0xFF8800–0xFF8FFF` is the `UICR.KEYSLOT.KEY[0..127]` array and reads as the uniform
  hardware readback `0xDEADDEAD` for every 32-bit word (including `0xFF8FFC`). No readable
  key/value material is exposed; do not treat these as plaintext keys.

### 2.3 NVS / settings remnants
None in internal flash. The only persistent state bytes in the 1 MiB are the 16-byte
MCUboot slot trailer magic at `0xFFFF0`. All app settings, BLE bonds (`bt/keys`), PSA
`its/%016x` records, capture state and audio live on external SPI-NAND (not in this dump).
Strings such as `@DEVICE_ID`, `bt/keys`, `its/%016x` are format/namespace strings only.

---

## 3. App 1.1.5 code map: boot / update / flash / security / factory / debug

### 3.1 BLE command dispatch (`0x20164`) — under-documented cases

The 1..31 TBH table was already mapped in `firmware-re-static.md`. Three cases lacked
behavioral detail; decompiling `0x20164` gives:

| Tag | Case | New finding |
|---:|---|---|
| **1 SetManufacturingMode** | `0x2021C` | Field 1 low byte is logged (`Received set manufacturing_mode:%d`, format `0x849B1`) and stored through setter `0x1B878` into **global RAM byte `0x20014FAB`** (literal at `0x1B880`; getter `0x1B86C`, literal at `0x1B874`). No settings/NAND/internal-flash write; reset clears it. Getter callers: `0x1E1FC` (changes a periodic interval argument from 10000 to 60000), `0x23EBC` (scheduler path: shorter/longer event delay and `0x1C964(1,getter)`), `0x22ED0` (BLE write thread manufacturing branch). No auth/privilege check or loader interaction found. |
| **3 SetLed** | `0x202EA` | Copies RGB bytes, chooses LED color enum 0–3 via `0x66D2A` and queues it through `0x1CBD0`; logs `Received set_led r:%d g:%d b:%d` (`0x84A36`). LED-only. |
| **4 AddWifiCredentials** | `0x20366` | **Log-and-ack stub in 1.1.5**: only emits `%s: Add wifi creds for SSID:%s, security:%d` (`0x84A56`) and falls through to the common ack path. No settings storage / Wi-Fi call (the old “added successfully/failed” strings are absent from 1.1.5 and present in the stale 1.0.1 build). |

Known security-relevant tags rechecked: tag 10 (`0x203F4`, schedules event `0x17` +500 ms),
11 (`0x20434`, 1 s delay then `0x1B884` AIRCR reset), 25 (`0x2093E`, storage reset then
reboot), 27 (`0x20990` → `0x1BC10(0)` shipping/unpair/power-off), 28 (`0x209AC` → server
point import `0x217F8`), 29 (`0x209FC`, clears BLE download flags), 31 (`0x20A16` → `0x1B860`
writes RAM byte `0x20014FA9`), 15 (`0x206E4` unpair), 16 (`0x20660` debug/raw capture flags).
Tags 2/5/12 still route to the default/no-op path.

### 3.2 Shell command table reconstructed from descriptor data

Using the 16-byte `shell_static_entry` records in app data (syntax/help/subcmd/handler), the
full tree matches the live help dump **plus** these details:
- **Hidden/deprecated command `pendant_settings`** (record `0x78D60`, help “Deprecated”,
  handler `0x1D919`): prints “Use 'config' command instead\n” (literal `0x1D928 → 0x83946`)
  and returns error `-134` (`0xFFFFFF7A`). Pure no-op stub.
- Standard extras present in the table: `kernel cycles/threads/heap/sleep/log-level`,
  `kernel reboot cold/warm`, `flash block/page` direct NAND operations, `ftl test
  read_write_range`, `rem`, etc. No factory-test command, debug unlock, password command or
  hidden loader command exists.

Custom command handlers mapped:

| Command | Descriptor/handler | Behavior |
|---|---|---|
| `dev reset` / `ver` / `shipping_mode` / `unpair` / `get_bt_name` / `set_bt_name` | `0x19DE5 / 0x19E09 / 0x19E39 / 0x66AA7 / 0x19E1D / 0x19E51` | device reset, version/ID print, shipping (`0x1BC10(0)`), unpair, names. |
| `config get/set/list/reset` | `0x1DD7D / 0x1DE29 / 0x66DED / 0x1D8F9` | persistent Zephyr settings (NAND), fields as `config-fields.md`. |
| `storage status/erase/clear/state/full-wipe` | `0x1EF55 / 0x1EE55 / 0x1F709 / 0x1E4D5 / 0x1F6E9` | NAND/FTL only. `full-wipe` → `0x1F6B8`: `0x4DD9C` (FTL/NAND clear) then `0x1F61C` storage reset; no internal flash. |
| `crypto gen_keys` | `0x21829` | parses 65-byte server point, calls device-key gen `0x21434` and server-point import/derive `0x217F8`; logs length, sets encryption setup. |
| `crypto get_keys` | `0x20F89` | exports public keys IDs `0x101` and `0x102` via `0x760C6`, prints base64 (`Device public key` / `Server public key`); no private-key export. |
| `crypto test` | `0x21271` | exercises key ID `0x103` with key attributes (`0x301`) and 16-byte data; no key material printed, no flash write. |
| `devmem` root + subcommands | root handler `0x31C78`, options/dump/load handler `0x31D44`, descriptor at `0x7ADF4` | arbitrary physical read/write: `0x31C78` parses address base16, width 8/16/32, value base16 and performs direct `*(u8/u16/u32*)addr = value`; no address filtering. Known primitive. |
| `flash` (`erase`, `erase_skip_bad`, `bad_blocks`, `block erase/mark_bad/calc_page`, `page read/read_through/read_meta/write`, `set_active_cs`, `status`) | `0x4D23D / 0x4D215 / 0x4D0D5 / 0x4D48D / 0x4D435 / 0x4D005 / 0x4D3C9 / 0x4D361 / 0x4D2FD / 0x4D27D / 0x4D039 / 0x73DD7` | all target `nand_flash@0` / SPI-NAND, **not** internal app-core flash. |
| `ftl` (`get_size/read_sector/write_sector/write_multi_sector/erase_sector/status/write_cp/get_meta/get_page/clear/test read_write_range`) | `0x4D609 / 0x4D7A9 / 0x4D9B9 / 0x4D915 / 0x4DCAD / 0x4D135 / 0x4DD51 / 0x4D551 / 0x4D4E5 / 0x4DE31 / 0x4DA85` | Dhara FTL over NAND only. |
| `kernel reboot cold/warm` | `0x6C7AB / 0x6C7A3` | system reset; no flash state. |
| `pendant_settings` | `0x1D919` | deprecated no-op (`-134`). |

### 3.3 `mcuboot` and `mcuboot_info` families — exact semantics (under-analyzed)

App includes MCUboot public API (`bootutil_public.c`) plus app flash-area map. Relevant
primitives:
- `0x2F2E0` = `flash_area_open(id,&fa)` over the app's 16-entry flash map (fails if device
  not ready); `0x6C342` = `flash_area_erase(fa,off,len)` wrapper (calls MTD flash driver
  erase at `fa_off+off`, bounds-checked to `fa_size`); `0x6C2EC` = no-op close.
- `0x47834` = MCUboot `boot_set_next(fa, active, confirm)` (matches `bootutil_public.c`
  overwrite-only code: reads slot trailer state; on unset magic sets magic/swap-info/image-ok
  flags; on bad magic may erase slot; no payload writes).
- `0x476D8` = `boot_swap_type_multi(0)` (slot table `{5,3,2,9}` at `0x7BBB4`).
- `0x708D8` = generic **erase-whole-area** helper: `flash_area_open(id)` then
  `flash_area_erase(fa,0,fa_size)` (`id` is a raw uint8 flash-area ID, not an image index).
  This is the function used by all three erase commands below.

| Shell command | Handler/chain | Exact effect |
|---|---|---|
| `mcuboot` (no subcmd) | `0x4170C` → `0x713B4`→`0x476D8(0)`, `0x70890`, area table `0x7B8D0` | prints swap type/confirmed and header/trailer state for `primary` (area **5**) and `secondary` (area **3**); reads image header via `0x4160C` (`0x96F3B83D` magic check). |
| `mcuboot confirm` | `0x4169C` → `0x708C8` → `0x713C2`→`0x47834` | opens app primary area `5` (byte at `0x7BBB4` = 5) and calls `boot_set_next(fa, active=true, confirm=true)`: writes trailer flags only (magic/image_ok), return `-5` on error. No loader region. |
| `mcuboot erase <area_id>` | `0x4166C`: parse numeric arg, `uxtb`, → `0x708D8(id)` | **direct whole-area erase by raw area ID**. Area IDs include `1` = loader `[0,0x14000)`, `5` = app primary, `4/6/7` = app header/subregions, `10` = internal top 4 KiB trailer page `0xFF000`, `2` = RAM flash sim, `0/3/9/11–15` = NAND areas. On stock app, area-1 erase is blocked by SPU (`FLASHREGION[0..4]` `0x115`, WRITE=0+LOCK=1 from app); areas 4/5/6/7/10 and NAND are writable. No bounds bug needed, and **no loader bypass** unless the SPU lock is removed/pre-lock. |
| `mcuboot request_upgrade [permanent]` | `0x416BC`: optional arg must equal `permanent` (`0x8A8EE`) else `-0x16`; → `0x70880`→`0x713BA` | opens area byte at `0x7BBB8` = **3 (app secondary on NAND)** and calls `boot_set_next(fa, active=false, confirm=(permanent!=0))`: sets magic/swap_info (TEST or PERM) on the NAND secondary slot so bootloader will consider it pending. Does not write primary/loader. |
| `mcuboot_info stored_images_info` | `0x673BA` → `0x20E60` | prints header info for `app_primary` (5), `app_secondary` (3), `net_secondary` (9) from table pointers `0x78FA8/FB0/FB8`; `0x20D90` reads each image header via `0x4160C`. |
| `mcuboot_info erase_secondary_app_slot` | `0x20ECC` → `0x20EA0` → `0x708D8(3)` | erases all of NAND area **3** (`0xEC000` app-secondary staging). |
| `mcuboot_info erase_secondary_net_slot` | `0x20F28` → `0x20EFC` → `0x708D8(9)` | erases all of NAND area **9** (`0x40000` net-secondary staging). |

### 3.4 BLE GATT / mcumgr SMP — static answer to the “requires a bond?” question

The GATT audit in `astra-firmware-plan.md` already recorded that the SMP value/CCC
attributes carry no encryption requirement. Following the callback confirms it:
- SMP service `8d53dc1d-1db7-4cd3-868b-8a527460aa84` at `0x92964`, value UUID
  `da2e7828-fbce-4e01-ae9e-261174997c48` at `0x9298C`, attribute `perm` word at
  `0x9299C` = plain `0x0002` write (no encrypt/auth bits); write callback `0x37654`.
- Decompiling `0x37654`: no calls to any connection-security, authorization, bond or
  encryption check. It checks only mcumgr transport readiness (`0x375B0`), feeds bytes to
  the SMP reassembler/buffer (`0x6E632`, `0x6E6A2`), resets/allocates connection state and
  toggles notification output (`0x6E736`, `0x508E8`). Errors are limited to transport/busy
  conditions (-0x15, -0x12, -0x13). The audio e002 characteristic is separately encrypted;
  SMP is not.
- Both mcumgr groups are linked: `mcumgr_img_grp` `0x8AA3C`, `mcumgr_os_grp` `0x8AA77`.
  Image-management code (`0x36540`, `0x36644`, `0x366F8`, `0x37008`, `0x37200`,
  `0x374C8`, `0x364B0`) includes 4-slot handling (`slot >= 0 && slot < (2 << 1)` string
  `0x8A764`, `Impossible slot number`), upload hash checks, and slot state fields
  `bootable/pending/confirmed/active/permanent`; it uses the same `flash_area_open` map so
  `image=0` selects app secondary (area 3) and `image=1` selects net secondary (area 9).
  `os_mgmt` group is also linked; exact availability of its `reset` command should be
  confirmed in a handler-level simulation.

**Implication:** statically, an unbonded BLE client within range can deliver SMP frames
(plain write-without-response). Combined with the already-documented BLE staging path
(net image → NAND area 9 → loader PCD path on next boot → stock B0N hash-only validation),
this is an **untethered, no-USB, no-button-hold route to persistent own net-core code** if
live BLE confirms (a reset trigger is still needed after upload; OS reset or another reboot
source). It still cannot replace the app-core image or write the loader: app images staged
to area 3 are ECDSA-verified by the loader at boot, and SMP has no path to area 1.

### 3.5 Internal flash driver, boot/reset/factory paths, and SPU/NVMC boundary

- App includes the nRF internal flash driver (`flash_nrf` string `0x8DDF2`,
  `flash-controller@39000` `0x8DDDB`, `nrfx_nvmc.c` `0x8F525`, `flash_operations` etc.) and
  MCUboot public utilities, because `boot_set_next`/`mcuboot erase` open internal areas.
  Yet no app code references SPU/NVMC/UICR register literals (`0x50039504`, `0x50003600`,
  `0x00FF8000` all 0 hits); it relies on Zephyr flash driver + hardware SPU enforcement.
- App writable internal flash: area 5 primary slot including top trailer page area 10
  (`0xFF000–0x100000`); MCUboot public calls write only trailer flags near slot end
  (`boot_img_magic` at `0xFFFF0`). Loader area 1 (`0x0–0x14000`) is denied by SPU write=0
  lock from app (known live probe, `spu-flash-lock-findings.md`).
- Factory/reset paths:
  - `0x1B884` reset: DSB then SCB AIRCR reset (`0xE000ED0C` area) and spin.
  - `0x1BBBC` factory-reset condition checker (side-button-hold reset cause + flag).
  - `0x1BB34` factory-reset worker: LED/sleep, `0x1F6B8` = full external storage wipe
    (`0x4DD9C` + `0x1F61C`), delayed reset `0x1B884`. Does **not** touch internal loader/app.
  - `0x1BC10` shipping/unpair: full storage wipe `0x1F6B8`, unpair BLE `0x21FB0`, power-off
    sequencing. No internal flash erase.
- No factory test mode, debug unlock, SWD/JTAG path, boot-mode setting or debug password is
  present. `Reset cause: DEBUG` (`0x8314C`) is only a status string; reset-cause flags are
  logged in `0x1B9B0`.
- Crypto/HUK boot path confirmed: `0x210A8` initializes platform, calls `0x71216`
  (`hw_unique_key` already-written check) and `0x47284` (`hw_unique_key_write_random` only if
  absent); `0x2149C` runs PSA init `0x57ABC`, checks/generates IDs `0x101/0x102/0x103`,
  destroys invalid/exposed keys. Encryption gate setter/getter `0x217DE`/`0x21938` is RAM
  only. This matches earlier docs.

---

## 4. Stale 1.0.1 tail: old factory full/Wi-Fi build

The surviving tail `0x94000–0xF23D2` is signed (production keyhash, valid ECDSA; §1.3)
factory firmware `1.0.1 04bc28843289` (strings `0xD5F54`, `0xD60C3`, `0xD622C` etc.). Its
shell descriptor table survived in rodata around `0xCA6FC–0xCC000`; although most old
handlers below `0x94000` were overwritten by 1.1.5, the table shows old command surface:
- `dev get_mac_addr`, `dev unpair_bluetooth`;
- `comm` subcommands `get_state`, `wifi_connect`, `server_connect`, `disconnect`, `status`
  (handler addresses `0x1B2E9..0x1B49D`, code overwritten in prefix);
- `storage upload <buffer_index>` (old upload path);
- `wifi_cred add/delete/list/clear` (NVM Wi-Fi credentials; usage string
  `0xD8DF4`, handlers `0x2038D..0x206CD` overwritten);
- old `led` commands (`led_on`, `led on/off/reset/breath` usage strings `0xD7A3F..0xD7CAB`);
- same `mcuboot`, `mcuboot_info`, `crypto`, `ftl`, `flash`, `config` families.

Surviving code/rodata above `0x94000` contains the full nRF7002/nRF700x driver +
wpa_supplicant v2.11-devel + lwIP/HTTP/websocket/comm stack (`nrf_wifi_*` strings
`0xE7F89`, `wpa_supplicant` `0xE5E8A`, `nrf700x/src/shim.c` `0xEA1D9`, http parser
`0xE2381..`, plus old `comm_upload`/`server_connect`/`wifi_cred` strings `0xD6D6C..0xD916A`).
It also contains old `mcuboot`/timer code (`Firmware upgrade confirmed successfully`,
`Scheduling to confirm current image in %d seconds`, `Confirming new image` at `0xD9A77..`).

Why the size differs from public OTA 1.0.1:
- This factory image is **910,291 B** signed (`0xDE3D3` from base `0x14000`) and includes
  the full Wi-Fi stack; the public `ota/limitless-pendant-1.0.1-*` file is only 509,422 B
  (`0x7C5EE`), and OTA 1.0.1/1.1.0 images contain **no** `nrf_wifi_fmac`/`wpa_supplicant`
  strings. Same `04bc28843289` build ID was used for a full/factory config and a stripped
  OTA config.
- Our unit therefore ran a full Wi-Fi factory build at 1.0.1 before 1.1.5 overwrote only
  `0x14000–0x93D42`, leaving the old tail. The first `0x80000` bytes of the old image are
  gone, so this tail is **not bootable/restorable**.
- A complete **vendor-signed factory 1.1.0 image** exists in refs:
  `recovery/pendant-1.1.0-vendor-signed.img` (921,952 B, `img_size 0xE0EC8`, production
  keyhash `95126e31…`, contains the same full Wi-Fi stack) and `recovery/README.md` reports
  it was installed over USB serial recovery image 0 on a sealed unit and booted, and that
  Wi-Fi stack/device reported READY but failed to associate with an AP on two retail units.
  This contradicts the main docs statement that enabling Wi-Fi requires building own
  firmware (route 3): a stock-signed full-Wi-Fi image is installable by downgrade over USB
  recovery; whether the radio associates on this unit remains unverified and the archived
  tests were negative. It is a larger network-facing attack surface (old wpa_supplicant,
  lwIP, HTTP/WebSocket, server command parser) but not a loader-write path by itself.

---

## 5. Prioritized newly discovered / under-analyzed attack-relevant facts

| # | Fact + location/evidence | Relevance to loader write / own firmware / auth bypass | Confidence | Next offline test | Known vs new |
|---|---|---|---|---|---|
| 1 | **BLE SMP is unauthenticated at attribute and callback layer**: SMP value attr `0x9298C` perm `0x0002`, callback `0x37654` has no conn-security/auth check; `mcumgr_img_grp`/`mcumgr_os_grp` linked; 4-slot img_mgmt maps image 0/1 to NAND secondaries 3/9 (`slot >= 0 && slot < (2 << 1)` `0x8A764`). | Untethered BLE route to stage net image in NAND area 9; loader PCD path + B0N hash-only validation then executes own net code after reset (needs reset trigger). Cannot write loader/area 1 or bypass app ECDSA. No bond needed at SAP/ATT level (live SMP policy still to verify). | High static; end-to-end medium | Inspect mcumgr handler table/attack in Renode for image=1 upload + OS reset; if hardware test allowed, send SMP echo/list over BLE without pairing (owner go, read-only) to confirm unbonded response | Attribute perms already in `astra-firmware-plan.md`; “is SMP unauthenticated?” open in `ble-protocol.md` — **callback/no-auth proof and net-route analysis new** |
| 2 | **`mcuboot erase <area_id>` is a raw whole-area erase wrapper** (`0x4166C` → `0x708D8`: `flash_area_open(id)` + erase `fa_size`), accepting IDs including loader area 1, app primary 5, top trailer area 10, RAM area 2 and NAND areas. `mcuboot confirm`/`request_upgrade` are `boot_set_next` calls on area 5 / NAND area 3. | Area 1 erase would be a direct loader-write attempt **if** SPU lock were absent/pre-lock; stock app SPU blocks it. Areas 5/10/3/9 writable (DoS/trailer tamper/secondary staging). Useful primitive for pre-lock/RAM-payload experiments and loader-state testing. | High (code/decompile) | Renode trace of `0x708D8(1)` with locked SPU (observe fault/error) and of `mcuboot erase 10` effect on next loader boot; check area-number parsing edge cases | Command existence in live help known; **raw area-ID semantics, area-1 reachability and block boundary new** |
| 3 | **Factory full-Wi-Fi signed firmware lineage**: stale 1.0.1 tail signed with production key (`digest 3cad8330…`, valid ECDSA), ~400 KB larger than public OTA 1.0.1 and full of nRF7002/wpa_supplicant/comm/wifi_cred code; complete signed factory 1.1.0 image at `refs/.../recovery/pendant-1.1.0-vendor-signed.img`. | Additional network/radio attack surface on stock-signed, downgrade-installable image (wpa_supplicant v2.11-devel, lwIP/HTTP/WS parser, old `server_connect`/`wifi_cred` paths); does not directly help loader write. Contradicts docs claim that Wi-Fi requires own rebuild. | High | Compare old factory 1.1.0/stale 1.0.1 `comm`/HTTP/WS code for memory-safety/command handling; check downgrade acceptance path with loader table; Wi-Fi association remains hardware-limited per refs README | Stale tail existence and 1.1.0 recovery image known in refs; **full-vs-OTA build distinction, ECDSA/TLV proof, shell surface and docs contradiction new** |
| 4 | **Persistent state writable by app that loader consumes**: NAND secondary slots area 3 (app) / area 9 (net) via img_mgmt/SMP or `flash`/`ftl`; internal slot trailer magic at `0xFFFF0` (area 10) via MCUboot util/devmem. App also has internal flash driver (`flash_nrf`, `nrfx_nvmc.c`) and no SPU register writes. | Loader reads NAND secondaries + trailer pre-lock; net secondary feeds PCD/hash-only B0N, app secondary is ECDSA-gated. Trailer manipulation only changes pending/confirm flags; no loader region reach unless pre-lock bug. | High | Build offline state-transition tests in Renode: secondary NAND pending image + erased/forged trailer fields; verify B0N path for image-1 secondary staging | Pieces known in earlier docs; **exact `boot_set_next`/area-10/trailer mapping and flash driver presence new** |
| 5 | **No hidden factory/backdoor command; tag 1 is a volatile RAM flag**: BLE tag 1 writes `0x20014FAB` via `0x1B878` (affects timer/scheduler/BLE worker intervals only; no persistence); tag 4 is a log stub; shell `pendant_settings` (`0x1D919`) prints “Use 'config' command instead” and returns `-134`; tag 3 is LED only. | Rules out an easy auth-bypass/test-mode shortcut from dump; reduces wasted effort. | High | None needed; optionally trace callers `0x1E1FC/0x23EBC/0x22ED0` under Renode to see UI/linger timing only | Tag cases named in docs but behavior unspecified; **RAM address/callers and deprecated shell no-op new** |
| 6 | **Secret audit: no private keys/certs/tokens/passwords/NVS remnants in 1 MiB**. Only loader public SPKI at `0x1125F`; UICR `KEYSLOT.CONFIG[2..5]` at `0x410–0x42F` route to CryptoCell (`0x50845400/10`), KEY array `0x800–0xFFF` reads uniform `0xDEADDEAD`; FICR only identity/calibration. | Excludes dump-derived signing key extraction (loader ECDSA private key never on device); confirms any persistent credentials live on external NAND, not internal flash. | High | Check external NAND/settings dump if available for creds/bonds (not part of this 1 MiB backup) | General no-key claim known; **UICR KEYSLOT index/dest/readback detail and full secret sweep new** |
| 7 | **Exact carving/metadata**: `fw_info` at `0x14400` (signed, size/addr fields); stale tail exact bounds/TLV and 231 archive diffs; trailer magic at `0xFFFF0` with empty status; no hidden partitions/headers/containers. | Establishes what is actually in each byte, prevents misreading `fw_info`/stale data as hidden images, and gives exact offsets for offline harnesses. | High | None (reference data) | Loader/app hashes and stale tail existence known; **fw_info, trailer bytes, stale TLV/size proof and detailed region map new** |

### What was already known (not re-claimed as new above)
Loader/app identity and hashes, SPU loader write-lock (`0x115`), BLE 1..31 jump table
(apart from tag 1/3/4 details), storage/FTL and ECDH/AES key paths, GATT audio/SMP attribute
addresses, live shell command names, existence of stale 1.0.1 bytes, B0N hash-only/PCD
route, and the presence of `pendant-1.1.0-vendor-signed.img` in refs.

---

## 6. Offline follow-up checklist (no device writes needed)

1. **Renode/pre-lock harness:** feed an SMP `img_mgmt` upload frame (image=1) through app's
   `0x36644/0x37008` path or a BLE-level harness to confirm unauthenticated acceptance and
   area-9 write; separately confirm whether `mcumgr_os_grp` includes reset.
2. **Renode loader/SPU model:** call `mcuboot erase 1` chain (`0x4166C → 0x708D8(1)`) with
   SPU regions 0–4 locked, record NVMC/SPU fault vs error; test `mcuboot erase 10` followed by
   loader boot to see how trailer magic-unset is handled (read-only model only).
3. **Factory 1.1.0/old-tail static diff:** map old `comm_server_connect`/HTTP/WS/WebSocket
   handlers and `wifi_cred` storage format against the 1.0.1 tail strings and full 1.1.0
   image; identify whether any parser path is reachable before authentication, and whether
   config defaults permit outbound connection without a bond.
4. **If external NAND capture becomes available:** audit `settings`/`bt/keys`/`its`/FTL
   areas separately; this 1 MiB internal-flash dump provably contains no NVS/key material.
