# Phase 2 step: software recovery trigger + app update over custom loader recovery (2026-12-18)

Device: `/dev/cu.usbmodem1101`, serial `CEEC651DF709FDA6`.

## Implemented

- Added `recovery` Zephyr shell command to our app (`build/custom-fw/src/src/main.c`):
  calls `bootmode_set(BOOT_MODE_TYPE_BOOTLOADER)` (retention byte at GPREGRET1
  `0x5000551c` = `1`) and `sys_reboot(SYS_REBOOT_COLD)`.
- Enabled retention boot-mode support in the app: `CONFIG_RETAINED_MEM=y`,
  `CONFIG_RETAINED_MEM_NRF_GPREGRET=y`, `CONFIG_RETENTION=y`,
  `CONFIG_RETENTION_BOOT_MODE=y`.
- Our custom loader already had `CONFIG_BOOT_SERIAL_BOOT_MODE=y`; it checks
  `bootmode_check(BOOT_MODE_TYPE_BOOTLOADER) == 1`, clears the byte, and enters
  its single-slot CDC ACM serial recovery (`2FE3:0110`, product `Pendant Bootloader`).
- Rebuilt app: signed `build/custom-fw/build/src/zephyr/zephyr.signed.bin`,
  93,847 B (`0x16e97`), sha256
  `572d25136b0f972b9ac699eb685e5e764f4fb2759cb18290d87ba6693b73f7e4`,
  CRC32 `0xba2c32d2`, imgtool verified (version `0.0.0+0`, digest
  `cc8552da4051ba92864ff7a54bf3e492bb5e634752e1fb2f4ea4b38df1a709a2`).
  Custom loader binary unchanged (sha256 `fee2b4dc…d010`).
- Regenerated composite staging artifacts: `composite.bin` 147,880 B, CRC32
  `0xa21d5295`, sha256 `c49c98c6…7065`; shellcode rebuilt with new app CRC.

## Verified on hardware

1. Entered custom loader recovery from old app using the raw retention register
   equivalent: shell `devmem 0x5000551c 32 1`, `devmem 0x5000551c 32` readback
   `0x1`, `kernel reboot` → USB re-enumerated as `Pendant Bootloader`,
   `2FE3:0110`.
2. Uploaded new signed app via `build/custom-fw/upload_app.py` as serial-recovery
   image 0 in 1,956 × 48 B chunks (final 7 B) in `7.9 s`; all offsets acknowledged
   to `0x16e97`; OS reset frame returned `rc=0`.
3. Device returned as `Pendant Own App` (`2FE3:0111`); banner:
   `PENDANT_OWN_APP boot: usb_enable=0`, `PENDANT_OWN_APP alive at 1 ms`.
4. `help` lists `recovery : Reboot into our loader USB serial recovery (2FE3:0110)`.
5. Sending `recovery` over the app shell disconnected and re-enumerated as
   `Pendant Bootloader` (`2FE3:0110`).
6. Sending an OS reset frame to the custom loader without re-uploading booted
   the existing signed app again (`Pendant Own App`, `2FE3:0111`).

Result: app updates now take only USB shell `recovery` → loader CDC recovery
image-0 upload → reset; no button/SWD/stock tooling required.
