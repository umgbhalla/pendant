# Stock app-core MCUboot — static fingerprint

Date: 2026-12-17. Target: `dumps/flash/app_00000000-00100000.bin` bytes `0x0–0x13FFF`
(81920 B), sha256 `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`.
Method: `strings -a` provenance against `~/ncs/v3.4.0/bootloader/mcuboot` and
`nrfconnect/sdk-mcuboot@v2.0.99-ncs1` (fetched raw). No device access.

## Confirmed from the stock binary

### Update backend: `MCUBOOT_OVERWRITE_ONLY` (`BOOT_UPGRADE_ONLY`) — NOT swap

**Corrected 2026-12-17 (supersedes the earlier scratch-swap inference).** Evidence from
`/tmp/mcuboot-2.0.99-ncs1` (`nrfconnect/sdk-mcuboot@v2.0.99-ncs1`):

- Stock contains the three strings emitted only by `boot_copy_image()`
  (`boot/bootutil/src/loader.c:1346-1490`, guarded by
  `#if defined(MCUBOOT_OVERWRITE_ONLY) || defined(MCUBOOT_BOOTSTRAP)`):
  `Image %d upgrade secondary slot -> primary slot`,
  `Erasing the primary slot`,
  `Image %d copying the secondary slot to the primary slot: 0x%zx bytes`.
- Stock contains `insufficient version in secondary slot` (`loader.c:794`), which is
  compiled only under
  `#if defined(MCUBOOT_OVERWRITE_ONLY) && defined(MCUBOOT_DOWNGRADE_PREVENTION)`
  (`loader.c:786`). This is direct evidence for overwrite-only + downgrade prevention.
- Swap-only strings are **absent**: `Starting swap using scratch algorithm.`
  (`swap_scratch.c:715`), `Boot source`, `Detected inconsistent status!`,
  `Not enough free space to run swap upgrade` (swap_move.c), and
  `Cannot upgrade: not all sectors fit inside scratch` (`swap_scratch.c:254`, which
  *is* compiled only under `#ifndef MCUBOOT_OVERWRITE_ONLY`). Note an INF string from
  `loader.c` (`Erasing the primary slot`) is present, so bootutil INFO logging is on
  and the absence of the swap INF logs is meaningful.
- **Red herring:** `Cannot upgrade: slots are not compatible` (`swap_scratch.c:265`) is
  **not** evidence for swap. `boot_slots_compatible()` in `swap_scratch.c` is compiled
  regardless of `MCUBOOT_OVERWRITE_ONLY` (the file is compiled unconditionally for
  non-`SINGLE_APPLICATION_SLOT` builds; only the scratch-size and scratch-sector checks
  inside it are `#ifndef MCUBOOT_OVERWRITE_ONLY`).
- `writing swap_info; ...` is present because `bootutil_misc.c`/`bootutil_public.c` are
  common files, not because swap code is compiled.
- `MCUBOOT_VALIDATE_PRIMARY_SLOT` on: `BOOT_VALIDATE_SLOT0` defaults `y`
  (`boot/zephyr/Kconfig:180-187`), and the second static pass below proves the
  compiled primary-validation branch (0x13FC call + absence of `bad image magic`).

**Consequence:** the swap-resume advisories (CVE-2026-16666, CVE-2026-16665) are not
compiled into stock. In overwrite-only mode the update path (`boot_copy_image`) copies
secondary → primary. Zephyr flash-map operations check offsets against the *opened
area*, not against the MCUboot partition. The compiled map contains area ID 1 for
internal flash offset `0`, size `0x14000` (the loader partition itself); therefore
area bounds alone do **not** prove that no path can address the loader. The boot image
mapping is instead primary/secondary IDs `5/3` (internal flash/NAND), and the direct
upload path selects slot partitions, not the loader area.

### Compiled flash map (count at `0x109A4`, entries at `0x109A8–0x10AA7`)

The count word at `0x109A4` is `16`; the 16 records start at `0x109A8` and end at
`0x10AA7` (16 × 16 bytes). `flash_area_open` at `0x2310` is the direct structural
proof: its literal pool at `0x235C` holds the count address `0x109A4` (loaded by
`ldr r3,[pc,#64]` at `0x231A`), its pool word at `0x2358` points to the global
`flash_map` pointer (`0x2000211C`, initialized from the word `0x109A8` at `0x11AA0`),
and the loop at `0x232C` does `ldrb r6,[r2],#16` before comparing the byte against
the requested id, then loads the device at `+12` and calls `device_is_ready`
(`0xfc34`). Thus a record is 16 bytes: `+0` `fa_id` byte (upper 3 bytes zero in every
entry), `+4` 32-bit `fa_off`, `+8` 32-bit `fa_size`, `+12` `fa_dev` pointer. There is
no label pointer (`CONFIG_FLASH_MAP_LABELS` off / older 16-byte layout).

The three `fa_dev` pointer values are Zephyr `struct device` objects in flash whose
first word is a name-string pointer:
`0x104D4` → `0x1192C "nand_flash@0"`; `0x104AC` → `0x1165C
"flash-controller@39000"`; `0x10498` → `0x1163E
"nordic_ram-flash-controller@0"`. Their config/API/state/data words also look like
devices (e.g. `0x104D4` has config `0x10C68`, flash API table `0x10C88`; the SPI
controller parent `spi@a000` sits at `0x104C0`). They are device pointers, not
partition labels or flash addresses.

| ID | Device object / device name | Offset | Size | Role / note |
|---:|---|---:|---:|---|
| 0 | `0x104D4` `nand_flash@0` | `0x0` | `0x10000` | Unlabeled NAND partition below app staging |
| 1 | `0x104AC` `flash-controller@39000` | `0x0` | `0x14000` | **MCUboot loader (`boot_partition`)** |
| 2 | `0x10498` `nordic_ram-flash-controller@0` | `0x0` | `0x40000` | `slot2_partition`; image 1 primary (net-core RAM flash sim) |
| 3 | `0x104D4` `nand_flash@0` | `0x10000` | `0xEC000` | `slot1_partition`; image 0 secondary (app NAND staging) |
| 4 | `0x104AC` `flash-controller@39000` | `0x14000` | `0x200` | 0x200-byte internal subregion at app header |
| 5 | `0x104AC` `flash-controller@39000` | `0x14000` | `0xEC000` | `slot0_partition`; image 0 primary (internal app slot) |
| 6 | `0x104AC` `flash-controller@39000` | `0x14200` | `0xEAE00` | Nested/alternate internal subregion |
| 7 | `0x104AC` `flash-controller@39000` | `0x14200` | `0xEAE00` | Duplicate of ID 6 |
| 8 | `0x10498` `nordic_ram-flash-controller@0` | `0x40000` | `0` | Zero-sized RAM map entry at end of ID 2 |
| 9 | `0x104D4` `nand_flash@0` | `0xFC000` | `0x40000` | `slot3_partition`; image 1 secondary (net-core NAND staging) |
| 10 | `0x104AC` `flash-controller@39000` | `0xFF000` | `0x1000` | Small internal partition at top of internal flash |
| 11 | `0x104D4` `nand_flash@0` | `0x13C000` | `0xC3000` | Unlabeled NAND partition |
| 12 | `0x104D4` `nand_flash@0` | `0x1FF000` | `0x1000` | Unlabeled NAND partition |
| 13 | `0x104D4` `nand_flash@0` | `0x200000` | `0x100000` | Unlabeled NAND partition |
| 14 | `0x104D4` `nand_flash@0` | `0x300000` | `0x17400000` | Capture/audio NAND area (app table assigns ID 14) |
| 15 | `0x104D4` `nand_flash@0` | `0x17700000` | `0` | Zero-sized NAND map entry at end of ID 14 |

Notes on the layout and Zephyr PM conventions:

- This is the standard Zephyr DTS generated `default_flash_map[]` shape: `fa_id =
  DT_PARTITION_ID(node)` (the global zero-based partition index assigned by
  `gen_defines.py` while walking fixed-partition nodes, not a runtime choice),
  `fa_off` is the partition's **device-relative** offset (offset inside its parent
  flash, not a CPU address), `fa_size` is `DT_REG_SIZE`, `fa_dev` is the MTD device
  from `DEVICE_DT_GET(DT_MTD_FROM_PARTITION())`. `flash_map_entries=16` and
  `flash_map` are the two globals used by `flash_area_open`. Device-relative
  offsets in the NAND and RAM rows are not app-core flash addresses.
- **Question "any area starts < 0x14000":** on the internal flash device
  (`flash-controller@39000`) only area **1** starts at 0, and it is exactly
  `[0,0x14000)`. No other internal-flash area begins below `0x14000` (next is
  0x14000). Numerically below 0x14000 on other devices are NAND area 0 (off 0) and
  RAM area 2 (off 0), but those are zero-based offsets inside another device's
  address space.
- **Which area is the loader:** ID **1** (`flash-controller@39000`, off 0, size
  `0x14000`), matching the `fprotect_area(0, 0x14000)` arguments exactly.
- Slot mappings are also compiled as explicit tables: at `0x10780`
  `{5,3,2,9}` (and a duplicate at `0x1079C`) is indexed by
  `image_index*2+slot` by `flash_area_id_from_multi_image_slot` (`0x744`):
  image 0 primary/secondary = `5/3`, image 1 primary/secondary = `2/9`. The direct
  upload table at `0x10EDF` is bytes `05 05 03 02 09` for image ids 0..4:
  0/1→5, 2→3, 3→2, 4→9 (`flash_area_id_from_direct_image` at `0x768`).
  Codes only address areas by these IDs through `flash_area_open`; the loader
  partition is not a boot slot.
- **Table boundary / the nearby xrefs:** the literal at `0x35E4` (used by the thunk
  at `0x35DC`) holds `0x10AA8`, and the literals at `0x37D0`/`0x37D4` (used at
  `0x37BE`/`0x37C0`) hold `0x10AB0`/`0x10AC4`. None of these is a table row:
  `0x10AA8` is an 8-byte `{0, 0xd13d}` initializer copied by `0xb0f0` into RAM
  `0x20002270`; `0x10AB0` is a 5-word initializer of RAM pointers
  (`0x20002138/30/28/0/20`) copied by `0xb1D4` to `0x20002278`, and `0x10AC4` is
  the accompanying 5-entry function-pointer table copied to `0x2000228C`
  (`0x3719,0x35E9,0x363D,0x36B1,0x4EC5`). They are Zephyr init/data descriptors
  that happen to follow the flash map, not `flash_area` records.

The main sequence also matters: `main` is at `0x578`; it calls `boot_serial_enter`
(`0x50C`) conditionally at `0x660` **before** `boot_go` is called at `0x666`
(`boot_go` entry `0x1490`; it clears the 188-byte `boot_data` then calls
`context_boot_go` at `0xd64`). After `boot_go` succeeds it logs chainload offset at
`0x684` and "Jumping to the first image slot" at `0x68C`, then calls
`fprotect_area(0,0x14000)` at `0x698` (implementation `0x7864`). On failure
`0x674` logs "Unable to find bootable image"; if `CONFIG_BOOT_SERIAL_NO_APPLICATION`
it calls `boot_serial_enter` again at `0x67A` and hangs at `0x67E`. After
`fprotect_area` succeeds `main` calls `pcd_lock_ram` (`0x7A50`, from `0x6AA`), then
inlines `do_boot` (`0x6AE–0x6EE`: loads app vectors, sets MSP/CONTROL, reads reset
vector at `[r7+4]`, `blx r3`); returning would log "Never should get here" at
`0x6F0`. So protection is not a guard around boot-time update processing or around
serial recovery.

### Serial recovery: direct image upload path compiled in

- **Direct upload confirmed by code**, not just strings:
  `flash_area_id_from_direct_image` is present at `0x768` (it uses the 5-byte table
  at `0x10EDF = {5,5,3,2,9}`; the function is compiled only under
  `#if CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD`), and `bs_upload` at `0x3BCC`
  calls it at `0x3CC4` with the decoded `image` field. In a non-direct build that
  callsite would call `flash_area_id_from_multi_image_slot` (`0x744`) with slot 0
  instead.
- `bs_upload` (`0x3BCC`) is also compiled with `BOOT_ERASE_PROGRESSIVELY`: it calls
  `erase_range` (`0x3B68`) and contains `Erasing range 0x%jx:0x%jx` (xref at
  `0x3B94`), `Error %d while erasing range` (`0x3BAE`), and the early
  `flash_area_get_sector(fap, boot_status_off(fap), &status_sector)` failure string
  `Unable to determine flash sector of the image trailer` (xref at `0x3CFA`). That
  string is the progressive-erase trailer lookup in `boot_serial.c`, **not** a
  direct-upload-specific message (it is also the only copy in the image; the
  `bootutil_misc.c` SWAP_USING_MOVE copy is not compiled).
- `boot_serial_input` is at `0x43A8`: it validates the 8-byte nmgr header
  (`cmp r1,#7` at entry), byte-swaps `nh_group`, calls `reset_cbor_state`
  (`0x4384`), and tail-calls `bs_list` (`0x3F20`), `bs_set` (`0x4204`), or
  `bs_upload` (`0x3BCC`) depending on group/id. `bs_set` contains
  `Did not find image with specified hash` at `0x428C` (hash-query path).
- `Enter the serial recovery mode` at `0x51C` is in the helper at `0x50C`
  (`boot_serial_enter`), which calls `boot_serial_start` (`0x4450`). Directly
  reachable upload is therefore serial-recovery image/chunk handling, gated by
  `CONFIG_BOOT_SERIAL_DIRECT_IMAGE_UPLOAD` + `CONFIG_BOOT_ERASE_PROGRESSIVELY`.

### Config flags pinned by second static pass (2026-12-17)

All references checked against `nrfconnect/sdk-mcuboot@v2.0.99-ncs1` (matched NCS
2.6.x tree; `~/ncs/v3.4.0` has the same guards for the strings used). Addresses are
stock file offsets = Thumb PCs with bit 0 clear.

| Flag | Value / confidence | Byte-level evidence |
|---|---|---|
| `MCUBOOT_OVERWRITE_ONLY` / `CONFIG_BOOT_UPGRADE_ONLY` | **on, very high** | `boot_copy_image` is inlined into `context_boot_go` (`0xd64`): block starts at `0x1170` (after `boot_perform_update_hook` call at `0x1164` returns `BOOT_HOOK_REGULAR`), logs `Image %d upgrade secondary slot -> primary slot` (`0x119E`), `Erasing the primary slot` (`0x11A6`), `Image %d copying the secondary slot to the primary slot: 0x%zx bytes` (`0x124E`), calls `boot_copy_region` (`0xCB8`) at `0x1260`, then `boot_write_magic` (`0x7BF0`) at `0x126A`. `insufficient version in secondary slot` (`0xB6E`) is inside `#if defined(MCUBOOT_OVERWRITE_ONLY) && defined(MCUBOOT_DOWNGRADE_PREVENTION)` (`loader.c:786`). Swap-only strings absent (`Starting swap using scratch algorithm`, `Boot source`, `Detected inconsistent status!`, `Cannot upgrade: not all sectors fit inside scratch`). Present `Cannot upgrade: more sectors than allowed` / `slots ... non-compatible` / `slots are not compatible` come from `boot_slots_compatible()` in `swap_scratch.c`, compiled even overwrite-only. |
| `MCUBOOT_OVERWRITE_ONLY_FAST` | **on, very high** | FAST-only `#if` blocks present in inlined copy: `boot_read_image_size` on secondary (`0x1170`→`0x12FA–0x1362`, reads TLV 0x6908/0x6907), `boot_trailer_sz` call (`0x120E` loads `state->write_sz`, `0x1212` calls `0xB5B0`) followed by last-sector trailer erase loop (`0x1216–0x1244`, `boot_erase_region` via `0xCF1C`), and `boot_write_magic` (`0x7BF0`) after copy at `0x126A`. In `mcuboot_config.h` (2.0.99 and 3.4) `CONFIG_BOOT_UPGRADE_ONLY` also defines `MCUBOOT_OVERWRITE_ONLY_FAST`. |
| `MCUBOOT_DOWNGRADE_PREVENTION` | **on, very high** | `insufficient version in secondary slot` only compiled under overwrite-only + downgrade guard (`loader.c:786`); disassembly `0xB4A–0xB7E` checks `slot != primary`, calls compare path (`0xB632` generic, `0x7B00` = `pcd_version_cmp_net` when `curr_img==1`), erases secondary (`0xCF1C`) on failure. |
| `MCUBOOT_VALIDATE_PRIMARY_SLOT` (`CONFIG_BOOT_VALIDATE_SLOT0`) | **on, very high** | In `context_boot_go` revalidation loop, `0x13FC` loads `r1=0` (primary) and calls `boot_validate_slot` (`0xAF4`), then FIH-checks result. That call is only in `#ifdef MCUBOOT_VALIDATE_PRIMARY_SLOT` arm (`loader.c:2484–2498`); `#else` arm would log `bad image magic 0x%lx; Image=%u` (`loader.c:2511`). That string is **absent** (`b'bad image magic' == -1`) while other `BOOT_LOG_ERR` strings exist. Kconfig default `y` agrees. |
| `CONFIG_SINGLE_APPLICATION_SLOT` | **false, very high** | Distinct primary/secondary IDs in slot table at `0x10780` (`5/3` image 0, `2/9` image 1; used by `flash_area_id_from_multi_image_slot` `0x744`), secondary open/validate/copy paths compiled (`0x1170` secondary size read, `0x11BE` secondary ID lookup, loop over two images). `MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` depends on `!SINGLE_APPLICATION_SLOT` and is compiled. `Reset address ...` guard requires `MCUBOOT_IMAGE_NUMBER > 1`, forced to 1 under single-slot. Overwrite-copy code itself is inside `!SINGLE_APPLICATION_SLOT` branches of `mcuboot_config.h`/Kconfig. |
| `MCUBOOT_IMAGE_NUMBER` | **2, high** | Slot table has 4 entries (2 images), `context_boot_go` loops images 0..1 (`0x10C4`, stride `0x58`); `Reset address ...` guard requires `>1`. Image 0 = slot0/slot1 (5/3), image 1 = slot2/slot3 (2/9). |
| `MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` | **on, very high** | `flash_area_id_from_direct_image` at `0x768` with table `0x10EDF = {5,5,3,2,9}` (compiled only under `#if CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD`), called by `bs_upload` at `0x3CC4` with decoded `image` field (non-direct would call `0x744` with slot 0). |
| `MCUBOOT_ENC_IMAGES` / `CONFIG_BOOT_ENCRYPT_IMAGE` | **off, very high** | (1) Compiled string pair `Reset address of image in secondary slot is not in the primary slot` / `Erasing image from secondary slot` (`0xC72`/`0xC7A`) is inside `#if MCUBOOT_IMAGE_NUMBER > 1 && !defined(MCUBOOT_ENC_IMAGES) && defined(MCUBOOT_VERIFY_IMG_ADDRESS)` (`loader.c:836`). (2) `boot_trailer_sz` at `0xB5B0` = `0x300*min_write+0x30`; `0x30` is 4×8-byte fields + 16-byte magic, no two encryption keys (which would add 2×32 bytes or 2×TLV size). (3) No `writing enc_key`/`encrypt`/`AES`/`ECDH` strings; `BOOT_LOG_DBG` not stripped because `writing magic`, `writing image_ok`, `writing swap_info`, `erasing secondary header`, `erasing secondary trailer` are present. |
| `MCUBOOT_LOG` levels | **DBG strings compiled (corrects earlier note)** | DBG messages above are in the image, so `BOOT_LOG_DBG` calls were not stripped; earlier "no DBG" claim is wrong. ERR/WRN/INF also present. |
| Crypto backend | **TinyCrypt, very high** | `bootutil_verify_sig` at `0x940` (called from `bootutil_img_validate` `0x91A`) calls `uECC_secp256r1` (`0x16F0`, body `ldr r0,=0x107AC; bx lr`) at `0xA14`, then `uECC_verify` (`0xC184`) at `0xA24` with hash length `0x20` and curve pointer. Object at `0x107AC–0x1085B` is byte-for-byte TinyCrypt `curve_secp256r1` (`ext/tinycrypt/lib/include/tinycrypt/ecc.h:161`): header `{8,32,256}` at `0x107AC`, p `0x107B0`, n `0x107D0`, b `0x107F0`, Gx/Gy `0x10810/0x10830`, op pointers `0xBCF5,0xBE47,0x156D` at `0x10850/54/58`. CC310 build would call `cc310_ecdsa_verify_secp256r1` and not link TinyCrypt uECC curve/verify; Kconfig default for P256 is `BOOT_ECDSA_TINYCRYPT` (CC310 depends `HAS_HW_NRF_CC310`). |
| `BOOT_MAX_IMG_SECTORS` | **256, very high** | At `0xE70` sectors-read failure path sets `r2=0x100` right before logging `Failed reading sectors; BOOT_MAX_IMG_SECTORS=%d - too small?` (xref `0xE76` → format `0x11018`). Corroborated by sector pointer stride `0x800` per image (`r9 + r5<<11` at `0xDE2`, `sl + r5<<11` at `0xDE8`; 256 × 8-byte `struct flash_sector`) and `boot_trailer_sz` `0x300*align` (`0x300 = 256*3`). |
| `MCUBOOT_VERIFY_IMG_ADDRESS` | **on, very high** | Present string block at `0xC70–0xC7A` is inside its `#if`; Kconfig default `y if BOOT_UPGRADE_ONLY`. |
| `BOOT_ERASE_PROGRESSIVELY` | **on, high** | `erase_range` (`0x3B68`) and logs (`0x3B94`/`0x3BAE`) called from `bs_upload` (`0x3D1E`,`0x3E00`); `bs_upload` has progressive-erase trailer lookup at `0x3CFA`. |
| PCD (bonus) | **compiled, high** | `main` calls `pcd_lock_ram` (`0x7A50`) after `fprotect_area`; overwrite-only downgrade block has image-1 `pcd_version_cmp_net` branch (`0x7B00`) — consistent with `CONFIG_PCD_APP`/`CONFIG_PCD_READ_NETCORE_APP_VERSION` on NCS 2.6. |

### High-confidence function addresses (stock loader)

Thumb PCs, bit 0 clear. "Inlined" entries have no standalone out-of-line function;
address is the block inside its caller.

| Function | Address | Evidence |
|---|---:|---|
| `main` | `0x578` | Calls `boot_serial_enter` `0x660`, `boot_go` `0x666`, `fprotect_area` `0x698`, `pcd_lock_ram` `0x6AA`; logs `Starting bootloader` (`0x5AA`), chainload offset (`0x684`), `Jumping to the first image slot` (`0x68C`), `Protect mcuboot flash failed` (`0x6A2`), `Never should get here` (`0x6F0`). |
| `boot_go` | `0x1490` | Zeroes 188 bytes at `boot_data` (`0x20004BA4`) via `0xD2F2`, calls `context_boot_go` (`0xD64`); called from main at `0x666`. |
| `context_boot_go` | `0xd64` | Opens primary/secondary areas via `0x744`/`0x2310`; calls `boot_validate_slot` (`0xAF4`) at `0xF6A/0xF86/0x13FC`; contains `Failed to open flash area ID`, `Cleaned-up secondary slot`, `panic!`; includes inlined `boot_prepare_image_for_update`/`boot_perform_update`/`boot_copy_image`/`boot_read_image_size`. |
| `boot_copy_image` | **inlined**, block `0x1170–0x12E0` inside `0xD64` | No standalone copy; only xref to its three INF strings; starts after `boot_perform_update_hook` returns `1` at `0x1164`; calls inlined `boot_read_image_size` (`0x12FA`), `boot_trailer_sz` (`0x1212`), `boot_copy_region` (`0x1260`), `boot_write_magic` (`0x126A`), then erases secondary header/trailer. |
| `boot_validate_slot` | `0xaf4` | Contains `insufficient version in secondary slot` (`0xB6E`), `Image in the %s slot is not valid!` (`0xC12`), `Reset address ...` (`0xC72`), `Erasing image from secondary slot` (`0xC7A`); called at `0xF6A/0xF86` (secondary) and `0x13FC` (primary revalidation). |
| `bootutil_img_validate` | `0x77c` | 356-byte frame; SHA-256 over header+payload and TLV loop; called from `boot_validate_slot` `0xBD0`, `bs_list` `0x3FB6`, `bs_set` `0x4344`; calls `bootutil_verify_sig` at `0x91A`. |
| `bootutil_verify_sig` | `0x940` | Called only from `0x77C` at `0x91A`; mbedTLS ASN.1 helpers (`0xB7BC`,`0xB80C`,`0xB7E4`,`0xB554`), TinyCrypt curve at `0x16F0` (`0xA14`), `uECC_verify` (`0xC184`) at `0xA24`. |
| `uECC_secp256r1` / `uECC_verify` / `curve_secp256r1` | `0x16F0` / `0xC184` / data `0x107AC` | `0x16F0`: `ldr r0,=0x107AC; bx lr`; struct matches TinyCrypt exactly; `uECC_verify` called from `bootutil_verify_sig` with 32-byte hash + curve ptr. |
| `boot_serial_enter` | `0x50c` | Logs `Enter the serial recovery mode` (`0x51C`), calls console init (`0x3934`) then `boot_serial_start` (`0x4450`); called from main `0x660` and `0x67A`. |
| `boot_serial_start` | `0x4450` | Terminal of `boot_serial_enter` (`b.w 0x4450` at `0x52A`); serial read loop. |
| `boot_serial_input` | `0x43a8` | Validates nmgr header (`cmp r1,#7`), swaps `nh_group`, calls `reset_cbor_state` (`0x4384`), tail-calls `bs_list` `0x3F20` (`0x43F4`), `bs_set` `0x4204` (`0x43FE`), `bs_upload` `0x3BCC` (`0x4408`). |
| `bs_upload` | `0x3bcc` | 340-byte frame (`sub sp,#0x154`), zcbor decode, calls `flash_area_id_from_direct_image` (`0x768`) at `0x3CC4`, opens area (`0x2310`); contains `Writing at ...` (`0x3D50`), `Error %d post upload hook` (`0x3E24`), `RX: 0x%x` (`0x3C4E`), progressive-erase trailer lookup (`0x3CFA`). |
| `bs_list` / `bs_set` / `erase_range` / `reset_cbor_state` | `0x3f20` / `0x4204` / `0x3b68` / `0x4384` | `bs_list` has `pending/bootable/confirmed/active/permanent` + hash query; `bs_set` has `hash`, `confirm`, `Failed to open flash area ID %d`, `Did not find image with specified hash`; `erase_range` logs `Erasing range`/`Error %d while erasing range`; `reset_cbor_state` initializes encoder. |
| `flash_area_open` | `0x2310` | Iterates `flash_map` ptr (`0x2000211C`) over `flash_map_entries` (`0x109A4` = 16) in 16-byte strides, compares `fa_id` byte, checks `fa_dev` + `device_is_ready` (`0xFC34`). |
| `flash_area_id_from_multi_image_slot` / `flash_area_id_from_direct_image` | `0x744` / `0x768` | `0x744` indexes `0x10780` (`{5,3,2,9}`) by slot (`0`/`1`); `0x768` sign-extends byte from `0x10EDF` if `image_id <= 4`, else `-EINVAL`. |
| `fprotect_area` | `0x7864` | Validates `0x4000` alignment (`orr r0,r1; ubfx #0,#14`), start page `r0>>14`, page count `r1>>14` (=5 for `[0,0x14000)`), writes `0x115` to `0x50003000 + 4*(0x180+page)` (`SPU FLASHREGION[page].PERM` at `0x50003600+4*page`); returns `-EINVAL` on misalignment; called with `r0=0,r1=0x14000` at `0x698`. |
| `pcd_lock_ram` | `0x7a50` | Stores `0x104` to `0x50003700` (`SPU RAMREGION[0].PERM`); called from main `0x6AA`. |
| `boot_trailer_sz` | `0xb5b0` | `mov r3,#0x300; muls r0,r3; adds r0,#0x30; bx lr` = `0x300*min_write_sz + 0x30`; called from inlined `boot_copy_image` at `0x1212`. |
| `boot_status_off` | `0xb5ba` | Calls `flash_area_align` (`0xCF44`), returns `fa_size - 0x30 - 0x300*align`; caller `0x3CE8` (progressive erase trailer lookup in `bs_upload`). |
| `boot_read_swap_state` | `0x7c78` | Reads 16-byte magic at `fa_size-16` (`0x7C88`, offset `fa_size-16`), compares `boot_img_magic` (`0x10D68`), reads swap-info nibble (`0x7CC8`), decodes flags; called from `boot_swap_type_multi` (`0x7D64`) via `0xDBD8/0xDBFC`. |
| `boot_write_magic` / `boot_write_image_ok` / `boot_write_swap_info` | `0x7bf0` / `0x7c44` / `0x7d24` | Log `writing magic; fa_id=...` (`0x7C1E`), `writing image_ok; ...` (`0x7C5C`), `writing swap_info; ... swap_type=0x%x image_num=0x%x` (`0x7D48`); `boot_write_magic` called from inlined `boot_copy_image` `0x126A`. |
| `boot_swap_type_multi` | `0x7d64` | `Secondary image of image pair (%d.) is unreachable. Treat it as empty` (`0x7DA2`), `Image index: %d, Swap type: %s` (`0x7DFA`), `... none` (`0x7E26`); called from `context_boot_go` `0xF5A` and `bs_list` `0x3F46`. |
| `boot_read_swap_size` | **not emitted** | Only source callers are `swap_run()` (`loader.c:1593`, excluded `!MCUBOOT_OVERWRITE_ONLY` swap implementation) and `swap_move.c` (unused). None of the 20 `flash_area_read` (`0xCEC8`) callers has the `fa_size-0x30` 4-byte body; linker GC removed it. Surviving trailer helpers: `boot_trailer_sz` `0xB5B0`, `boot_status_off` `0xB5BA`, `boot_read_swap_state` `0x7C78`, `boot_write_magic` `0x7BF0`. |

Note on `0x3EB8` from earlier scratch notes: `0x3BCC` is the `bs_upload` start, and
`0x3EB8` is a separate helper function after `bs_upload`'s `0x3EB4` literal pool
(not the hash-lookup code; `Did not find image with specified hash` is at `0x428C`
inside `bs_set`, which starts at `0x4204`). Direct upload chunk ceiling remains
`0x400` (serial max receive size); zcbor upload parsing uses 4 `zcbor_state_t`
entries in the 340-byte frame.

## Symbolized reference build already on disk

`refs/COREkunas__RePendant/build/ours/mcuboot/zephyr/zephyr.elf` — 2151 symbols,
54,632 B image. Exposes Zephyr config ABS symbols:

| symbol | value |
|---|---|
| `CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256` / `CONFIG_BOOT_USE_TINYCRYPT` / `CONFIG_BOOT_ECDSA_TINYCRYPT` | 1 |
| `CONFIG_BOOT_ENCRYPTION_SUPPORT` | 1 |
| `CONFIG_SWAP_NONATOMIC` | 1 |
| `CONFIG_BOOT_PREFER_SWAP_OFFSET` | 1 |
| `CONFIG_BOOT_MAX_IMG_SECTORS_AUTO` | 1 |
| `CONFIG_BOOT_VALIDATE_SLOT0` | 1 |
| `CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` | 1 |
| `CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST` | 1 |
| `CONFIG_NCS_MCUBOOT_IMG_VALIDATE_ATTEMPT_COUNT` | 1 |
| `CONFIG_SINGLE_APPLICATION_SLOT` | 1 |
| `CONFIG_UPDATEABLE_IMAGE_NUMBER` | 1 |
| `CONFIG_MCUBOOT_APPLICATION_IMAGE_NUMBER` | 0 |
| `CONFIG_MCUBOOT_NETWORK_CORE_IMAGE_NUMBER` | 1 |
| `CONFIG_MCUBOOT_EXTRA_1/2_IMAGE_NUMBER`, `QSPI_XIP`, `WIFI_PATCHES` | 0xFFFFFFFF |
| `CONFIG_FPROTECT_BLOCK_SIZE` | 0x4000 |
| `CONFIG_BOOT_SERIAL_MAX_RECEIVE_SIZE` | 0x400 |
| `CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE` | 0x40 |
| `CONFIG_PM_PARTITION_SIZE_MCUBOOT_SCRATCH` | 0x1e000 |

**Caveat:** this is a community/our build. `CONFIG_SINGLE_APPLICATION_SLOT=1` and
`CONFIG_BOOT_PREFER_SWAP_OFFSET=1` **contradict** stock (stock has a secondary-slot
swap backend = scratch). Use the ELF as a symbol/function-name donor, **not** as
stock config truth.

## Correction to docs/reference/mcuboot-rea-mining.md

The earlier "lowercase `insufficient version in secondary slot` bounds version
≤ v2.3.0" is false: `~/ncs/v3.4.0/.../loader.c:794` is still lowercase (newer than
v2.4.0). Exact version matching must come from building `v2.0.99-ncs1` and
byte/function diffing.

## Open next steps

1. Build `sdk-mcuboot@v2.0.99-ncs1` for `nrf5340dk/nrf5340/cpuapp` with scratch swap
   config, diff function bytes against stock (Ghidra Version Tracking / radiff2).
2. In `swap_scratch.c`, audit `boot_slots_compatible` / `swap_run` / `boot_copy_sz` /
   `find_last_sector_idx` for unbounded sector-index access with a forged
   `swap_size`/trailer (CVE-2026-16666 class) and eventually the impact of reaching
   loader `0x0–0x13FFF` pre-lock.
3. Audit direct-upload trailer path (`boot_serial.c`) around
   `Unable to determine flash sector of the image trailer`.
