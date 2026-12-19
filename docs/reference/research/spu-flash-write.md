# nRF5340 SPU / flash write protection: can secure-privileged app-core code rewrite protected flash?

Scope: public documentation only (Nordic nRF5340 Product Spec, nrfx MDK headers, nRF Connect SDK sources/docs). No device, no dumps. Researched 2026-12-17.
Where a fact is not in public docs it is marked **[needs non-public/community source]**.

## Short answer (definitive)

| Situation | Can secure-privileged app-core code (no debugger) write/erase that flash? |
|---|---|
| Region PERM.WRITE = 0, LOCK = 0 | **YES, indirectly.** SPU is itself secure-writable; code sets WRITE=1 first (or sets it back), then writes via NVMC. |
| Region PERM.WRITE = 0, LOCK = 1 | **NO.** Write/erase raises BusFault (+ FLASHACCERR). The only ways out are a reset (after which whoever runs first reconfigures the SPU) or a debugger/CTRL-AP ERASEALL (wipes everything). |
| nRF5340 "ACL / BPROT" on top of SPU | **Not on the app core.** ACL exists only on the NETWORK core. App core flash protection = SPU only. |

So: **a flash region the SPU has WRITE-cleared AND LOCKed cannot be rewritten by secure-privileged app-core code until the next reset.** If it is only WRITE-cleared without LOCK, secure code can undo it. (Nordic's own test shows the secure core itself takes the BusFault, see Q2.)

## 1. FLASHREGION[n].PERM bit layout

Source of exact positions: Nordic nrfx MDK header `nrf5340_application_bitfields.h` (commit 5822caf, nrfx repo, 2026-11-10), lines ~15742-15775:
https://github.com/NordicSemiconductor/nrfx/blob/master/bsp/stable/mdk/nrf53/nrf5340/nrf5340_application_bitfields.h

| Bit | Field | 0 | 1 |
|---|---|---|---|
| 0 | EXECUTE | Block instruction fetches from region n | Allow instruction fetches |
| 1 | WRITE | Block write operation to region n | Allow write operation |
| 2 | READ | Block read operation from region n | Allow read operation |
| 4 | SECATTR | Non-secure | Secure |
| 8 | LOCK | Unlocked: "This register can be updated" | Locked: "The content of this register can't be changed until the next reset" |

(Bits 3, 5-7, 9-31 unused/reserved in the header. Reset value of PERM: **not retrieved** - the spec's register page was truncated in the fetch tool **[verify in PS PDF]**.)

Spec flash-access-control prose (nRF5340 PS, SPU chapter, "Flash access control"): 64 regions of 16 KiB each. Read: "Allows data read access to the region" (code fetch is governed by Execute, not Read). Write: "Allows write or page erase access to the region." Execute: "Allows code fetch from this region, even if data read is disabled." Secure: "Allows only bus accesses with the security attribute set to access the region." LOCK: "For each region, permissions can be set and then locked by using the FLASHREGION[n].PERM.LOCK bit ... to prevent subsequent modifications."
https://docs.nordicsemi.com/bundle/ps_nrf5340/page/spu.html (redirects to http://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/spu.html)

nrfx HAL asserts the lock isn't already set and writes PERM = permissions | SECATTR | LOCK (`nrf_spu_flashregion_set`): https://github.com/NordicSemiconductor/nrfx/blob/master/hal/nrf_spu.h ; doc string: "Lock configuration until next SoC reset": https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.0.0/nrfx/drivers/spu/hal.html

**LOCK effect:** freezes that FLASHREGION[n].PERM register (including its WRITE, EXECUTE, READ, SECATTR bits) against any further write, even from secure code, until reset.

## 2. CRITICAL: does SPU WRITE/LOCK block the secure privileged app core itself?

**Yes. The R/W/X bits are enforced on CPU bus accesses regardless of secure state; SECATTR is the only part that distinguishes secure from non-secure.**

Evidence:
1. Spec, SPU "Flash access control" error table: Arm Cortex-M33 gets "SecureFault exception" for a *security* violation and "BusFault exception, FLASHACCERR event" for a *read/write/execute* protection violation. "A BusFault exception will be triggered when a read/write/execute protection violation is detected from the CPU." No carve-out for secure CPU. (Same URL as above.) Caveat: the spec text does not literally say "also applies to the secure CPU"; the conclusion rests on the table plus the Nordic test below.
2. **Nordic's own regression test runs exactly this scenario on nRF5340 app core, secure image (board `nrf5340dk/nrf5340/cpuapp`, no _ns), no debugger:** it calls `fprotect_area()` on a block, then `nrfx_nvmc_bytes_write()` into it and **expects a BUS FAULT** ("NOTE: A BUS FAULT immediately after this message means the test passed!"; it also expects the b0 bootloader area to be unwritable). Source: https://github.com/nrfconnect/sdk-nrf/blob/main/tests/drivers/fprotect/negative/src/main.c (+ tests.yaml lists nrf5340dk/nrf5340/cpuapp; prj.conf has CONFIG_MPU_ALLOW_FLASH_WRITE=y so MPU is not the blocker).
3. The fprotect implementation for nRF5340 (SPU) sets, per 16 KiB block: secure=true, perm = EXECUTE|READ (WRITE cleared), **lock=true**:
   https://github.com/nrfconnect/sdk-nrf/blob/main/lib/fprotect/fprotect_spu.c (`nrf_spu_flashregion_set(NRF_SPU_S, idx, true, NRF_SPU_MEM_PERM_EXECUTE | NRF_SPU_MEM_PERM_READ, true)`).
   Nordic doc: "The driver uses a hardware peripheral (ACL, BPROT, RRAMC, or SPU, depending on the chip model) to protect the area. The protection is irreversible until a reset occurs." https://github.com/nrfconnect/sdk-nrf/blob/main/doc/nrf/libraries/security/bootloader/fprotect.rst (rendered: https://docs.nordicsemi.com/bundle/ncs-latest/page/nrf/libraries/security/bootloader/fprotect.html - rendering path not independently fetched; use the .rst source).
4. Spec NVMC chapter: flash is written by a 32-bit-word store to a flash address; page erase = writing 0xFFFFFFFF to the first word of the page with CONFIG.WEN=Een. Both are bus writes, so the SPU "Write" permission ("write or page erase access") gates them before the NVMC. NVMC page says the SPU "will guarantee that the non-secure code cannot write inside a secure page, since the transaction will never reach the NVMC controller." https://docs.nordicsemi.com/bundle/ps_nrf5340/page/nvmc.html (redirect http://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/nvmc.html). The NVMC page does not itself say SPU also stops secure writes; that is covered by (1)-(3).

Distinctions:
- **Non-secure CPU:** blocked by SECATTR (SecureFault) and by R/W/X (BusFault).
- **Secure CPU:** blocked by R/W/X only (BusFault). Not blocked by SECATTR.
- **Other masters/EasyDMA:** RAZ/WI + FLASHACCERR (spec table).
- **Debugger:** spec says only "The debugger can step through execute-protected memory regions." SPU behaviour for debugger *writes* is **not stated in the public SPU text**; debugger programming is governed by APPROTECT/SECURE APPROTECT/ERASEPROTECT (NVMC chapter table: CTRL-AP ERASEALL / NVMC ERASEALL). A DevZone thread reports the error "Access to the selected address is blocked by the SPU" when flashing a locked region (https://devzone.nordicsemi.com/f/nordic-q-a/100247/unable-to-recover-flash-nrf5340-on-nrf7002-dk - snippet only, thread body not read). Exact debugger-vs-SPU interaction **[needs non-public/community source]**.

## 3. Persistence and who sets the SPU

- LOCK = "can't be changed until the next reset" (header above). Unlocked PERM values also persist until reset (it is just a register file), but secure code may rewrite them freely.
- Setter: secure code at boot. In NCS: the immutable bootloader b0 (and the self-lock of the app partition via `fprotect_self`, SYS_INIT PRE_KERNEL_1 priority 0, "Locking should be performed as soon as possible": https://github.com/nrfconnect/sdk-nrf/blob/main/lib/fprotect/sys_init_fprotect.c). The default Zephyr secure image with SPM/TF-M also configures SPU for the NS partition split.
- Which resets clear the lock (soft reset, watchdog, pin, power-on) and the PERM reset value: the register-level reset-source table was not retrievable **[verify in PS PDF section on reset behavior / "Reset" chapter]**. The nrfx header and fprotect docs say only "until next (SoC) reset".
- Corollary for repair: after any reset the bootloader that ran first decides. If that code does not lock a region (stock MCUboot in NCS does not lock the app slots by default; only b0 and explicit fprotect do) then the next boot's app can write it.

## 4. ACL / BPROT on nRF5340?

- **App core: no ACL, no BPROT.** In the nrfx MDK, `NRF_ACL` is defined only in `nrf5340_network.h` (`NRF_ACL_NS` at 0x41080000); the application MDK has no ACL/BPROT definitions (grepped). Flash protection on the app core is SPU only. NCS `fprotect` Kconfig chooses the mechanism per SoC: `FPROTECT_BLOCK_SIZE` = SPU region size if CPU_HAS_NRF_IDAU (nRF5340 app, nRF9160), ACL block size if HAS_HW_NRF_ACL (nRF5340 net, nRF52), BPROT for nRF52 etc.: https://github.com/nrfconnect/sdk-nrf/blob/main/lib/fprotect/Kconfig
- **Network core: ACL** (Access control lists), configured by fprotect_acl.c; entries added only up to ACL_REGIONS_COUNT, no removal ("irreversible until a reset"): https://github.com/nrfconnect/sdk-nrf/blob/main/lib/fprotect/fprotect_acl.c ; Nordic netboot sample doc says the bootloader locks itself and the net-core app flash with ACL: https://developer.nordicsemi.com/nRF_Connect_SDK/doc/latest/nrf/samples/nrf5340/netboot/README.html (from search snippet; page body not read) and DevZone "ACL full" thread https://devzone.nordicsemi.com/f/nordic-q-a/80131/nrf53-network-core-bootloader-fails-to-start-because-acl-full (snippet only). ACL page of spec (net-core ACL register semantics, whether net-core ACL also covers app-core flash): **[verify; not retrieved]**.
- Other hard blocks independent of SPU, per NVMC chapter: power-fail comparator blocks erase/write when VDD < VPOF; ERASEPROTECT blocks erase-all; UICR changes need reset. https://docs.nordicsemi.com/bundle/ps_nrf5340/page/nvmc.html

## 5. Definitive Yes/No

**Can secure-privileged app-core code, without a debugger, rewrite a flash region the SPU protects?**
- **If the region has PERM.LOCK=1 with WRITE=0: NO** (BusFault; Nordic's fprotect negative test demonstrates it on nRF5340 app core). It stays unwritable until reset. The only no-debugger path is to cause a reset *and* run before/instead of whatever re-applies the lock (i.e. you control the first code after reset, or the locking code does not run), which means rewriting an unlocked earlier stage - impossible for the bootloader region itself if b0/immutable boot locks it first.
- **If WRITE=0 but LOCK=0: YES** (set WRITE=1 in the SPU from secure code, then NVMC write).
- ACL/BPROT add nothing on the app core; there is no extra layer beyond SPU.

## Open items (not in public docs fetched)
1. PERM reset value and the exact set of reset sources that clear LOCK **[needs spec PDF register page]**.
2. SPU behaviour toward SWD/debugger flash writes **[needs non-public/community source]**.
3. Whether the network-core ACL can cap app-core flash **[not retrieved]**.
4. Which regions the Pendant's bootloader actually locks (device-specific, out of scope here).

## Source URL index
- nRF5340 PS SPU: https://docs.nordicsemi.com/bundle/ps_nrf5340/page/spu.html
- nRF5340 PS NVMC: https://docs.nordicsemi.com/bundle/ps_nrf5340/page/nvmc.html
- nrfx MDK bitfields: https://github.com/NordicSemiconductor/nrfx/blob/master/bsp/stable/mdk/nrf53/nrf5340/nrf5340_application_bitfields.h
- nrfx SPU HAL: https://github.com/NordicSemiconductor/nrfx/blob/master/hal/nrf_spu.h
- nrfx SPU HAL docs: https://developer.nordicsemi.com/nRF_Connect_SDK/doc/2.0.0/nrfx/drivers/spu/hal.html
- NCS fprotect: https://github.com/nrfconnect/sdk-nrf/tree/main/lib/fprotect (fprotect_spu.c, fprotect_acl.c, sys_init_fprotect.c, Kconfig)
- NCS fprotect test: https://github.com/nrfconnect/sdk-nrf/tree/main/tests/drivers/fprotect/negative
- NCS fprotect doc: https://github.com/nrfconnect/sdk-nrf/blob/main/doc/nrf/libraries/security/bootloader/fprotect.rst
- DevZone SPU write: https://devzone.nordicsemi.com/f/nordic-q-a/76734/flash-write-issues-with-nrfx-on-nrf5340
- DevZone SPU-blocked flashing: https://devzone.nordicsemi.com/f/nordic-q-a/100247/unable-to-recover-flash-nrf5340-on-nrf7002-dk
- DevZone ACL full: https://devzone.nordicsemi.com/f/nordic-q-a/80131/nrf53-network-core-bootloader-fails-to-start-because-acl-full
