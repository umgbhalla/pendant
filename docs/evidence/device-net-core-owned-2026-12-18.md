# Own net-core image + app/net-core IPC + recovery policy (2026-12-18)

Device: `/dev/cu.usbmodem1101` serial `CEEC651DF709FDA6`, app USB
`2FE3:0111` `Pendant Own App`.

## Built our own net-core image

- Source project (gitignored build tree): `build/custom-net/`
  - `src/main.c`: minimal Zephyr net-core app; writes `NET1` (`0x4e455431`) to
    shared app-core SRAM `0x20070000` and increments a 32-bit counter at
    `0x20070004` every 100 ms.
  - board `open_pendant/nrf5340/cpunet`, overlay partitions B0N/provision/s0
    (`0x8800..0x40000`), `CONFIG_FW_INFO=y`, `CONFIG_USE_DT_CODE_PARTITION=y`.
- Raw `build/custom-net/build/zephyr/zephyr.bin`: 20,844 B (`0x516c`), linked at
  `0x01008800`; `fw_info` at +0x200 has magic `0x281ee6de,0x8fcebb4c,0x00003502`,
  total_size `0x3c`, size `0x516c`, address/boot_address `0x01008800`, valid
  `0x9102ffff`.
- Signing/validation block appended with our own network key
  (`build/custom-net/keys/net-ec256.pem`, fresh local EC-P256):
  `build/custom-net/signed_by_b0_net.bin` = 21,020 B (`raw + 0xB0`), validation
  magic `0x281ee6de,0x86518483,0x00013502`, address `0x01008800`, SHA-256 hash
  `581c567a98e61d7f606404ef807e392e826bd717b12c205d0f92219ccf353841` =
  SHA-256(raw), plus our public key and ECDSA signature.
- **Offline stock B0N emulator check** (`build/b0n-harness/b0n_emu.py`):
  `PCD STATUS_COPY` with staged image -> `reason=spin_copy_success`
  (`pc=0x1000660`), `validate_calls=2`, `pcd_copy_calls=1`, PCD after =
  `0xf103ce5d` (`DONE`), flash at net-flash offset `0x8800` equals our image.

## App-core PCD updater + net-core recovery policy

- App-specific DTS overlay `build/custom-fw/src/sysbuild/app_sram.overlay`
  reserves app-core SRAM `0x20000000..0x20001FFF` for the PCD command block
  (B0N fixed address 0x20000000); app RAM now `0x20002000..0x20070000`.
- New app module `build/custom-fw/src/src/net_update.c`, embedded net image via
  `net_image.S`:
  - `netupdate` shell command: copies embedded 21,020 B image to RAM staging
    (`0x20002b20`), sets `SPU.EXTDOMAIN[0]` = Secure (`0x10`), `RAMREGION[0]=0x17`,
    writes PCD `{COPY, stage, 21020, 0x8800}`, releases `RESET.NETWORK.FORCEOFF`,
    waits for PCD `DONE`, then pulses FORCEOFF to boot the new net app.
  - `netstatus` shell command: prints shared SRAM IPC magic/counter and PCD/SPU
    state.
  - App startup `net_core_init()`: sets `EXTDOMAIN[0]=0x10`, `RAMREGION[0]=0x17`,
    clears PCD block and shared IPC, holds/releases FORCEOFF so B0N boots our net
    app; waits for `NET1` heartbeat, and if absent reflashes embedded own net image
    via PCD as a recovery policy.
- Final signed app: `build/custom-fw/build/src/zephyr/zephyr.signed.bin`,
  115,970 B (`0x1c502`), sha256
  `e3d93d935b53eca65971763df3ce694b5a66d4bd08df24b29ab96d3a3862d07d`,
  CRC32 `0x078a9e32`; imgtool verified (digest
  `a5e326b5006dd8ba97965baa24dd96cb23f783112ca1a782c4f29d992cc3363c`).
  Custom loader binary unchanged (sha256 `fee2b4dc…d010`).

## Hardware verification

1. App `recovery` -> Pendant Bootloader `2FE3:0110`; uploaded new 115,970 B app
   image 0 in 9.8 s; reset `rc=0`; app returned `2FE3:0111`.
2. Initial `netstatus` (before update): no NET1 heartbeat.
3. `netupdate` over USB shell:
   `netupdate: 21020 B staged at 0x20002b20; pcd magic=0xf103ce5d offset=0x8800`
   `netupdate done; net ipc magic=0x4e455431 count=3`
4. `netstatus` loops:
   `net ipc magic=0x4e455431 (NET1) count=18; pcd=0xf103ce5d; extdomain=0x00000012`
   `net ipc magic=0x4e455431 (NET1) count=31; pcd=0xf103ce5d; extdomain=0x00000012`
   (counter increasing = our net-core app running).
5. Rebuilt app with startup `net_core_init`; flashed via loader (115,970 B,
   9.8 s). On boot: `netstatus` -> `magic=0x4e455431 (NET1) count=15;
   pcd=0x00000000; extdomain=0x00000012`; `devmem` confirmed
   `RAMREGION[0]=0x17`, `EXTDOMAIN[0]=0x12`.
6. `kernel reboot` (app-core reset): app re-enumerated `2FE3:0111`; `netstatus`
   again `magic=0x4e455431 count=11 -> 25` with `pcd=0x00000000`,
   `extdomain=0x12`: app startup reliably restarts net core and boots our own net
   image across app reset.

Stock B0N and provision remain in place; our own net-core app is now installed at
`0x01008800`. Remaining phase-2 goals: nRF7002 Wi-Fi plumbing and local audio.
