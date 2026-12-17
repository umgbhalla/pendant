# App binary privileged-path audit — mcumgr/SPU/update edge cases (2026-12-18)

Scope: **offline static RE only** of the signed app image in the owner's 1 MiB
app-core backup `dumps/flash/app_00000000-00100000.bin` (SHA-256 `35e53f26…19a2`;
MCUboot header at `0x14000`, body `0x14200–0x93CAC`, TLV to `0x93D42`, app version
`1.1.5 0e21a768aec0`). No device, USB, BLE, network, SWD, `refs/` or `dumps/`
writes were touched. Addresses are flash addresses (= file offsets) and Thumb bit
is cleared. Tools: read-only copy of the stock Ghidra 12.1.3 project (base `0x14000`),
`arm-none-eabi-objdump`, raw pointer/literal scans, and NCS source at `~/ncs/v3.4.0`
for structure/name cross-checks. Confidence labels: **H** high (direct code/data),
**M** medium (matches upstream source but not executed).

Cross-checked existing docs, especially `backup-dump-re-full.md` and
`auth-validation-audit-2026-12-18.md`. This note focuses on app-side paths that
were still missing, imprecise, or contradicted there.

## 1. Ranked findings (new / under-explored)

| Rank | Finding | Relevance to loader / persistent own fw | Confidence |
|---:|---|---|---|
| 1 | **mcumgr `img_mgmt state write` can mark any matching slot pending, including net secondary (slot 3 → NAND area 9) and app secondary (slot 1 → area 3), via unauthenticated BLE SMP.** Handler `0x36CB0` decodes only `hash` (`0x8C7E3`) and `confirm` (`0x8A95D`); hash lookup `0x6E548` scans slots 0..3 through `0x36E44` and returns slot index; `0x36B98(slot, confirm)` maps slot through `0x36530` (`{5,3,2,9}` bytes at `0x8A8A9`) and calls `boot_set_next` `0x47834` on that slot's flash area. For slot 3 / area 9 it writes the **net-secondary NAND trailer** at `0x13BFF0` (magic), `0x13BFE8` (image_ok if `confirm=true`), `0x13BFD8` (swap_info byte `0x12` TEST or `0x13` PERM because image_num nibble=1). | App-side proof that the standard mcumgr API can persistently stage **and mark pending** a net-secondary image over BLE without shell/RAM code. App does no signature check. Loader-side ECDSA gate still decides whether an own-signed net image is accepted; unsigned net code remains the serial-recovery image-3 route (see caveat §2/§6). | H for code path; M for live BLE acceptance |
| 2 | **mcumgr OS group really includes RESET (not just linked).** OS group struct at `0x92938` (group_id 0, count 9, handlers `0x7B3E0`): ID 0 echo `0x37400`, **ID 5 reset write `0x37464`**, ID 6 mcumgr-params read `0x373B8`, ID 8 bootloader-info read `0x37308`. `0x37464` schedules delayed work `0x52590` (`k_work_schedule`) on work object `0x20003038` with delay `0x2000` ticks (r2:r3), returns 0. Coupled with unauthenticated SMP, this gives the missing untethered reset after image staging. | Completes the untethered BLE upload→pending→reset sequence. Still no loader write; only triggers normal boot/serial recovery state machine. | H for handler; M for BLE no-auth (see `backup-dump-re-full.md` / `astra-firmware-plan.md`) |
| 3 | **App does write SPU EXTDOMAIN[0] at boot** — this corrects the earlier statement that the app has “no SPU references”. `0x36148` (function pointer in init table at `0x76D30`) writes `0x10` to `0x50003440` (SPU→EXTDOMAIN[0].PERM; literal `0x361A8` = `0x50003000`, offset `0x440`). A second writer `0x442D0` (called from `0x44204` inside the HCI transport setup at `0x44298`, API pointer in data `0x7B904`) also writes `0x10` to `0x50003440` and clears `0x50005614` (RESET NETWORK.FORCEOFF). `0x10` is SECATTR=Secure, SECUREMAPPING field bits 0..1; live readback `0x12` is consistent with reset-default/RO UserSelectable bits (2) + SECATTR secure (0x10). | Not a loader-write primitive by itself. It means **while the app is running**, network-core bus accesses are Secure by the app's own init (`0x50003440`), independent of PCD. Relevant to H1/H4 threat modelling (malicious net image can reach app SRAM same as before), but still cannot write SPU-locked loader flash from app. | H for write/literal; M for exact field-RO explanation |
| 4 | **mcumgr `img_mgmt` upload is unsigned app-side and its `sha` check is advisory only.** Handler `0x37008` decodes `image,data,len,upgrade,off,sha,match`; inspect `0x366F8` targets secondary slot `(image<<1)^1` via table `0x36530` (`image=0`→slot 1→area 3; `image=1`→slot 3→area 9; `image>1` hits assert string `slot >= 0 && slot < (2 << 1)` at `0x8A764`/`0x8A781`). Completion runs `flash_img_check` (`0x6C69A`) against client `sha`; mismatch only logs `Uploaded image sha256 hash verification failed` and returns `match=false` — upload data is still in flash. `upgrade` is a version comparison (`0x6E57C`/`0x6E47C`), not a signature check. | App-layer acceptance is fully unsigned for both area 3 and area 9. Only MCUboot (loader-side ECDSA; `auth-validation-audit-2026-12-18.md`) blocks own app/net images on normal boot. Also enables untethered **vendor-signed downgrade** (e.g. old full-Wi-Fi 1.1.0 image) to app secondary if loader accepts downgrade. | H |
| 5 | **`mcuboot erase <id>` is a raw whole-area erase and ID mapping is off by one vs earlier notes:** flash-area table at `0x7B19C` has 14×16-byte entries `{id,off,size,dev}` with IDs **0,1,3,4,5,6,7,9,10,11,12,13,14,15** (no ID 2 and no ID 8). Handler `0x4166C` parses an unsigned number (`0x56388`, `uxtb`) then calls `0x708D8` = `flash_area_open` `0x2F2E0` + `flash_area_erase` `0x6C342` over `fa_size`. ID 1 (loader `0..0x14000`) is opened but SPU `WRITE=0,LOCK=1` blocks erase; ID 2/8 return `-2 (ENOENT)` as absent; IDs 4/5/6/7/10 (internal app slot/trailer page) and NAND IDs 0/3/9/11–15 are reachable. | Corrects “ID2 = RAM flash sim” (app table has no ID2; net-primary slot number 2 maps to absent area ID 2). Area 4/5/6/7/10 erases can corrupt primary/app slot/trailer → app-boot failure → serial recovery (H6), not loader write. No auth bypass. | H |
| 6 | **Exact app-side trailer offsets and `boot_set_next` effects.** App implements MCUboot public API (`0x47834` = `boot_set_next(fa,active,confirm)`, `0x475E0` = read swap state, `0x4759C` = write magic, `0x4768C` = write swap_info, `0x71372`/`0x71380` = write/read image_ok). Offsets computed from `fa_size` (`0x7127E`, `0x71372`, `0x4759C`): magic `size-0x10`, swap_info `size-0x28`, copy_done `size-0x20`, image_ok `size-0x18`. Therefore area 5 primary: magic `0xFFFF0`, swap_info `0xFFFD8`, copy_done `0xFFFE0`, image_ok `0xFFFE8`; area 3 NAND: `0xFBFF0/0xFBFD8/0xFBFE0/0xFBFE8`; area 9 NAND: `0x13BFF0/0x13BFD8/0x13BFE0/0x13BFE8`. `mcuboot confirm` `0x4169C→0x708C8→0x47834(area5,active=1,confirm=1)` writes `0x01` at `0xFFFE8` (stock magic good, image_ok unset); `mcuboot request_upgrade [permanent]` `0x416BC→0x478E0(area3,confirm=arg)` writes area 3 trailer (`0xFBFF0` magic, `0xFBFE8` image_ok, `0xFBFD8` swap byte `0x02` TEST / `0x03` PERM). For area 9/state-write `image_num` nibble is 1 (`0x12`/`0x13`). | Gives exact offline state-transition targets. Requests only toggle trailer flags; ECDSA validation remains mandatory at boot. `boot_set_next` BAD-magic+non-active branch erases the whole target area `0x47834→0x6C342` (area 3/9 only for exposed paths). | H |
| 7 | **Internal flash driver / NVMC / KMU / UICR code is standard NCS, not a hidden backdoor.** App contains `nrfx_nvmc.c` (`0x8F525`) code around `0x4A6xx`/`0x449xx` using literal base `0x50039000` with NVMC offsets `+0x400` (READY), `+0x504` (CONFIG), `+0x584` (CONFIGNS); SystemInit errata code around `0x48Bxx` writes `0x50039530=0xBEEF0044` (`system_nrf5340_application.c`); KMU/HUK paths around `0x474xx`/`0x634xx` touch `0x00FF8404/0x00FF8804/0x00FF8810` (UICR KEYSLOT) and KMU `0x50039500` (`SELECTKEYSLOT`). No literal `0x00FF8000`, no direct `0x50039504`/`0x50003600`/`0x50003700`, no `PCD` magics `0xB5B4B3B6`/`0x25BAFC15` anywhere in `0x14000–0x93D42`. | Confirms no hidden app-side APPROTECT/ERASEPROTECT/UICR/loader-write or PCD trigger code. Internal flash access is only via Zephyr `flash_area` APIs on map entries; loader area 1 blocked by SPU. | H |
| 8 | **No hidden factory/test/unlock/serial-recovery command or second update protocol.** Full shell descriptor tree (`0x7767C–0x776DC`) has only the known roots plus deprecated no-op `pendant_settings` (`0x1D919`→`-134`); `devmem` is openly documented root handler `0x31C79`. All BLE tags 1–31 known; tag 1 SetManufacturingMode only writes RAM byte `0x20014FAB` (`0x1B878`), read at `0x1E252`, `0x22E3E`, `0x23F9E` (timing/scheduler/BLE-worker branches; no persistence/privilege); tags 2/5/12 default path; tag 4 log-only stub. No `serial recovery`, `fprotect`, `approtect`, `jtag/swd`, `http/https`/cloud URL or OTA endpoint strings in the active 1.1.5 body (HTTP/wpa strings seen in stale tail `≥0x94000` belong to old 1.0.1). | Negative findings rule out an easy hidden command boot-mode/auth bypass. Persistence still requires SWD or a pre-lock loader/net path. | H |
| 9 | **`mcuboot_info`/`stored_images_info` and slot table corrections:** `stored_images_info` `0x673BA→0x20E60` prints area 5/3/9 headers read-only; `erase_secondary_app_slot` `0x20ECC→0x20EA0→0x708D8(3)`, `erase_secondary_net_slot` `0x20F28→0x20EFC→0x708D8(9)`. OS group / img group handler counts are 9 and 6 respectively (img has only IDs 0,1,5; no slot-info ID6). | Reference detail for harness/attack automation; no extra privilege. | H |

## 2. mcumgr image-group detail (new)

Handler table base `0x7B3B0` (6 × 8-byte `{mh_read,mh_write}` entries; group struct
at `0x92928`: handlers `0x7B3B0`, count 6, group ID 1, translate `0x36DD9`):

| ID | Command | read / write | Stock behavior |
|---:|---|---|---|
| 0 | `image state` | read `0x36AA4`; write `0x36CB0` | Read lists slots; write decodes `hash` + `confirm` (no `image` field). `hash` 32 B finds matching slot in `0x6E548` over slots 0..3 (reads header magic `0x96F3B83D` and TLV SHA256 tag `0x10` via `0x36E44`); without hash it targets slot 0. Calls `0x36B98(slot, confirm)` → `boot_set_next` `0x47834` on slot's area. Slot 3 → area 9, active=false, confirm=true writes PERM pending trailer (`0x13BFF0/0x13BFE8/0x13BFD8`), confirm=false writes TEST pending (`0x13BFF0/0x13BFD8`, no image_ok). Slot 1 → area 3 similarly. Slot 2 → area ID 2 absent, open fails. |
| 1 | `image upload` | write `0x37008` | Decodes `image,data,len,upgrade,off,sha,match`. First chunk (`off=0`) must start with MCUboot magic `0x96F3B83D`, `len>=32`, `size<=area size`; `image=0`→slot1/area3, `image=1`→slot3/area9; `image>1` asserts. Writes chunks to NAND secondary via `flash_img_*`; optional `sha` check is logged into `match` only (does not delete/reject on mismatch). No ECDSA/signature check in app. No automatic pending flag — a separate state-write request is required (except normal mcumgr client may issue it). |
| 2 | (absent) | — | table entry zero |
| 3 | (absent) | — | zero |
| 4 | (absent) | — | zero |
| 5 | `image erase` | write `0x36F8C` | Decodes `slot` (default opposite active slot = 1); target slot map `0x36530`→area; if slot currently has parseable image and `slot_in_use` true returns NO_FREE_SLOT; otherwise erases entire area via `0x36540`. `slot=3` erases net secondary area9; `slot=2` open fails; `slot=0` normally refused as in-use, but after header corruption could erase app primary area5. |

OS group table base `0x7B3E0` (9 entries; group struct `0x92938`, group ID 0,
translate `0x6E589`): ID0 echo `0x37400`; ID5 reset write `0x37464` (delayed
`k_work_schedule` work `0x20003038`, delay `0x2000` ticks); ID6 mcumgr params read
`0x373B8`; ID8 bootloader info read `0x37308`. Other IDs zero. (GATT SMP value
attribute `0x9298C` perm `0x0002`, write callback `0x37654`, no auth check is
documented in `backup-dump-re-full.md`.)

Key caveat for persistent own net code: app-side upload/pending is unsigned, but
normal loader boot still runs `boot_validate_slot` on image1 secondary and
`auth-validation-audit-2026-12-18.md` finds it ECDSA-validated against the vendor
key (PCD `READ_VERSION` happens before signature validation but does not boot the
unsigned net image). Thus BLE SMP + OS reset alone gives untethered **vendor-signed
app downgrade** (e.g. old full-Wi-Fi signed image) and a pre-auth PCD window, not
an unsigned net image; unsigned net execution still relies on the serial-recovery
image-3 direct hook (loader-only, not exposed by app `img_mgmt`). Verify this
loader/app interaction offline before claiming an untethered own-net route.

## 3. Shell `mcuboot*` / flash map / trailer exacts

- `mcuboot` root `0x4170C` prints swap type/confirmed + area 5/3 header/trailer
  state; calls `0x713B4→0x476D8(0)`, `0x70890`.
- `mcuboot confirm` `0x4169C→0x708C8→0x713C2→0x47834(area5,active=true,confirm=true)`.
- `mcuboot request_upgrade [permanent]` `0x416BC` checks optional arg string
  `permanent` (`0x8A8EE`), `0x70880→0x713BA→0x478E0(area3, permanent!=0)`.
- `mcuboot erase <area_id>` `0x4166C` parses unsigned decimal/hex (`0x56388`),
  `uxtb`, `0x708D8(id)` whole-area erase.
- `mcuboot_info stored_images_info` `0x673BA→0x20E60` read-only headers of areas
  5, 3, 9; erase handlers `0x20ECC→0x708D8(3)`, `0x20F28→0x708D8(9)`.
- Flash map `0x7B19C` entries (id, offset, size, device):
  `0:{0,0x10000,NAND}`, `1:{0,0x14000,int}`, `3:{0x10000,0xEC000,NAND}`,
  `4:{0x14000,0x200,int}`, `5:{0x14000,0xEC000,int}`, `6:{0x14200,0xEAE00,int}`,
  `7:{0x14200,0xEAE00,int}`, `9:{0xFC000,0x40000,NAND}`,
  `10:{0xFF000,0x1000,int}`, `11:{0x13C000,0xC3000,NAND}`,
  `12:{0x1FF000,0x1000,NAND}`, `13:{0x200000,0x100000,NAND}`,
  `14:{0x300000,0x17400000,NAND}`, `15:{0x17700000,0,NAND}`.
  No ID2/ID8. `0x2F2E0` loops this table and returns `-2` ENOENT for absent ID.
- Trailer offsets: magic `size-0x10`, swap_info `size-0x28`, copy_done
  `size-0x20`, image_ok `size-0x18`. `0x47834` matches NCS `boot_set_next`
  overwrite-only logic: GOOD+active+image_ok unset → write image_ok; UNSET+!active
  → write magic, optional image_ok if confirm, swap_info TEST(2)/PERM(3) with
  image_num nibble (1 for area 2/9, 0 for 3/5); BAD+!active → erase whole area.
- Stock primary dump state: magic at `0xFFFF0` good, status bytes `0xFF` unset, so
  `mcuboot confirm` is a single-byte write `0x01` at `0xFFFE8`; `request_upgrade`
  on clean area 3 writes magic at `0xFBFF0` etc. on NAND.

## 4. SPU/EXTDOMAIN and internal-flash code detail

- `0x36148` (pointer at `0x76D30`, init table) = NCS `nrf53_cpunet_init`-style
  init: writes `0x10` to `0x50003440`; reads FICR words `0xFF0130/0xFF0134`
  (`0x00FF0000 + 0x130/0x134` via movw base `0xFF0000`); erratum branch toggles
  `0x50005614/0x50005618` (RESET NETWORK.FORCEOFF and errata register) using
  `0x74248`; returns 0.
- `0x442D0` (called from `0x44204`, inside HCI transport setup `0x44298`, driver
  API pointer `0x7B904`) writes `0x10` to `0x50003440` and `0` to `0x50005614`
  (release network core force-off).
- Effective live register `0x50003440=0x12`: SECATTR bit4 set by app writes;
  lower bits read as `0x2` (UserSelectable) in the readback snapshot.
- No code writes `SPU.FLASHREGION` (`0x50003600`), `SPU.RAMREGION` (`0x50003700`),
  `NVMC.CONFIG` via direct literal `0x50039504`, `UICR` base `0x00FF8000`, or
  `fprotect`; the only internal-flash write path is Zephyr `flash_area`/nrfx NVMC
  driver (`0x2F2E0/0x6C342/0x6C318`, nrfx code `0x4A6xx`, READY/CONFIG/CONFIGNS
  at `0x50039400/0x50039504/0x50039584`) acting on map entries the SPU permits.
  `mcuboot erase 1` reaches the driver but is blocked by SPU region permissions.
- `nrf_cc3xx`/HUK paths (`0x634xx`, `0x474xx`, strings `hw_unique_key`,
  `nrf_cc3xx_platform_init`) touch UICR.KEYSLOT config/key words and KMU
  `SELECTKEYSLOT` (`0x50039500`) as expected for HUK/PSA; not APPROTECT/eraseprotect.

## 5. Negative results / closed doors (active 1.1.5 body)

- Full shell command tree reconstructed from `0x7767C–0x776DC` descriptors:
  known roots plus hidden deprecated `pendant_settings` `0x78D60` handler
  `0x1D919` (prints “Use 'config' command instead”, returns `-134`). No
  factory test, unlock, password, loader/update, or debug-mode command.
- BLE tag 1 writes only RAM `0x20014FAB` (getter callers `0x1E252`, `0x22E3E`,
  `0x23F9E`; no flash/settings write, reset clears); tags 2/5/12 dispatch to
  default; tag 4 log-only stub; tags 19/23 log-only; tag 30 RequestData default.
- No active-app strings/code for serial recovery, fprotect, APPROTECT, JTAG/SWD,
  OTA/cloud URL/HTTP/TLS, `net core` PCD update; PCD constants zero hits in
  active body. `Firmware loader`/`Rescue image` at `0x8B673/0x8B683` are standard
  Zephyr HCI vendor-feature names (`hci_core.c`), not update code.
- `crypto get_keys` `0x20F89` exports public keys ID `0x101/0x102` only;
  `crypto gen_keys` `0x21829`/`0x21434`/`0x217F8`; encryption gate RAM byte
  `0x20017012` only; no signing key in app image.
- Factory/reset/shipping paths (`0x1B884` reset; `0x1BB34` factory reset;
  `0x1BC10` shipping/unpair; event handler `0x23C08`) only wipe external
  storage/NAND and reset; do not touch loader/internal app flash. Cold/warm
  shell reboot `0x6C7AB/0x6C7A3` just system reset.
- `settings` storage is custom external NAND/FTL (`settings_storage.c`,
  `storage.c`), not internal flash ID10; no internal NVS strings/backend.
- Stale bytes `≥0x94000` (old 1.0.1 full Wi-Fi build) are outside signed 1.1.5
  app and not executed.

## 6. Recommended offline tests (no device)

1. **Host/Renode app mcumgr state-write test:** build a synthetic area-9 header
   (`ih_magic 0x96F3B83D` + TLV `0x10` digest) and invoke/step `0x36CB0`/`0x36B98`
   with `{hash, confirm:true}` and a matching `0x8A8A9` map; assert writes only at
   `0x13BFF0` (16 B magic), `0x13BFE8=1`, `0x13BFD8=0x13` and return 0; repeat
   `confirm=false` → no image_ok byte, swap_info `0x12`; test slot 2 → ENOENT, no
   write. This also checks the exact slot-3 path without the loader.
2. **App boot EXTDOMAIN trace:** in Renode run from reset through app init and
   assert the store `0x10` to `0x50003440` at `0x36148` and again through HCI
   setup `0x44298→0x442D0`; model register readback with lower SECUREMAPPING bits
   preserved to confirm `0x12`; inspect whether any net-core access is treated
   Secure during normal app runtime before any upload.
3. **`mcuboot erase` / confirm / request_upgrade harness:** call `0x708D8(id)` for
   IDs 1,2,4,5,6,7,8,10,3,9 with SPU model (`0..4=0x115` locked); expect ID1 fault/
   error and ID2/8 ENOENT; snapshot trailer bytes before/after confirm (expect
   `0xFFFE8` 0xFF→1) and request_upgrade (area3 trailer offsets above); test
   area-10 erase plus loader boot to see how magic-unset primary is handled.
4. **Loader image1 secondary gate test:** feed the app-side state-write result
   (area9 pending trailer + unsigned own net header/TLV) into the stock loader
   model; confirm whether `boot_validate_slot(image1 secondary)` ECDSA rejects
   before PCD/copy (per `auth-validation-audit-2026-12-18.md`) or whether a
   vendor-signed operation is required. This settles whether BLE SMP is a true
   untethered own-net route (expected: only pre-auth PCD window; serial image3
   remains the unsigned net route).
5. **Vendor-signed downgrade test (offline):** in loader model stage the signed
   full-Wi-Fi 1.1.0/1.0.1 image into area3, set state-write `{hash,confirm:true}`
   (slot1 pending) or simulate `mcuboot request_upgrade permanent`, and verify
   loader accepts/downgrades and boots that vendor image; note resulting network
   attack surface (old wpa_supplicant/lwIP/HTTP) even without own-firmware bypass.
