# Stock net B0N pre-lock audit (PCD COPY / READ_VERSION)

Date: 2026-12-17. Offline static analysis only; no device interaction.

Target: `refs/axAilotl__limitless-pendant-firmware/net/net-b0n-3686abd4.bin`
(21,984 B, sha256 `3686abd4…`, mapped at net flash `0x01000000`).
Reference sources: `~/ncs/v3.4.0/nrf/samples/nrf5340/netboot/src/main.c`,
`nrf/subsys/pcd/src/pcd.c`, `nrf/subsys/bootloader/bl_validation/bl_validation.c`,
`nrf/include/fw_info_bare.h`, `nrf/modules/mcuboot/hooks/nrf53_hooks.c`,
`zephyr/subsys/storage/stream/stream_flash.c`, `zephyr/drivers/flash/soc_flash_nrf.c`,
and stock app-core loader `dumps/flash/app_00000000-00100000.bin`.

Note: stock B0N is an older NCS build than the local v3.4 tree in a few details
(five `fw_info` offsets `{0,0x200,0x400,0x800,0x1000}` vs seven; older
`stream_flash_init` treats `size==0` as "to end of device"; monotonic-counter
error path differs). Disassembly addresses below are ground truth.

## 0. Verified control-flow map

| Path | Stock B0N address | Notes |
|---|---:|---|
| `main` | `0x010005cc` | |
| first `fprotect_area(0x01000000, 0x8800)` | call `0x010005f0` -> `0x01004036` | locks B0N+provision via net-core ACL |
| `s0_address_read()` | `0x01002530` | reads word at `0x010085a8` = `0x01008800` |
| `pcd_fw_copy_status_get()` | `0x0100254c` | reads `*(u32*)0x20000000`; returns 0 COPY, 1 DONE, 2 FAILED, 3 READ_VERSION |
| READ_VERSION dispatch | `0x0100060c..0x01000616` | `pcd_find_fw_version()` at `0x01002584` |
| READ_VERSION error path | `0x01000618..0x0100061e` | logs, calls `pcd_fw_copy_invalidate()` `0x0100253c` (writes FAIL) |
| READ_VERSION exit | `0x01000622 pcd_done()` `0x01002680`, spin `0x01000626` | **never boots net app** |
| COPY dispatch | `0x01000628` | `pcd_fw_copy_status_get()==0` |
| `data` pointer read | `pcd_cmd_data_ptr_get` `0x01004126` | `ldr r0,[0x20000000,#4]` |
| pre-copy validation | `bl_validate_firmware` call `0x01000634` -> `0x010040ae` | `validate_firmware` `0x010022b0` |
| `pcd_fw_copy` | `0x01002608..0x0100266e` | |
| post-copy validation | call `0x01000656` (`bl_validate_firmware(s0,s0)`) | |
| COPY exit | `pcd_done()` `0x0100065c` -> spin `0x01000660` | **never boots net app** |
| default path (`status` other than COPY/READ_VERSION) | `0x01000666..0x010006aa` | `fprotect_area(0x01008800,0x37800)`, `fw_info_find(s0)`, `bl_boot` `0x010021b0` |

Stock functions: `pcd_find_fw_version` `0x01002584`, `pcd_fw_copy` `0x01002608`,
`pcd_done` `0x01002680`, `pcd_fw_copy_invalidate` `0x0100253c`,
`bl_validate_firmware` `0x010040ae`, `validate_firmware` `0x010022b0`,
`fw_info_find` `0x01002290`, `fw_info_check` `0x01002268`,
`bl_sha256_verify` wrapper `0x01004052` -> `bl_sha256` `0x01004080` ->
SHA-256 core `0x010031f0`, constant-time compare `0x010023c`,
`stream_flash_init` `0x01000d7c`, `stream_flash_buffered_write` `0x01003d82`,
`flash_sync` `0x01000ca0`, erase-page helper `0x01000c4c`,
`memcpy` `0x0100429c`, `memcmp` `0x010041b8`.

## 1. COPY path audit

### 1.1 Inputs from PCD block (`0x20000000`)

Stock app-core loader constructs the block in `network_core_update` / `pcd_cmd_write`:
- `magic = COPY 0xb5b4b3b6` (fixed by MCUboot).
- `data = vtable = flash_sim_base 0x200089f6 + ih_hdr_size`, where `ih_hdr_size`
  is an attacker-controlled `u16` from the uploaded wrapper header (stock loader
  `0x7bbc` `ldrh r3,[r0,#8]`, `0x7bc0` `add r0,r3`; source `nrf53_hooks.c:156-173`).
  Thus `data ∈ [0x200089f6, 0x200189f5]`.
- `len = ih_img_size`, an attacker-controlled `u32` (`0x7bbe`).
- `offset = 0x8800`, fixed at `PCD_NET_CORE_APP_OFFSET` (`pcd.c:205`, stock helper
  `0x7914/0x791e`).

Attacker input is **staged bytes** in the RAM flash simulator plus `ih_hdr_size`
and `ih_img_size`; `magic` and `offset` are not attacker-controlled in the stock
image-3 hook.

### 1.2 Parsing and validation of staged bytes

1. `data` is read once in `main` (`0x01004126`, result in r4) and again inside
   `pcd_fw_copy` (`0x0100264a ldrd r1,r2,[r5,#4]`). No bounds check ties `data` to
   the staging area.
2. `bl_validate_firmware(0x01008800, data)` (`0x010040ae`):
   - `fw_info_find(data)` (`0x01002290`) scans five fixed offsets
     `{0,0x200,0x400,0x800,0x1000}` (table `0x01004528`); reads 12-byte magic.
   - `validate_firmware` (`0x010022b0`) requires:
     `fw_info_check` magic; `fwinfo->address == 0x01008800`;
     `fw_info_find(data) == fwinfo`; `fwinfo->valid == 0x9102ffff`.
     It computes `fwinfo_end = fwinfo+total_size` and `src_end = data+size`
     with explicit carry/overflow rejection (`0x0100231c..0x01002338`: r7/fp
     carry flags checked at `0x01002354`, `0x01002390`). `region_within`
     requires both ends inside `[data, data+size)`. `dst_end = 0x01008800+size`
     carry is rejected (`0x01002372/0x01002378`). `boot_address` must be in
     `[dst,dst_end)`; `reset_vector = *(u32*)(data + (boot_address-dst) + 4)`
     must also be in `[dst,dst_end)` (`0x010023e0..0x01002402`). Pointer
     arithmetic is 32-bit and can wrap only for near-4 GiB `size`, which would
     require hashing ~4 GiB and is not a practical bypass.
   - `validation_info_find(data+size, 4)` scans five byte offsets for the 12-byte
     validation magic; checks `val_info->address == fwinfo->boot_address`.
   - `bl_crypto_init()` is a stub returning 0 (`0x01004044`).
   - `bl_sha256_verify(data, size, val_info->hash)` hashes `size` bytes from
     `data` into a fixed 32-byte stack buffer (`0x01004052`, stack sub `0x24`) and
     compares 32 bytes constant-time (`0x010023c`; returns 1 on equal, then
     `bl_sha256_verify` returns 0). Stock B0N is hash-only (no ECDSA).
   - Monotonic version check: stock compiles `get_monotonic_version`
     (`0x0100408a`); if the call returns an error the external path skips the
     `fwinfo->version >= stored` comparison (`0x01002342` -> `0x0100238a`). Not a
     memory-safety issue; attacker can set `version=0xffffffff` anyway.
3. If validation passes, `pcd_fw_copy(fdev)` (`0x01002608`):
   - magic recheck `0x01002614/0x0100261a`; mismatch returns `-EFAULT`.
   - `stream_flash_init(&stream, fdev, buf[512], 512, offset, 0, NULL)`:
     call site `0x01002616..0x01002632`. Register/stack map: r0=`sp+0x14` ctx,
     r1=fdev, r2=`sp+0x38` 512-byte stack buffer, r3=512, `[sp]=offset`
     (from PCD), `[sp+4]=0` (size), `[sp+8]=0` (cb).
   - Stock `stream_flash_init` (`0x01000d7c`): checks nonnull; computes write
     block size and checks `512 % block == 0`; `inspect_device` sums page sizes
     (`0x01000dba..0x01000dc8`) to `0x40000` and requires `total_size >=
     offset + size` (r8=offset, r6=0; on overflow no wrap at `+0`); checks
     `offset % block == 0`; stores fields; because `size==0` it sets
     `available = total_size - offset` at `0x01000dfa/0x01000dfc`
     (`0x40000-0x8800 = 0x37800`); stores `erased_up_to = -1` at
     `0x01000e0c`. (Current NCS v3.4 source differs: it rejects `size==0` and
     passes partition `size`; stock behavior is captured by disassembly.)
   - `stream_flash_buffered_write(ctx, data, len, true)` at `0x01002650`.
     Stock bounds check `0x01003d90..0x01003d9c`: `bytes_written + buf_bytes +
     len > available` returns `-ENOMEM`. At entry both counters are 0, so only
     `len <= 0x37800` passes; a huge `len` cannot wrap because `0+0+len` is the
     value compared.
   - Loop copies in 512-byte chunks into the 512-byte stack buffer
     (`0x01003da0..0x01003df6`), calls `flash_sync` (`0x01000ca0`); remainder
     `<512` copied into buffer. No stack overflow: buffer is 512, `buf_bytes`
     never exceeds 512; padding at `0x01000cd2..0x01000cf4` adds at most
     `write_block_size-1` (3) bytes and only when `buf_bytes <512`. With
     `offset=0x8800`, `available=0x37800` (both 4-byte and 0x800-page aligned),
     padded write length never exceeds available. Erase helper `0x01000c4c`
     gets page info for last byte of each chunk, erases that 0x800 page once,
     and `flash_erase`/`flash_write` pass through `flash_nrf_*`, which
     independently enforces `0 <= addr < 0x40000` and `len <= 0x40000-addr`
     (`soc_flash_nrf.c:103-114,192-231,233`).
   - Therefore COPY **writes only** to net flash `[0x01008800, 0x01040000)`.
     It cannot overwrite B0N (`0x01000000..0x010055df`) or provision
     (`0x010085a8..0x010087af`) and cannot write past the 256 KiB net flash.
   - `pcd_fw_copy` returns 0; `main` revalidates from net flash (`0x01000656`),
     then `pcd_done()` and spins at `0x01000660`.
4. Validation can be satisfied deliberately: the attacker controls all staged
   bytes and supplies the matching SHA-256 in the validation record; there is no
   signature check. This is the known unsigned net-image path, not a memory write.

### 1.3 Out-of-bounds *read* / info leak in COPY (finding B)

`pcd_fw_copy` copies `pcd_cmd_p->len = ih_img_size` bytes, bounded only by net
flash available (`0x37800`), from `pcd_cmd_p->data = 0x200089f6 + ih_hdr_size`.
The validation before copy checks only `fwinfo->size` bytes (attacker chooses a
small `size` and matching hash); it does **not** constrain `len` to the 0x40000
staging range. Since `ih_hdr_size` can be up to `0xffff`, choose e.g.
`ih_hdr_size=0xffff` -> `data=0x200189f5`, `len=0x37800`; read range ends at
`0x200501f5`, while staging ends at `0x200089f6+0x40000=0x200489f6`.
Bytes `0x200489f6..0x200501f4` (up to `0x77ff` bytes) are read from non-staging
app SRAM (MCUboot stack/globals/residual SRAM) and written verbatim into net
flash tail (physical offsets `0x01038801..0x0103ffff` for the max case).
Post-copy revalidation still passes: it hashes only `fwinfo->size` bytes from the
start of the copied net image, where the copied prefix is the attacker-crafted
staging data and includes validation info. The attacker's unsigned net app,
booted later by B0N default path after app startup, can read its own net flash
and exfiltrate the leaked bytes. This is a read-only info leak (no loader write
or PC control), bounded to the tail `[staging_end, data+len)`.

## 2. READ_VERSION path audit

### 2.1 B0N behavior

`pcd_find_fw_version` (`0x01002584`):
- requires `magic == 0xdca345ea` (`0x0100258c..0x01002594`);
- scans **hardcoded** base `0x01008800` with five offsets table `0x0100453c`
  (`0x010025ba..0x010025de`), memcmp 12-byte magic at `0x010025cc`;
- on match (`0x010025e0`):
  - `r1 = fw_info + 0x14` (`&firmware_info->version`, `0x010025e4`);
  - `r2 = [0x20000008] = pcd_cmd_p->len` (`0x010025e8`);
  - `r0 = [0x20000004] = pcd_cmd_p->data` (`0x010025ea`);
  - calls `memcpy(r0, r1, r2)` at `0x010025ec` -> `0x0100429c`;
  - writes `pcd_cmd_p->len = 4` (`0x010025f2`);
  - returns 0.
- This matches NCS `pcd.c:102` exactly: unchecked
  `memcpy(pcd_cmd_p->data, &firmware_info->version, pcd_cmd_p->len)`; there is
  no upper bound and the app-side API only checks `len < 4`
  (`pcd.c:244`, stock app loader `0x79c8..0x79cc`).
- `main` then calls `pcd_done()` and spins at `0x01000626`; it does not boot net
  app. On error it writes FAIL then immediately DONE and spins.

**Latent arbitrary-write bug (finding A):** if `len` (and/or `data`) can be
attacker-chosen with magic READ_VERSION, this memcpy gives an arbitrary-length
write of net-flash bytes (from `0x01008800+offset+0x14`, attacker-controlled
after an image-3 net install) into app SRAM. With the stock app-core caller's
fixed `data=&version` stack pointer and attacker `len`, overwriting ~`0x2020`
bytes reaches saved `r4..r8/lr` at `sp+0x2008..0x201c` of `pcd_version_cmp_net`
(saved LR at `sp+0x201c`), giving MCUboot pre-lock control-flow hijack.

### 2.2 Who sets data/len in normal boot; can attacker influence them?

- Normal READ_VERSION caller is `pcd_version_cmp_net` (stock app loader `0x7b00`)
  from `boot_validate_slot` for image-1 secondary under
  overwrite-only+downgrade-prevention (`loader.c:730-742`; NCS hook
  `nrf53_hooks.c:40-72`). Stock disassembly `0x7b0e..0x7b18`:
  `add r0,sp,#8; str r3,[r0,#-8]!` sets `version=0` at `sp`, then
  `movs r1,#4; bl 0x79c4` calls `pcd_network_core_app_version(buf=sp, len=4)`.
  **`data` is a stack address and `len` is the immediate 4**; neither comes from
  the NAND/image1 secondary header or trailer.
- `pcd_network_core_app_version` (`0x79c4`) validates only `len >= 4`
  (stock `cmp r2,#3; bls`), sets SPU EXTDOMAIN, and falls into `0x78f8`, which
  performs `pcd_cmd_write` inline: writes `magic`+`data` atomically
  (`0x7918 strd r0,r1,[r4]`), `len` (`0x791c`), `offset=0x8800` (`0x791e`)
  **before** releasing network core FORCEOFF. Source `pcd.c:183-195,197-238`.
- Stale PCD block: MCUboot startup clears BSS `0x200024d0..0x2004bf20` but not
  `0x20000000`; however every stock MCUboot PCD operation rewrites all four
  fields via `pcd_cmd_write` before releasing FORCEOFF, so stale fields are
  never consumed on those paths. Fresh B0N boot post-lock (app startup releasing
  net core) can see a stale magic, but that is after loader lock and the only
  possible retained READ_VERSION commands were written by MCUboot with len=4.
  The app cannot rewrite the PCD block while running because
  `pcd_lock_ram(true)` (stock app loader `0x7a50`: writes `0x104` to
  `0x50003700`) locks it READ+LOCK, and reset removes app execution before
  MCUboot starts.
- Image-1 secondary trailer path: attacker can trigger the READ_VERSION call
  (crafted NAND area 9 header/trailer) and can control the installed net
  image's `fw_info.version`/following bytes, but cannot change the PCD
  `data`/`len`/`offset` written by MCUboot. B0N copies exactly 4 bytes to the
  stack local. No overflow, no pre-lock hijack.
- Other callers of `pcd_network_core_app_version`: only `pcd_version_cmp_net`
  in NCS sources (plus tests). No app/shell command passes attacker length.

## 3. Pre-lock hijack impact assessment (conditional)

If a B0N hijack existed during COPY (e.g. PCD block tampering plus finding A):
- The hijacked code runs on the net core while app-core MCUboot is pre-lock and
  `fprotect_area(0,0x14000)` has not run. Net core accesses carry Secure
  attribute via SPU EXTDOMAIN (`EXTDOMAIN[0].PERM` written in the PCD helpers;
  live unit capture `0x12` = SECATTR + SECUREMAPPING_UserSelectable).
- **Proven/spec-plausible primitive via app SRAM:** PCD already proves net core
  can read app SRAM at `0x20000000`/staging (`0x200089f6+`); full 512 KiB reach
  under Secure EXTDOMAIN is inference I1. Writing MCUboot stack (known
  `0x2004f...`) or RAM globals (`flash_map` `0x2000211C`, serial state,
  function pointers) yields pre-lock app-core code execution (H1/H2), after
  which app-core shellcode can drive app NVMC to rewrite loader while code runs
  from SRAM. Confidence medium-high on spec, unverified on silicon for regions
  beyond shared pages.
- **Direct loader write from net core:** would require the network core bus to
  reach app-core NVMC (`0x50039504`), app-core flash `0x00000000..0x13ffff`
  (or flash controller), and SPU/peripheral windows, and perform app NVMC
  CONFIG/poll stores; pre-lock SPU FLASHREGION defaults are expected writable
  (`0x17`; reset defaults not measured on unit). Spec/Q&A indicate external
  domain can reach app peripherals with Secure attribute, but this is unproven
  on silicon/current Renode models. Confidence low-medium; not needed if SRAM
  stack/flash_map hijack works.
- Either way B0N's own `fprotect_area(0x01000000,0x8800)` only ACL-locks net
  B0N/provision; it does not protect app-core loader flash.

## 4. Ranked findings

1. **A (latent critical, reachability blocked in stock): unchecked
   `memcpy` length in `pcd_find_fw_version` READ_VERSION path.**
   Stock B0N `0x01002584.e4..ec` (`memcpy` at `0x010025ec`; source `pcd.c:102`).
   Input: PCD `{magic=READ_VERSION,len=N,data=ptr}`. Preconditions: ability to
   make B0N consume attacker `len` — not found in stock: app-core
   `pcd_version_cmp_net` (`0x7b18`) passes literal `4` and stack `&version`;
   `pcd_cmd_write` (`0x7918-1e`) rewrites all fields before net release; PCD
   RAM is locked during app. Impact if reachable: arbitrary write / MCUboot
   stack overflow pre-lock (saved lr at offset `0x201c` from `sp`), potentially
   control-flow hijack. Confidence: code bug high; stock unreachability high.
   Offline test: Unicorn/Renode load B0N; call `0x01002584` with crafted PCD
   block and net flash fw_info; verify len=4 writes 4 bytes, len=0x2020
   overwrites saved LR. Separately run stock app loader `0x7b00` / `0x78f8`
   with crafted image-1 secondary header and watch writes at `0x7918-1e`:
   assert len always 4, data always stack pointer, fields written before
   FORCEOFF release.

2. **B (medium severity info disclosure, high confidence): COPY OOB read past
   `0x40000` flash-simulator staging into app SRAM, exfiltrated to net flash.**
   Stock B0N `pcd_fw_copy` `0x0100264a` reads data/len without staging bounds;
   stream_flash bound `0x01003d90..9c` allows len up to `0x37800`; app loader
   `0x7bbc-0x7bc0` lets `ih_hdr_size` shift `data` up to `0x200189f5`.
   Input: image-3 uploaded wrapper with `ih_hdr_size` e.g. `0xffff`,
   `ih_img_size=0x37800`, valid self-hash `fw_info` at `vtable+0x200` (small
   `fw_info->size`, e.g. `0x2000`), so pre/post hash checks pass. Preconditions:
   serial recovery image-3 upload access. Impact: up to `0x77ff` bytes of app
   SRAM beyond `0x200489f6` (stack/globals/residual SRAM) copied to net flash
   tail and readable by attacker net app after normal boot; no write outside net
   flash, no PC control. Confidence high static (needs emulator trace to
   confirm mapping/post-copy validation). Offline test: fill staging + sentinel
   SRAM beyond staging; craft wrapper as above; run stock app hook `0x7ba0` and
   B0N `0x010005cc` in Renode/Unicorn with mocked flash device; assert
   validation returns true, copy succeeds, net flash tail matches SRAM
   sentinels, and no write occurs outside `[0x01008800,0x01040000)`.

3. **C (low, logic): READ_VERSION failure writes FAIL then immediately DONE.**
   Stock B0N main `0x0100061e` (`pcd_fw_copy_invalidate` -> FAIL) followed at
   `0x01000622` by `pcd_done` -> DONE. If app polls after the overwrite, it sees
   DONE and treats version read as success while version remains 0. Could weaken
   net-core downgrade comparison; no memory corruption/loader impact. Source
   `main.c:89-94`. Confidence high; offline test: set B0N net flash with no
   fw_info magic, run READ_VERSION, observe final magic DONE not FAIL.

4. **D (low/hardening): `pcd_fw_copy` passes `size=0` to older
   `stream_flash_init` (`0x0100261e` / `0x01000df8-0x01000dfc`), making
   `available=device_size-offset`.** Stock offset fixed `0x8800` gives same
   `0x37800`; if offset ever attacker-controlled, `offset=0` would let writes
   cover B0N/provision unless stopped by net ACL; eraser also assumes chunk
   alignment/page geometry. No stock exploit. Offline test: mock
   `stream_flash_init` with offset 0 and assert this implementation would permit
   write range 0..0x40000 (documenting why offset must stay constant), and test
   net ACL blocks writes to `[0x01000000,0x01008800)`.

## 5. Bottom line

- **No write outside intended net app flash, no overwrite of B0N/provision, no
  arbitrary PC/control flow, and no attacker net-code execution found in stock
  B0N COPY/READ_VERSION with stock MCUboot-supplied PCD fields.** COPY params
  are bounded by `available=0x37800` and both stream_flash and flash_nrf driver
  checks; READ_VERSION stock caller fixes `len=4`, `data` to a valid stack slot;
  B0N spins after both paths and never calls `bl_boot`.
- **B0N is not fully bounds-safe:** finding A is a latent unchecked memcpy
  arbitrary write if PCD len/data can be tampered; finding B is a concrete
  attacker-triggerable out-of-bounds read/info leak into net flash.
- **Consequence:** the stock pre-lock Secure net-core window is still not an
  exploit path for loader replacement unless a separate way to tamper the PCD
  command block (or make app-core MCUboot pass attacker len to READ_VERSION) is
  found, or new silicon behavior enables H1/H2/H4/H8.
