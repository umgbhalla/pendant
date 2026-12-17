# Multi-stage pre-lock loader-write compositions (offline, design only)

Date: 2026-12-17. Scope: owner's unit, stock app-core MCUboot `bd35f61d…`
(1.1.5 release), OFFLINE analysis only. No device access, no writes, no upload.
This is an attack-tree / composition inventory, not a payload recipe. Facts are
cited to existing docs/dumps/source; inferences and speculation are tagged.

## 0. Facts vs inference vs speculation

### Proven / measured facts

| Fact | Evidence |
|---|---|
| App shell / RAM code is secure-privileged; can read/write all app SRAM, VTOR, MPU, NVIC. | `software-mechanism.md` Layer 0–2; `ram-exec-proof.md`; `resident-thread-proof.md` |
| App cannot write loader: SPU FLASHREGION[0..4] `0x00000–0x13FFF` = `0x115` (EXEC+READ+SECURE+LOCK, WRITE=0); LOCK ignores writes until reset. | `spu-flash-lock-findings.md` |
| App can write app slot `0x14000+` and NAND/FTL areas; app/trailer writes do not pass the boot-time ECDSA check. | `spu-flash-lock-findings.md`, task context |
| MCUboot calls `fprotect_area(0, 0x14000)` only after `boot_go` succeeds (`main` `0x698`), then `pcd_lock_ram` (`0x6AA`) sets RAMREGION[0]=`0x104` (READ+LOCK). Serial recovery / no-app recovery are before that and never reach the lock while waiting. | `mcuboot-stock-fingerprint.md`; `~ncs/v3.4.0/bootloader/mcuboot/boot/zephyr/main.c` |
| Serial recovery image 3 → area 2 (RAM flash simulator) → `boot_serial_uploaded_hook` → `network_core_update` → PCD COPY. Only checks are image magic and reset vector > `0x01000000`; B0N hash-only, signature never checked. | `refs/axAilotl__limitless-pendant-firmware/bootloader/NET-CORE-UPDATE.md`; `software-mechanism.md` §4c |
| `pcd_network_core_update_initiate()` writes PCD command at `0x20000000` (`magic=COPY`, `data=vtable`, `len`, `offset=0x8800`), calls `nrf_spu_extdomain_set(NRF_SPU, 0, true, false)` (EXTDOMAIN[0] SECUREMAPPING=UserSelectable, SECATTR=Secure, unlocked), forces network core off/on, and starts a 1 s timer whose handler clears EXTDOMAIN back to NonSecure once PCD status is no longer COPY. | `~ncs/v3.4.0/nrf/subsys/pcd/src/pcd.c` lines 150–293; `nrf53_hooks.c`; live EXTDOMAIN read `0x12` in `spu-flash-lock-findings.md` |
| SPU RAMREGION[1..63] = `0x17` (EXEC+WRITE+READ+SECURE, unlocked). RAMREGION[0] = `0x104` only after `pcd_lock_ram`; before that it is not locked by MCUboot. | `software-mechanism.md`; `mcuboot-stock-fingerprint.md` |
| MDK semantics: EXTDOMAIN SECUREMAPPING=UserSelectable + SECATTR=Secure means bus accesses from the external domain (network core) carry the Secure attribute; SPU RAM regions with SECATTR=1 and WRITE=1 allow those accesses. PCD/IPC prove net-core bus reach to shared app SRAM at `0x20000000`/`0x20070000`. | `nrf5340_application_bitfields.h`; `pcd.c`; `spu-flash-lock-findings.md` |
| Bootloader flash map: 16 entries at `0x109A8`; `flash_map` pointer global at RAM `0x2000211C`; area 5 = internal flash off `0x14000` size `0xEC000`; area 1 = internal flash off 0 size `0x14000`; direct upload table `{5,5,3,2,9}` for images 0..4. `flash_area_open` iterates the RAM pointer table. | `mcuboot-stock-fingerprint.md` |
| `flash_area_write/read/erase` bounds-check against the opened area only (`fa_off`,`fa_size`), not a global partition table. A fake area record `{fa_dev=internal flash device, fa_off=0, fa_size=0x14000}` would be accepted by the flash API. | Zephyr `flash_map.c`; `mcuboot-stock-fingerprint.md` |
| Loader code is non-FF through `0x11E54`, with padding `0x11E54–0x13FFF`; page 4 `0x10000–0x13FFF` holds TinyCrypt curve struct `0x107AC–0x1085B` (function pointers at `0x10850/54/58` = `0xBCF5/0xBE47/0x156D`) and vendor SPKI at `0x1125F`. TinyCrypt calls `curve->double_jacobian`, `curve->x_side`, `curve->mmod_fast` during `uECC_verify`, which runs during pre-lock app validation. | `mcuboot-stock-fingerprint.md`; `spu-flash-lock-findings.md`; NCS `ecc.h` / `ecc.c` |
| `pcd_version_cmp_net()` is compiled into stock and called from `boot_validate_slot` for image 1 secondary under `OVERWRITE_ONLY + DOWNGRADE_PREVENTION + PCD_READ_NETCORE_APP_VERSION`. It calls `pcd_network_core_app_version()`, which sets EXTDOMAIN secure and issues READ_VERSION synchronously (force-off/on, 1 s busy-wait loop, then force-off + tidy). | `~ncs/v3.4.0/bootloader/mcuboot/boot/bootutil/src/loader.c` lines 730–742, 1310–1345; `nrf53_hooks.c`; `pcd.c` |
| Network B0N handles PCD READ_VERSION by copying version to `pcd_cmd_p->data` with length `pcd_cmd_p->len`, setting magic DONE, then booting net app; COPY copies from `data` length `len` at fixed offset `0x8800` and sets DONE; error path sets FAIL and spins. | `NET-CORE-UPDATE.md`; `pcd.c` |
| `boot_serial` direct upload writes raw bytes to the area after `flash_area_open`; `bs_upload` looks up `status_sector` via `flash_area_get_sector(fap, boot_status_off(fap), ...)` (which calls the flash driver's `page_layout` function pointer through `fa_dev->api`) on the first frame (`off==0`). | `boot_serial.c`; `flash_page_layout.c`; `flash_map.c` |

### Inferences needing test

- **I1:** With EXTDOMAIN[0] Secure, the network core can read/write *all* app-core SRAM regions 1–63 (not just the shared PCD/IPC pages). The SPU rules and PCD/IPC mapping imply yes; exact bus address window still needs confirmation.
- **I2:** A network-core image (our own code) can hold the PCD command word at `0x20000000` at COPY/READ_VERSION to prevent `network_core_pcd_tidy()` from clearing EXTDOMAIN, keeping the Secure window open indefinitely. Depends on net app running before the 1 s timer poll and on RAMREGION[0] not yet locked.
- **I3:** On reset, SPU FLASHREGION[0..4] are writable/unlocked before `fprotect_area` (otherwise no pre-lock write possible); reset defaults need measuring. Also whether `EXTDOMAIN`/network-core state survives soft/watchdog reset is unmeasured.
- **I4:** Normal boot reaches `pcd_version_cmp_net` if image 1 secondary in NAND area 9 has a valid header/trailer marked upgrade; app can stage that area via its NAND/FTL access. Signature verification occurs *after* the downgrade/PCD call, so a non-vendor-signed net image may still trigger the PCD window before being rejected.
- **I5:** Serial-recovery upload can rewrite loader page 4 (`0x10000–0x13FFF`) while running code remains in pages 0–3, then reset and have modified TinyCrypt function pointers run pre-lock. Requires confirm call graph of serial path does not touch page 4 and that all page-4 used bytes are preserved.

### Speculation / low-confidence

- Network core has direct bus access to app-core flash/NVMC/SPU (`H-DIRECT`).
- Retained RAM / `.noinit` state consumed by MCUboot pre-lock or app-planted GPIO retention forcing boot mode.
- NAND FTL non-determinism between validation and copy (`TOCTOU`) without a concurrent writer.
- PCD command structure tampering before B0N reads it while app-core is not running.

## 1. Attack tree (composition view)

```
Goal: write loader 0x0–0x13FFF or execute code in MCUboot before fprotect_area

A. Get code execution while MCUboot runs pre-lock
   A1. MCUboot RAM/stack/function-pointer tampering from another master
       A1a. net core, EXTDOMAIN Secure (PCD COPY via serial image3)          -> H1/H2
       A1b. net core, EXTDOMAIN Secure (PCD READ_VERSION on normal boot)     -> H3
       A1c. net core, EXTDOMAIN Secure retained across reset / reset type    -> H4
       A1d. app-planted retained SRAM / noinit consumed pre-lock             -> H10
       A1e. serial parser/state bug (audited clean; only state corruption)   -> H9
   A2. MCUboot jumps/returns to attacker bytes
       A2a. fake flash-area/device API function pointer in SRAM              -> H1 (immediate)
       A2b. patch page 4 (TinyCrypt op pointer / code) -> reset -> validation-> H2
       A2c. corrupt stack return address during PCD wait                     -> H3
   A3. Other master directly writes flash/NVMC (net core)                     -> H8

B. Make loader the destination of a legitimate MCUboot write
   B1. corrupt flash_map pointer (RAM) to fake area targeting loader          -> H1/H2
   B2. make image1/trailer path use fake/dangling area                        -> H9/H13
   B3. normal overwrite copy destination fixed at 0x14000 (ruled out)         -> no

C. Force/keep the useful pre-lock boot states
   C1. serial recovery via side button                                       -> H1/H2
   C2. serial recovery via no-app (app breaks own primary)                   -> H6
   C3. PCD busy status keeps loader in serial loop / blocks reset            -> H5
   C4. boot-mode GPIO manipulation                                            -> H12
   C5. image1 secondary trailer triggers PCD READ_VERSION                    -> H3

D. Data / staging preconditions
   D1. net image3 install (proven unsigned path)                             -> H1/H2/H3/H4/H8
   D2. loader image bytes in SRAM (net code provides) or NAND/app slot       -> H1/H2
   D3. page-4 crafted image uploaded over serial recovery                    -> H2
   D4. NAND area 9 crafted image/trailer (app)                               -> H3
```

## 2. Ranked hypotheses / experiments

Potential means expected value toward the goal (loader write or pre-lock code exec).
Confidence is after offline checks; device tests remain gated by recovery/backup.

| # | Hypothesis | Needs | Main uncertainty | Potential | Confidence |
|---:|---|---|---|---|---|
| 1 | **H1 Serial image3 PCD Secure window + fake `flash_map`/fake flash API -> immediate SRAM code pre-lock** | image3 upload, net code holds PCD, fake flash map/dev | I1, I2, exact Zephyr device/flash API struct layout | Very high | Medium-high |
| 2 | **H2 Same Secure window + fake `flash_map` -> serial upload crafted page 4 -> reset -> TinyCrypt op-pointer hook** | image3 upload, fake map, page 4 image, reset | I1, I2, I5, exact page4 call hooks | Very high | Medium-high |
| 3 | **H3 App stages image1 secondary trailer in NAND -> normal boot PCD READ_VERSION -> net code holds busy -> SRAM/stack tamper** | malicious net image already installed; app writes NAND area 9 + trailer | I1, I2, I4, B0N READ_VERSION behavior/latency | Very high (no button after install) | Medium |
| 4 | **H4 Retained EXTDOMAIN/network core across soft/watchdog reset** | malicious net code installed; app sets EXTDOMAIN and resets | I1, reset-domain behavior | High if true | Low-medium |
| 5 | **H5 Keep PCD busy to extend pre-lock serial-recovery window indefinitely / block reset hook** | H1/H2 primitive; net code | whether timer only path clearing extdomain; reset hook | Enables H1/H2 | Medium-high |
| 6 | **H6 App breaks primary app -> `BOOT_SERIAL_NO_APPLICATION` auto serial recovery (no button)** | app can write/erase its own trailer/header | exact no-app path/guard | Enabler | High |
| 7 | **H7 Page-4 SPKI-only patch via fake map -> own-signed app boots; loader still locked** | fake map + page4 upload | own app still cannot write loader | Medium (stepping stone only) | High |
| 8 | **H8 Network core direct app flash/NVMC/SPU access with Secure EXTDOMAIN** | net code with Secure EXTDOMAIN | architecture may unmapped/denied | Very high if true | Low |
| 9 | **H9 Net-code corruption of `bs_upload` static/local state or fake area records instead of full map** | H1 Secure window, host frame | bounds checks; how many bytes need mutate | High (variant of H1/H2) | Low-medium |
| 10 | **H10 Retained RAM/noinit/boot-state app-planted values consumed pre-lock** | reset preserves RAM; loader uses uninitialized state | BSS clear; hooks ignore image1 RAM | Low-medium | Low |
| 11 | **H11 NAND/FTL adversarial state causes validation/copy TOCTOU or partial overwrite abuse** | app poisons NAND; boot reads secondary twice | static NAND, no concurrent writer, signature | Low | Low |
| 12 | **H12 Boot-mode GPIO manipulation / pin reservation to enter recovery without button** | app GPIO config persists or can drive loader pin | GPIO reset state | Low | Low |
| 13 | **H13 PCD command tamper / B0N READ_VERSION memcpy length/pointer abuse** | net code writes PCD before B0N reads | B0N runs before net app; ordering blocks | Medium if ordering changes | Low |

---

### H1 — Serial-recovery image3 PCD Secure window → fake flash-area/device API → immediate pre-lock SRAM execution

**Composition:** App-core reset into serial recovery (button or H6) → host uploads image 3 (our net image, hash valid) → stock MCUboot `pcd_network_core_update_initiate` sets `EXTDOMAIN[0]=0x12 Secure` and starts timer → B0N copies and boots our net app (proven path) → our net app immediately writes PCD magic back to COPY at `0x20000000` so `network_core_finished_check_handler` never tidies EXTDOMAIN; also writes fake `flash_map` table + fake `struct device`/`flash_driver_api` in free SRAM, plus loader bytes and SRAM shellcode → host sends one ordinary serial-recovery upload frame (image 0, `off=0`) → `bs_upload` opens area ID 5 through fake map, then calls `flash_area_align`/`flash_area_get_sector` on fake `fa_dev` → fake driver API function pointer (`get_parameters`/`page_layout`/etc.) branches to SRAM shellcode before `fprotect_area` → shellcode disables IRQs, drives NVMC/SPU to write loader from SRAM staging → reset.

**Required facts:** image3/B0N path proven; PCD sets EXTDOMAIN Secure; net app runs on net core; SPU RAMREGION 1..63 secure RWX; `flash_map` pointer is RAM global; `flash_area_open` checks only `device_is_ready` then flash calls indirect through `fa_dev->api`. **Proven:** PCD/EXTDOMAIN code, image3 path, flash map layout, RAM global pointer, Zephyr flash API indirect calls. **Inference:** I1 (net core can reach all app SRAM), I2 (net app holds COPY before timer poll).

**Already ruled out:** Straight parser/CBOR/len/hash/ECDSA bugs; app-side direct NVMC/SPU bypass; overwrite copy destination. This does **not** rely on any of those; it corrupts MCUboot's RAM-resident flash map/driver dispatch and uses normal `bs_upload`.

**Why it might still work:** It uses two independently proven properties (unsigned net image3 execution + PCD Secure EXTDOMAIN) and a normal flash-area dispatch through an indirect pointer in RAM. No loader write is attempted from app code, so SPU lock never applies. Serial recovery is an explicit pre-lock dwell loop, and net code can keep the PCD status busy indefinitely without resolving to FAIL.

**Minimal offline test:** Extend `sim/pendant-prelock-harness.resc` / add Renode Python stub around stock loader + app image:
1. Confirm exact RAM address of `flash_map` pointer and `flash_area_open`/`bs_upload` path; build breakpoints/watchpoints.
2. At serial-recovery idle (after boot init, before frame), have a script write a fake `flash_map` pointer/record and fake device/API objects in SRAM (modeling net-core writes), then feed a synthetic image0 SMP upload frame to the Renode UART/USB model.
3. Assert the CPU fetches an instruction at the fake API pointer address (SRAM shellcode) before any call to `fprotect_area`/SPU lock; verify all expected reachability with bounded steps.
4. Fuzz/verify `struct device` offsets against the stock loader disassembly (`device_is_ready` and `flash_area_align`/sector path), not just NCS v3.4 headers.
Device-safe experiment later (only with sacrificial/backup-ready unit): a **benign** net test image that measures whether it can read/write two chosen app-SRAM scratch addresses during PCD COPY and reports via shared RAM/app shell afterward; no flash/NVMC access. Do not load a loader-writing payload.

**Falsification:** any of: net-core bus cannot address app SRAM above shared PCD/IPC range; EXTDOMAIN Secure is cleared before net app can run or net app cannot hold PCD status; `flash_area_open`/sector path does not dereference a function pointer from SRAM-crafted `fa_dev`; SPU denies net-core writes to RAMREGION 1..63; or the timer/other path locks RAMREGION[0]/EXTDOMAIN before attack.

---

### H2 — Same Secure window → fake `flash_map` → serial-upload crafted **loader page 4** → reset → TinyCrypt op-pointer hook

**Composition:** Steps 1–5 as H1, except net code only corrupts `flash_map` pointer to a fake area ID 5 with `fa_dev` = real internal flash device object (`0x104AC`), `fa_off=0x10000`, `fa_size=0x4000`. Host uploads a crafted 16 KiB page-4 image via image 0/1 direct upload. `bs_upload` erases/writes only page 4 while serial-recovery code and flash driver run from pages 0–3; upload completes. Net code releases PCD hold; host resets (or physical reset). On normal boot, stock loader (pages 0–3 intact) validates app, invokes TinyCrypt `uECC_verify`, which calls a function pointer from patched curve struct in page 4 (or another page-4 hook) → shellcode in page-4 padding (`0x11E54–0x13FFF`, ~8.6 KiB free) runs pre-lock. It copies itself/loader staging to SRAM, writes pages 0–3 via NVMC, migrates to SRAM, writes page 4, resets.

**Required facts:** fake map works (H1); `flash_area_get_sector` with `fa_off=0x10000`, size `0x4000` calls real flash device page layout and accepts page 4; running serial-recovery code doesn't execute from page 4; TinyCrypt calls curve function pointers and stock curve struct is in page 4; padding is unused; SPU loader pages writable pre-lock (I3). **Why:** avoids the "erase the flash page you are executing" problem of direct loader upload. Page 4 is not in the hot serial path, and TinyCrypt is called on every boot's app validation before `fprotect_area`.

**Already ruled out:** direct serial upload to loader area ID 1 (not in direct table; area5 begins 0x14000). This uses only corrupted RAM pointer to make area5 alias 0x10000, not an actual partition change.

**Minimal offline test:** Host-side mock of `flash_area_open` + `bs_upload` with fake area table targeting page4; verify `boot_status_off`, `erase_range`, chunk writes all stay in `[0x10000,0x14000)`. Renode: load stock loader with page4 patched to change only one curve op pointer to pointer in padding; run `boot_go` for a vendor app and observe PC in padding before `fprotect_area`; keep pages 0–3 original. Dump xrefs/call graph from disassembly to confirm page4 not executed during serial loop and confirm exactly which curve op is called first in `uECC_verify` (double_jacobian/x_side/mmod_fast).

**Falsification:** serial recovery calls a function/data in page4 that breaks when page4 erased; TinyCrypt curve struct is not invoked for primary validation/FIH path used; padding is not free or is covered by hash/check; pre-lock flash write is blocked (reset defaults); or page-4 upload fails bounds/trailer-sector check.

---

### H3 — Normal boot PCD READ_VERSION via crafted image1 secondary in NAND → pre-lock Secure window

**Composition:** Malicious net image first installed via image3 serial recovery (H1 step 1–3 only; can happen once, then device boots normally). App (RAM code) writes a crafted image 1 secondary into NAND area 9 (or a valid vendor net image) plus trailer magic so `boot_swap_type_multi(1)` says upgrade. Next app reset → stock MCUboot validates image1 secondary. Its `OVERWRITE_ONLY + DOWNGRADE_PREVENTION` path calls `pcd_version_cmp_net` → `pcd_network_core_app_version` sets EXTDOMAIN Secure and issues PCD READ_VERSION synchronously (force off/on net core, then 1 s busy-wait loop). Network B0N answers READ_VERSION then boots our malicious net app. Net app keeps rewriting PCD magic at `0x20000000` to READ_VERSION so app-core's poll loop never observes a status change; EXTDOMAIN stays Secure pre-lock while MCUboot is stuck in the poll loop. Net app then corrupts MCUboot stack return address or `flash_map`/fake device object; on release/return, MCUboot executes our SRAM code before fprotect.

**Required facts:** image1 downgrade branch is in stock (`loader.c` equivalent, string/address in `mcuboot-stock-fingerprint.md`: `pcd_version_cmp_net` at `0x7B00`); `pcd_network_core_app_version` sets extdomain secure and is synchronous; B0N READ_VERSION path exists (`pcd_find_fw_version`); app can write NAND area 9/trailer (I4); signature check occurs after downgrade/PCD call so even unsigned input can trigger it. **Why:** removes physical button/serial-recovery requirement for every attempt; gives a 1 s+ polling window on normal boot before boot_go finishes; app state write is ordinary NAND/trailer data.

**Already ruled out:** changing image1 through direct upload image3 bypasses signature and is already proven; this variant does not need a signed net image, only the NAND header/trailer to enter the PCD branch. It does not rely on parser/ECDSA bugs.

**Minimal offline test:** Host model of `context_boot_go`/`boot_validate_slot` with a fake NAND area 9: craft minimal image1 header/trailer, verify `pcd_version_cmp_net` is called before signature failure and that PCD command gets READ_VERSION. Check B0N flow from source/disassembly: after READ_VERSION succeeds, does it boot net app, and what minimum `fw_info` fields are needed to avoid FAIL latch? Renode app-core: stub `pcd_network_core_app_version`/PCD behavior and confirm extdomain write call at 0x7B00 path, then model net writes to app SRAM.

**Falsification:** B0N READ_VERSION returns error/latches FAIL before booting net app; B0N does not boot net app after READ_VERSION; app cannot stage area9 trailer accepted by `boot_swap_type_multi`; pcd_version_cmp_net is not reached without a valid signed image; or `network_core_pcd_tidy()`/force-off runs before net app gains code execution.

---

### H4 — Retained EXTDOMAIN / network-core execution across soft/watchdog reset

**Composition:** Malicious net image already present (installed via H1 image3). App code sets `SPU.EXTDOMAIN[0]=0x12` Secure and leaves selected app SRAM pages/fake structures populated, then triggers soft reset (`AIRCR`), watchdog reset, or pin reset. If SPU EXTDOMAIN and/or network-core execution are not reset (or network core is not held off), net code already running can write MCUboot state before/during pre-lock; no serial recovery/PCD trigger needed on that boot. Variant: app sets EXTDOMAIN and uses a reset type that resets CPU but not SPU, then bootloader starts with Secure EXTDOMAIN preserved.

**Required facts:** EXTDOMAIN is a memory-mapped SPU register; reset value/which resets clear it is not measured (docs/research/spu-flash-write.md open item; task context lists soft/watchdog/pin reset). nRF53 `RESET.NETWORK.FORCEOFF` separately controls net core; app can set it before reset.

**Already ruled out:** app writing loader while running (SPU lock persists until reset); this only concerns the window after reset.

**Minimal offline test / device-safe experiment:** static/PS register reset-domain research first; if uncertain, a safe device experiment: read SPU.EXTDOMAIN/spu state and a scratch RAM marker after each reset type using shell `devmem` (no loader writes, stock app only), and with a benign net image observe whether net-core heartbeat continues across reset. Falsification: any reset that reaches MCUboot pre-lock resets EXTDOMAIN to NonSecure or forces network core off before MCUboot execution.

**Falsification criterion (hypothesis):** EXTDOMAIN always resets to NonSecure on every reset that starts MCUboot, and/or network core is held off/reset until app configures it; then no pre-lock secure net access without PCD.

---

### H5 — Hold PCD busy to extend pre-lock serial-recovery dwell / block reset hook

**Composition:** H1/H2 variant: net app keeps writing a non-terminal PCD magic (COPY for serial image3 path; READ_VERSION for H3 path) so app-core sees command in progress forever. In serial recovery, `boot_serial_start` stays in its loop; `pcd_network_core_finished_check_handler` sees COPY and does not tidy EXTDOMAIN; `boot_reset_request_hook` returns BUSY while PCD status COPY, so SMP `os reset`/`reset` requests are refused. Result: an indefinite pre-lock window with Secure net→app SRAM access, allowing multiple host upload frames/experiments without a reset re-locking the loader.

**Required facts:** `pcd_fw_copy_status_get` derives status solely from the `0x20000000` magic; timer checks every 1 s; `boot_reset_request_hook` returns busy on COPY; RAMREGION[0] not locked until main after boot_go. **Speculation:** timer exists/runs in bootloader image (timer start is called in `pcd_network_core_update_initiate`; if no scheduler/timer service in MCUboot, EXTDOMAIN would remain secure even without net holding magic—this should be checked first because it would simplify H1/H2).

**Minimal offline test:** disassemble MCUboot `pcd_network_core_update_initiate`/timer handler; run Renode with host frame sequence and assert extdomain write / no lock call; inspect whether MCUboot kernel starts a timer thread in serial recovery. Falsification: MCUboot never runs timer (no tidy, even easier) or has a second path clearing EXTDOMAIN regardless of PCD magic; reset path ignores PCD status and forces reset (could be useful instead).

---

### H6 — App-induced auto serial recovery (`BOOT_SERIAL_NO_APPLICATION`)

**Composition:** App (RAM code) erases/corrupts app primary header or trailer (or writes a partially overwritten primary) so `boot_go` at `0x666` fails; `main` at `0x674–0x67A` enters `boot_serial_enter()` before `fprotect_area`. Next reset automatically exposes USB serial recovery pre-lock with no side-button timing. Combine with H1/H2 to install malicious net image / trigger fake map; or combine with H5 if reset hook blocking matters. This is an enabler, not a loader write by itself.

**Required facts:** MCUboot fingerprint says `CONFIG_BOOT_SERIAL_NO_APPLICATION` path calls `boot_serial_enter` at 0x67A and hangs at 0x67E; app can write primary slot/trailer (proven). **Ruled out:** app cannot make loader itself invalid; app can recover later via vendor-signed USB upload, so low risk except for needing host. **Offline test:** inspect `main` path/string and config; Renode load loader with corrupted app header, verify execution reaches boot_serial entry before fprotect; ensure no spurious `fprotect` on failure path. **Falsification:** stock has `BOOT_SERIAL_NO_APPLICATION` off or failure path returns to boot/does not enter serial; or corruption handling triggers different reset.

---

### H7 — Page-4 trust-anchor-only patch (SPKI substitution) via fake map

**Composition:** Same H2 setup, but uploaded page 4 keeps all code/data identical except replace vendor SPKI at `0x1125F` with owner's P-256 public key (and preserve TinyCrypt etc.). Reset; stock loader verifies our own-signed app with our key and boots it. Persistence is achieved for the **app**, but loader still calls `fprotect_area(0,0x14000)` before jump and SPU locks loader, so own app still cannot rewrite loader or trust key; only useful if own app has another path or as staging step to test page4 write/verification. **Why still include:** deterministic proof of fake-map/serial-upload page4 channel without relying on pre-lock code exec, and lets us run own app under stock loader (but does not meet loader goal alone). **Offline test:** construct page4 diff, verify only SPKI bytes differ and page4 not executed during serial recovery; Renode validate own-signed app with patched key. **Falsification:** page4 contents integrity/checksum checked by loader or key is not read from page4 (if keys compiled/copied elsewhere); or app validation uses key from page0-3 copy.

---

### H8 — Network-core direct bus access to app-core flash/NVMC/SPU

**Composition:** With Secure EXTDOMAIN (H1/H3), our net core code attempts direct store/erase to app-core flash `0x0–0x13FFF`, or writes app-core `SPU`/NVMC registers if those are in the network core's bus map. If reachable, net core could write loader directly pre-lock (or unlock SPU then write), eliminating app-core hijack. **Facts:** PCD only proves app-core SRAM shared access; app core cannot read net flash; architecture docs/task say net core has own flash at 0x01000000 and CPUNET cannot directly access CPUIAPP peripherals/NVMC per `ota-development.md` note in refs (community note, not measured). **Offline test:** nRF5340 product spec memory map/interconnect, Renode/device model; device-safe test with benign net image that attempts read of app flash address or SPU register and reports fault via shared RAM only (no writes). **Falsification:** net-core access to 0x0–0x13FFF/SPU/NVMC bus-faults or is unmapped; even if flash store allowed, SPU FLASHREGION[0..4] reset state write=0 (would also weaken H1/H2 pre-lock assumption, so test reset SPU state too).

---

### H9 — Net-code corruption of `bs_upload` static/local state instead of whole fake map

**Composition:** With Secure EXTDOMAIN, net code targets `boot_serial` statics (`img_size`, `curr_off`, `img_num`, `not_yet_erased`, `status_sector`) or the stack `fap` pointer/local `img_chunk`/`img_chunk_len` during a frame, to make `bs_upload` erase/write outside current area or skip trailer validation. E.g., set `fap` to a fake area only during the write, or set `not_yet_erased` negative to underflow `fa_off + off` into loader. **Facts:** `flash_area_write` bounds-checks against `fap`, so a mutated `fap` pointer/fake area is required (H1/H2 already gives full map); direct underflow is rejected if `fap` is real because `is_in_flash_area_bounds` checks negative/overflow. **Why:** stack-local corruption may be easier than crafting a full fake Zephyr device struct if only `fap` fields mutated; or could target `status_sector` early to redirect page4 path. **Offline test:** host harness instrument `bs_upload` with sanitizer, simulate async net writes to stack/static variables at each branch; check all bounds. **Falsification:** all reachable mutations either fail bounds or still require same fake-map/device primitive; no novel shortcut.

---

### H10 — Retained RAM / noinit / boot state consumed before lock

**Composition:** App writes candidate values into SRAM regions MCUboot might retain or read before initializing: flash simulator buffer, stack area, PCD block, boot_serial statics, Zephyr `.noinit`/retained sections, vector/stack residue. On reset, MCUboot startup clears `.bss`, copies `.data`, initializes stack, but any field not explicitly initialized (or read from flash-map RAM pointer before init) could consume app values. Also app could plant fake PCD status (`COPY`/`READ_VERSION`) at `0x20000000` before reset; reset clears SPU lock (if so) and MCUboot might read PCD status in `boot_reset_request_hook`/pcd timer or image1 path. **Facts:** app can write SRAM; reset preserves SRAM contents (volatile not cleared, though boot code overwrites much); PCD region0 is read-only to app while running (locked by pcd_lock_ram), so app cannot plant it directly unless lock resets and app writes before reset impossible; PCD block contents after reset from previous boot could remain but MCUboot overwrites before use for image3; image1 hook fakes primary state. **Why still possible:** retained RAM content across reset is broad; app-planted stack/globals might matter if loader uses a static variable without init or reads `flash_sim` primary data. **Minimal offline test:** poison entire free SRAM with patterns in Renode before loading loader, run boot/serial validation and compare memory reads/control flow against clean run; inspect startup BSS/data clear ranges and all reads of `0x20000000–0x2007FFFF` before init. **Falsification:** all state consumed pre-lock is explicitly initialized from flash or written before read; poisoned RAM has no behavioral effect.

---

### H11 — NAND/FTL adversarial faults / TOCTOU between validation and copy

**Composition:** App writes NAND secondary/FTL metadata so one read during `boot_validate_slot` returns a genuinely vendor-signed image (passes ECDSA) and a later read during `boot_copy_image` returns attacker bytes; or partial erase/retry leaves trailer/magic inconsistent and triggers a second copy. **Facts:** secondary validated before copy; overwrite-only copy reads secondary via FTL; no concurrent app writer during boot; NAND has failing chips at boot (`CHIP 01+03 Err -3`, `02+04 good`) but app not running during boot. **Ruled out:** direct copy destination is fixed primary; swap CVEs not compiled; static NAND content deterministic unless FTL remaps/error read. **Why still try:** FTL/adversarial bad-block state could be stateful across reads (cache/mapping), or power loss mid-copy could leave a state where MCUboot reruns update with attacker leftover; but without a concurrent writer, signature on the exact copied bytes should still match. **Minimal offline test:** model FTL mapping deterministically in a host harness; assert validation reads and copy reads resolve same physical bytes; fuzz FTL metadata against bounds. Device-safe: none (do not corrupt NAND without backup). **Falsification:** any read path returns identical bytes for same logical offset across calls; read errors fail closed; no FTL remap triggered by app-writable metadata.

---

### H12 — Boot-mode GPIO / pin manipulation to force recovery / alter flow

**Composition:** App configures the side-button recovery pin (or another pin feeding loader `io_detect_pin`) as output driven low/high with pull, then triggers reset; if pin state survives reset (unlikely) or external circuit latches, MCUboot enters serial recovery without physical button. Variant: app changes GPIO pin mux/forwarder so loader reads a different level on reset. **Facts:** `BOOT_SERIAL_ENTRANCE_GPIO` checks `io_detect_pin()` before boot_go and enters serial recovery; app has GPIO access; reset normally resets GPIO PIN_CNF to disconnected/input. **Why:** removes physical side-button precondition but H6 already does that more safely via app header corruption; low value. **Offline test:** inspect loader `io_detect_pin` implementation and pin reset behavior; Renode GPIO reset model. **Falsification:** pin state resets; no latch; `io_boot_skip_serial_recovery` blocks.

---

### H13 — PCD command tampering / READ_VERSION length-pointer abuse

**Composition:** Malicious net code writes PCD command fields before B0N consumes them: set `pcd_cmd_p->data` to a chosen app-SRAM address and `len` large so B0N `pcd_find_fw_version` `memcpy` writes beyond the 4-byte stack buffer; or corrupt COPY `data`/`len` to make B0N copy arbitrary app-core RAM into net flash (leak) or beyond net app area into B0N. **Facts:** B0N `pcd_find_fw_version` does `memcpy(pcd_cmd_p->data, &firmware_info->version, pcd_cmd_p->len)` and then sets `len=4`; pcd cmd is in shared RAM. **Problem:** PCD app helper forces network core off then on before B0N runs, so B0N (not our net app) handles the command; our net app is not running to tamper beforehand. If network core reset/force-off is not actually needed or if PCD is serviced by net app in some path, this changes. Also READ_VERSION is invoked by MCUboot with len=4. **Offline test:** trace B0N boot/PCD polling order; check whether net app services PCD after boot or B0N always; model if `pcd_fw_copy` error/retry leaves pcd command writable to net app concurrently. **Falsification:** B0N always starts fresh on PCD and reads command before net app runs, and len/data are set by app core after force-off; then no net-side tampering.

## 3. Cross-cutting experiments / priority order

1. **Offline static / Renode (highest value):**
   - Build a host harness for `flash_map`/`flash_area_open`/`bs_upload` using stock addresses: fake map record → area ID 5 alias to page 4; fake `fa_dev` → indirect API call.
   - Extend `sim/pendant-prelock-harness.resc` with a Python scriptable "net-core" writer that injects SRAM writes at controlled points (serial idle / PCD wait), without modeling real NVMC destructively; add watchpoints for loader writes and control-flow targets.
   - Verify startup BSS/data clear vs free SRAM (H10) by poisoning SRAM.
   - Disassemble and confirm page-4 call graph vs serial recovery code (H2), TinyCrypt `uECC_verify` op-pointer call sites, and `device_is_ready`/flash API struct offsets in the stock loader, not just NCS v3.4.
2. **Architecture / spec checks (cheap):**
   - nRF5340 network-core bus master address map & SPU EXTDOMAIN effect on app SRAM above shared pages (I1); whether net core can address app flash/NVMC/SPU (H8).
   - Reset domains: SPU EXTDOMAIN/FLASHREGION defaults and NETWORK.FORCEOFF for soft/watchdog/pin reset (H4, I3).
3. **Device-gated later (only with recovery path / owner go; not part of this offline task):**
   - Benign net probe measuring SRAM access rights and PCD status hold; no NVMC/loader writes.
   - Reset-domain scratch-register tests via shell, no write to loader.
   - Do **not** attempt H1/H2/H3 loader writes without a verified recovery path (loader corruption is not recoverable via serial recovery; SWD/backup required). Net-core image3 install itself is high brick risk (single-slot, FAIL latch).

## 4. Bottom line

The highest-value novel composition is **not** an app-side loader write or a fresh parser bug. It is the **cross-core PCD/EXTDOMAIN handoff**:

- Proven unsigned net-code execution (`image 3` → B0N hash-only) lets our code run on the net core during a pre-lock serial-recovery session.
- Proven `pcd_network_core_update_initiate` sets EXTDOMAIN Secure for the net core.
- Proven `flash_map` is a mutable RAM global and normal flash-area dispatch uses indirect flash-device pointers; fake area/device objects in SRAM can redirect execution or flash destination.
- Proven loader pages 0–3 can remain running while page 4 is rewritten; page 4 holds TinyCrypt function pointers used on the next pre-lock validation.

That gives two concrete multi-stage routes to pre-lock code execution (H1 immediate SRAM dispatch, H2 page-4 TinyCrypt hook), plus a normal-boot trigger variant (H3 via image1 NAND trailer → PCD READ_VERSION) that avoids the button after the initial net image install. All depend on **I1/I2** (net core actually reaches all app SRAM while EXTDOMAIN is Secure and can hold PCD busy), so the first offline experiments should target exactly those two facts, then the fake `flash_map`/flash-API dispatch path.
