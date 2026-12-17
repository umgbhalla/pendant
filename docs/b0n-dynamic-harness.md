# Offline dynamic harness + findings for stock net-core B0N (Unicorn)

Date: 2026-12-18. Scope: **offline only** (no USB/device, no probe, no flashing).
Target: `refs/axAilotl__limitless-pendant-firmware/net/net-b0n-3686abd4.bin`,
21,984 B (`0x55e0`), sha256 `3686abd4…`, mapped at net-flash `0x01000000`.
All runs used the local `build/re-venv` (unicorn 2.1.4, capstone 5.0.7).

## Harness

| Path | Role |
|---|---|
| `build/b0n-harness/b0n_emu.py` | Unicorn Cortex-M33 Thumb-2 emulator for the stock B0N binary, flash/NVMC/ACL/clock models, hooks, reset→main snapshot |
| `build/b0n-harness/run_suite.py` | 369-case deterministic test suite + mutation fuzz; writes `results.json` |
| `build/b0n-harness/results.json` | Every case input/result (reviewed 2026-12-18) |

Run:

```sh
cd /Users/zeus/hub/pendant
build/re-venv/bin/python build/b0n-harness/run_suite.py
# ~6 s, exits 0, prints SUITE: PASS
build/re-venv/bin/python build/b0n-harness/b0n_emu.py   # smoke test
```

### Emulated memory map

| Range | Size | Model |
|---|---|---|
| `0x01000000–0x0103FFFF` | 256 KiB | Net flash, mutable; B0N at 0, provision at `0x010085A8` (from `net-provision-1.1.5-release.bin`), optional stock net app at `0x01008800` |
| `0x20000000–0x2007FFFF` | 512 KiB | App-core SRAM/staging; RAM flash simulator at `0x200089F6..0x200489F6` (erased `0xFF`); PCD cmd struct at `0x20000000` |
| `0x21000000–0x2100FFFF` | 64 KiB | Net-core RAM (stack/bss; reset SP `0x21000D98`, PSP `0x21000998`) |
| `0x01FF0000–0x01FFFFFF` | unmapped→modeled | FICR (`CODEPAGESIZE=0x800` @`+0x220`, `CODESIZE=0x80` @`+0x224`, `TRIMCNF[0]=0xFFFFFFFF` terminator) |
| `0x40000000–0x41FFFFFF` | peripherals | Zero-backed; CLOCK tasks/status and NVMC/ACL modeled |
| `0xE0000000–0xE00FFFFF` | SCS | Mapped zero-backed |

### Stubs/hooks

- **Execution:** stock reset at `0x010012D5` runs Zephyr cstart to `main` (`0x010005CC`); snapshot of CPU+RAM taken there and restored per test. `main` then runs full stock dispatch.
- **WFE:** Unicorn 2.1.4 MCLASS does not implement `WFE`; the only WFE in stock B0N (idle loop `0x010014D4`) is skipped as a NOP.
- **Console/logs:** entry hooks at `0x01003B12`/`0x01003D5C` capture the static format string in `r0` and return immediately (no UART model). Assert/fatal at `0x01003D32`/`0x01003D40` stop.
- **Clock:** write hook on `CLOCK_NS` (`0x41005000`): HFCLK/LFCLK start sets `EVENTS_*` and `*CLKSTAT` ready bits so Zephyr clock init completes.
- **NVMC/flash:** flash writes/erases are intercepted at the stock driver stores `0x01002C52` (`str r1,[r0]`, word program, AND semantics) and `0x01002C98` (`str r2,[r0]`, page erase, fills 0x800-byte page with `0xFF`). `READY` (`0x41080400`) reads 1. Any other store into the flash range is flagged as a direct write and stops.
- **ACL/fprotect:** `fprotect_area` (`0x01004036`→`0x0100207C`) reads/writes the real `ACL[0..7]` registers at `0x41080800+16n`; model blocks write/erase if an active region has `PERM & 2` (READ_NO_WRITE) and covers the target. Main sets region 0 = `ADDR 0x01000000, SIZE 0x8800, PERM 2` before PCD dispatch, matching stock (B0N + provision).
- **Watchpoints:** all app-SRAM writes, all flash writes/erases/blocked attempts, execution in app SRAM/net RAM/net flash outside B0N code, unmapped fetch/read/write, invalid instructions. `pcd_fw_copy`/`pcd_find_fw_version`/`bl_validate_firmware` entries are counted; logs cap.
- **Invocation:** tests program the PCD command struct at `0x20000000` and
  staging bytes via `B0NEmulator.setup_case(magic, data, len, offset, ...)`,
  then call `run_to_stop()`. The stock reset snapshot restores `main`
  (`0x010005CC`) and lets real stock `main` dispatch call
  `bl_validate_firmware`, `pcd_fw_copy`, `pcd_find_fw_version`/READ_VERSION
  and `fw_info_find`; no target function is stubbed.
- **PCD entries exercised from `main`:**
  - `pcd_fw_copy_status_get` `0x0100254C` reads magic at `0x20000000`
  - `pcd_find_fw_version` `0x01002584` (READ_VERSION); scan table at `0x0100453C` = `{0,0x200,0x400,0x800,0x1000}`; memcpy call `0x010025EC`; then `len=4` at `0x010025F2`
  - `pcd_fw_copy` `0x01002608` → `stream_flash_init` `0x01000D7C` (ctx `sp+0x14`, 512-B buf `sp+0x38`, offset from PCD+0x0C, **size=0**, cb=NULL) → `stream_flash_buffered_write` `0x01003D82` (data PCD+4, len PCD+8, flush=1)
  - `pcd_done` `0x01002680`; `pcd_fw_copy_invalidate` `0x0100253C`
  - `bl_validate_firmware` `0x010040AE` → `validate_firmware` `0x010022B0`; `fw_info_find` `0x01002290`; hash check `0x01004052`
- **App-core hook model (`serial_hook_model`):** follows stock bootloader `0x7BA0` disassembly: `ih_magic==0x96F3B83D`, `ih_hdr_size` u16 at +8, `ih_img_size` u32 at +12, `data=0x200089F6+ih_hdr_size`, requires `*(u32*)(data+4)>0x01000000`, sets PCD `{COPY, data, ih_img_size, 0x8800}`.

## Test matrix (369 cases, 0 unexpected anomalies)

| Group | Cases | Result |
|---|---:|---|
| baseline (stock READ_VERSION, full stock COPY, crafted valid image) | 3 | pass; stock COPY reproduces `net-app-1.1.5-release.bin` byte-for-byte |
| COPY len sweep (`0,1,2,3,4,…,0x29b04,0x37800,0x37801,0x40000,0xFFFFFFFF,…`, stock app staged, + len=0 no-app) | 45 | see findings; no overrun/PC control |
| COPY direct offset sweep (`0,1,2,3,4,…,0x87FC,0x8800,0x9000,0x3FFFC,0x40000,0xFFFFFFFF`) | 25 | unaligned/>flash rejected; ACL blocks attempts below `0x01008800` |
| COPY direct data edge (`0,0x20000000,staging edges/beyond,app SRAM end,0xFFFFFFFC`) | 19 | only faults at unmapped/data-pointer edges; no writes |
| serial-reachable malformed headers/fw_info/TLV | 55 | NULL deref bug or clean FAIL/success; details below |
| READ_VERSION malformed fields / targets | 21 | overflow/PC-control demos (latent); error-path DONE bug |
| other PCD magic values (`0,DONE,FAIL,LOCK_DEBUG,unknown`) | 5 | all take default `bl_boot` path (LOCK_DEBUG disabled in stock) |
| `stream_flash_init(size=0)` boundary tests | 4 | confirmed available = flash_size - offset |
| mutation fuzz: serial crafted image (120), serial stock header (12), direct PCD fields (60) | 192 | no unexpected writes/exec/timeout; expected NULL-deref crash variants |

## Findings

### 1. Reachable NULL-pointer dereference in `validate_firmware` (crash/DoS) — HIGH confidence

`bl_validate_firmware(dst, src)` calls `fw_info_find(src)`; if no 12-byte
`fw_info` magic exists at `src+{0,0x200,0x400,0x800,0x1000}`, it returns NULL.
`validate_firmware` (`0x010022B0`) then executes:

- `0x010022C0: ldr r7,[r2,#0xc]`  (`fwinfo->total_size`, r2=NULL)
- `0x010022C2: ldr.w r8,[r2,#0x10]` (`fwinfo->size`)

because the source computes `fwinfo_end` / `fw_dst_end` / `fw_src_end` from
`fwinfo->...` **before** the `if (!fwinfo)` check (also visible in
`~/ncs/v3.4.0/nrf/subsys/bootloader/bl_validation/bl_validation.c:420–424`).
On nRF5340 net core address `0xC` is unmapped; the dynamic harness stops at
`unmapped read addr=0x0000000c size=4 pc=0x010022c0` (72 test cases hit this
exact fault). No writes/PC control; PCD magic stays `COPY` (`0xB5B4B3B6`).

Two serial-recovery **image-3 COPY** reachable triggers:

- **Trigger A (first validation):** staged `data` has no `fw_info` magic.
  Minimal staged input: image3 header with `ih_magic=0x96F3B83D`,
  `ih_hdr_size=0x200`, `ih_img_size=0x100`, rest of staging erased `0xFF`.
  App hook passes because `*(u32*)(data+4)=0xFFFFFFFF > 0x01000000`; it issues
  PCD `{COPY, 0x20008BF6, 0x100, 0x8800}`. B0N faults in first validation
  before `pcd_fw_copy`. Test: `serial_header_only_no_fwinfo`
  (`validate_calls=1, pcd_copy_calls=0, pcd magic remains COPY`).
  Any staged payload without magic at the five scan offsets (corrupted magic
  bytes 0–11, shifted magic, all-zero/all-FF with a high dummy vtable[1])
  does the same.
- **Trigger B (second validation):** first validation passes, `pcd_fw_copy`
  succeeds, but copied destination lacks `fw_info` magic. With a full stock
  net app staged at `data=0x20008BF6` and header `ih_img_size` in
  `0x001..0x20B`, the copy erases page `0x01008800` and writes only `len`
  bytes, truncating the `fw_info` magic at app offset `0x200`. Second
  validation `bl_validate_firmware(0x01008800,0x01008800)` gets
  `fw_info_find(...)==NULL` → same fault at `0x010022C0` after 1 erase + up to
  132 write events, PCD magic still `COPY`. `ih_img_size=0x20C` completes
  `fw_info` magic and fails cleanly (hash mismatch, `pcd magic=FAIL`), proving
  the boundary. Tested in `serial_stock_truncated_0001`, `_0100`, `_0200`,
  `_020b` (all crash) vs `_020c` (clean `thread_exit_return`). Also reachable
  with a small crafted 0x330-byte self-hash image whose `fw_info` is at
  `+0x200` and PCD `len` 1..0x20B.
  With `len=0` on a unit whose net flash at `0x01008800` has no `fw_info`
  magic, first validation passes from staging and second validation faults
  immediately (0 flash events).

**Consequences:** pre-lock B0N faults in PCD COPY while PCD magic remains
`COPY` (never `DONE`/`FAIL`). App-core `network_core_finished_check_handler`
does not tidy `EXTDOMAIN[0]` while status is COPY, and
`boot_reset_request_hook` returns BUSY while COPY
(`~/ncs/v3.4.0/nrf/modules/mcuboot/hooks/nrf53_hooks.c:201–209`). This is a
pre-lock DoS / stall and leaves the Secure EXTDOMAIN window open with no
attacker net code running; no memory corruption or code exec. Recovery likely
needs pin/power reset (not tested on device). Hardware exception entry/fault
handler end state was not simulated; address `0x0` is assumed unmapped on
CPUNET per Zephyr DTS/memory map.

### 2. Reachable COPY OOB read of app-core SRAM beyond staging (finding B) — HIGH confidence

`pcd_fw_copy` trusts `pcd_cmd_p->data`/`len`. With image3 header
`ih_hdr_size=0xFFFF`, `ih_img_size=0x37800`:
`data = 0x200089F6 + 0xFFFF = 0x200189F5`, copy range =
`0x200189F5..0x200501F4`. Staging ends at `0x200489F6`, so **`0x77FF` bytes
(30,719 B) beyond the RAM flash simulator** are read from app-core SRAM and
written to net flash. Both validations pass with a crafted valid self-hash
image at `data` (`fw_info` at `+0x200`, size `0x300`), because validation only
hashes the declared small image while `pcd_fw_copy` copies the full PCD `len`.
Test `serial_copy_oob_read_beyond_staging`: `DONE`, 111 erases/56,832 writes,
write range `0x01008800..0x0103FFFC` (last word), sentinel pattern placed at
`0x200489F6` appeared at `0x01038801` (`oob_sentinel_match=True`). 14,171 flash
events lie beyond the stock net-app end `0x01032304` but still inside the S0
partition `[0x01008800,0x01040000)`. The overread range includes the app-core
MCUboot stack area (`SP` top `0x2004F860` per `docs/prelock-sim-harness.md`),
so it can leak full stock app/loader stack bytes into net flash (readable by
an attacker net app after boot/update) — info disclosure, not B0N write.
With `offset` fixed at `0x8800` the write never leaves the S0 partition.
(Note the app-core hook also fails to bounds-check `data+len` against
staging, but B0N is the gate that still copies it.)

### 3. Latent arbitrary-length/arbitrary-pointer write in `pcd_find_fw_version` (finding A) — HIGH confidence, NOT serial-COPY reachable

`0x010025E0–EC` does `memcpy(pcd_cmd_p->data, fw_found+0x14, pcd_cmd_p->len)`
where `pcd_cmd_p->data=[0x20000004]`, `len=[0x20000008]`, and the source is
**net flash** at `0x01008800 + slot + 0x14` (`fw_info->version` and following
bytes; matches static audit §2.1; it is not a stack local).
Dynamic: len=4 writes 4 bytes (`01 00 00 00`, stock version 1) and then sets
PCD len=4; len=0x2020 writes 0x2020 bytes (8,224 byte stores) of contiguous
net-flash bytes. Stock app core `pcd_version_cmp_net` (app bootloader
`0x7B00`) always passes `data=&version` (its own stack word) and `len=4`
(`0x7B16 movs r1,#4`), and B0N runs before any uploaded net app; so this
cannot be reached through normal READ_VERSION or serial image3 alone. If
PCD fields were ever attacker-controlled, even `len=4` with
`data=0x21000D5C` (saved LR slot in the net-core stack frame, SP=`0x21000D60`)
overwrites the return address from the attacker-controlled net-flash version
word and gives PC control. Demonstrated with targets `0x20010001` (exec in
app SRAM) and `0x01008801` (exec in attacker net-flash region) — both stopped
as `EXEC_APP_SRAM` / `EXEC_NET_FLASH_NON_B0N`. `len>4` also allows arbitrary
length copy from net flash (source eventually faults at net-flash end if
destination is mapped; e.g. dest near app-SRAM end faults at `0x20080000`).

### 4. READ_VERSION error path overwrites FAIL with DONE (finding C) — HIGH confidence

With PCD magic READ_VERSION and net flash lacking `fw_info` magic,
`pcd_find_fw_version` returns `-EFAULT` without copying or updating len. Main
prints `Unable to find valid firmware version`, calls
`pcd_fw_copy_invalidate()` (writes FAIL `0x25BAFC15`), then **unconditionally**
calls `pcd_done()` (`main.c:88–94`, binary `0x0100061E`→`0x01000622`), leaving
magic `DONE` (`0xF103CE5D`) and len unchanged (tested len=0x20 and 0x2020).
App core sees DONE instead of FAILED and returns success with caller version
buffer untouched (0), a logic/downgrade-check issue.

### 5. `pcd_fw_copy` passes size=0 to `stream_flash_init` (finding D) — confirmed

Disassembly `0x0100261E: strd r3,r3,[sp,#4]` zeros stack args size and callback;
`stream_flash_init` treats size=0 as available = total flash size − offset
(total=0x40000). At fixed reachable `offset=0x8800` that is exactly `0x37800`
(= S0/PM_APP size), so no change on serial path. With direct PCD control:
`offset=0x9000,len=0x37000` is accepted (`DONE` only if destination validates;
here copy succeeded then clean validation fail; writes `0x01009000..0x0103FFFC`),
`len=0x37004` is rejected before any write (`stream_flash_buffered_write
fail`); `offset=0x8800,len=0x37800` succeeds, `0x37804` rejected with 0 flash
events. Offset is hardcoded `0x8800` by app core `pcd_cmd_write`; direct offset
fuzz below `0x8800` produced only ACL-blocked attempts, no writes into
B0N/provision.

### 6. COPY path bounds/control-flow result

- **len:** `0..0x40000±, unaligned, 0x7fffffff, 0x80000000, 0xfffffffc..0xffffffff`
  all either run within `[0x01008800,0x01040000)` or are rejected by
  `stream_flash_buffered_write` with 0 flash events; no integer-wrap bypass
  seen. `len=0` no-op can validate pre-existing stock app -> DONE; with erased
  app it hits finding 1 trigger B.
- **Writes:** no event outside S0; no direct flash store; no app-SRAM writes
  outside PCD struct in any COPY case; no exec events; no timeouts.
- **Truncated-copy artifact:** `len` 0x800/0x1000 etc. can restore an
  identical initial stock prefix/leave old tail so second validation passes
  even though only prefix was written; validation thresholds observed:
  `len=0x29a83` FAIL vs `0x29a84` DONE (only magic+address+hash 0x30 bytes of
  validation info are checked; signature bytes not needed), `0x29b04` full
  image DONE.
- **ACL:** `fprotect_area(0,0x8800)` succeeds and sets ACL region 0
  READ_NO_WRITE; offset fuzz (0,4,0x800,0x8400,0x87FC) attempted 205 protected
  writes/erases, all suppressed/blocked by model; stock reachable offset
  `0x8800` starts exactly at end of protected region. (Model treats ACL denial
  as ignored write; real silicon may fault; either way B0N/provision contents
  are not overwritten.)

## Minimized reproducers (offline harness)

| Finding | Input | Observed |
|---|---|---|
| 1A first-validation NULL deref | PCD `{0xB5B4B3B6, 0x20008BF6, 0x100, 0x8800}`, staging erased `0xFF` except header `magic=0x96F3B83D,hdr_size=0x200,img_size=0x100` | `unmapped read 0xC pc=0x010022C0`; PCD magic stays COPY; 0 flash events |
| 1B second-validation NULL deref | full stock net app at `0x20008BF6`, header same but `img_size=0x100` | 2 validation calls total (first passes; copy does 1 erase + 64 writes), then second validation faults `unmapped read 0xC pc=0x010022C0`; PCD magic COPY |
| 2 OOB read | header `hdr_size=0xFFFF, img_size=0x37800`; valid 0x330-byte image at `0x200189F5`; sentinel at `0x200489F6` | DONE; sentinel at `0x01038801`; write max `0x0103FFFC` |
| 3 overflow | PCD magic `0xDCA345EA`, data `0x20001000`, len `0x2020` | 8,224-byte write, version bytes + net flash copied; len then set 4; DONE |
| 3 PC control (latent) | PCD magic `0xDCA345EA`, data `0x21000D5C` (saved LR), len 4; net-flash `fw_info->version=0x01008801` | pop PC -> `0x01008800` (`EXEC_NET_FLASH_NON_B0N`) |
| 4 error DONE | PCD magic `0xDCA345EA`, app flash erased, data valid, len 0x20 | log `Unable to find valid firmware version`; magic ends `0xF103CE5D` DONE; len stays 0x20 |
| 5 size=0 | PCD magic COPY, offset 0x9000 len 0x37000 vs 0x37004 | accepted and wrote to `0x0103FFFC` vs rejected with 0 flash events |

## Downstream gates if B0N code exec were obtained

Only finding 3's latent path (attacker-controlled PCD fields on READ_VERSION)
gives PC control, and it requires a separate shared-RAM/PCD tamper primitive
(stock app core sets fields itself with net core held off). If obtained, B0N
runs Secure pre-lock on the net core with `EXTDOMAIN[0]` set Secure by the app
core's PCD helper, so net core bus accesses to app-core SRAM are enabled; code
exec could read/write app-core SRAM (e.g., MCUboot stack/flash_map/fake device
objects per `docs/multistage-attack-tree.md` H1/H3) and can drive net-core NVMC
to write net flash, but `fprotect_area(0,0x8800)` has already ACL-locked its own
B0N/provision region. App-core flash/NVMC/SPU are separate-domain resources;
this harness only models the net core and does not verify direct net-core bus
access to app-core NVMC/SPU (existing docs treat direct access as unproven /
low confidence). No such escalation is reachable from serial image3 COPY
alone: finding 1 is a read-only NULL deref (DoS/stall), finding 2 is an OOB
read/leak into net flash, and all COPY writes/PC stayed bounded.

## Cross-checks against static audit (`docs/b0n-prelock-audit.md`)

- Confirms A (source net-flash `fw_info+0x14`; len=0x2020 overflow; stock
  READ_VERSION caller fixes len=4), B (sentinel at `0x01038801`), C (error path
  ends DONE; len unchanged), D (size=0; available=0x40000-offset).
- New dynamic finding not in the static audit: the reachable NULL-pointer
  dereference in `validate_firmware` (`0x010022C0`, read `0xC`) on missing
  `fw_info` magic in first/second validation.
- Detail cross-check: static audit §1.2 says validation info address is checked
  against `fw_info->boot_address`; stock binary disassembly
  (`0x0100246C–72`) loads `fw_info+0x18` (`address`), and our offset-0 test
  passed with `address=0x01008800`, `boot_address=0x01008900`,
  `val_info->address=0x01008800` (`serial_fwinfo_off_0_boot_plus_100`).
  The stock B0N therefore compares validation-info address with
  `fw_info->address` (older NCS layout/behaviour than the local v3.4 source).

## Confidence and blockers

- **High:** binary identity/hash, memory map, stock B0N control flow (fresh
  objdump/capstone + dynamic), NULL deref fault site and triggers, OOB read
  sentinel proof, len/offset bounds in COPY, ACL block model, READ_VERSION
  memcpy/error-path behavior, size=0 behavior.
- **Medium-high / modeled:** hardware consequence of NULL fault (no exception
  entry/fault-handler emulation; address `0x0` assumed unmapped; no app-core
  PCD timer/EXTDOMAIN simulation), ACL denial modeled as suppressed write
  rather than BusFault, app-core hook validated against disassembly not
  executed in this harness, UART/logging stubbed, old NCS `stream_flash`
  behavior inferred from disasm (local v3.4 differs).
- **Blockers to exploitability of findings 3–5 in stock:** PCD `data`/`len`
  and `offset` in READ_VERSION are written by trusted app-core MCUboot with
  net core forced off immediately before; serial image3 forces magic=COPY and
  offset=0x8800. No device tests performed; all results offline.
