# Pendant 1.1.5 BLE parity and own-firmware plan

> **Historical plan (2026-12-17).** Stock parity/own-key analysis from before ownership completed; current state is [GOAL.md](../../../GOAL.md) and active reference is [docs/reference/README.md](../../reference/README.md).

Static analysis of the archive on 2026-12-17. The device state comes from [our unit's saved readback](../../reference/our-unit-state.md). This is the own-key build and partition companion to the [flashing runbook](flashing-runbook.md). The build and SWD steps have not been run on the desk unit.

## 1. Stock 1.1.5 BLE

The input was `refs/axAilotl__limitless-pendant-firmware/usb-shell-dumps/pendant-1.1.5-signed-app-0x14000-0x93D43.bin` (523,587 bytes, SHA-256 `94d38ea4f7cc8a273081ec6f5b76c87ab8b12bb11af08dd50c7c0016cd146eeb`). Its embedded build is `1.1.5 0e21a768aec0`. Addresses below are flash addresses unless marked RAM. File offset equals flash address minus `0x14000`. The MCUboot header is `0x200` bytes, the vectors begin at `0x14200`, and the Thumb reset entry is `0x35010` (vector word `0x35011`).

### GATT handler table

The audio service record at `0x7724C` points to six 20-byte attributes at `0x79028`. The startup copy at `0x51F3C` maps initialized data at flash `0x9243C` to RAM `0x20002000`, which resolves the UUID and characteristic pointers. In the table, UUID addresses point to Zephyr's type byte. Callbacks are instruction addresses with bit 0 cleared.

| Row in service order | Attribute address | UUID or declaration | Properties or permissions | Read / write callback |
|---|---:|---|---|---|
| Audio primary | `0x79028` | `0x2800` -> 632de001-604c-446b-a80f-7963e950f3fb at `0x93254` | Read | `0x6FDD4` / — |
| Audio RX declaration | `0x7903C` | `0x2803` -> e003 | Notify `0x10` | `0x6FF98` / — |
| Audio RX value | `0x79050` | 632de003-604c-446b-a80f-7963e950f3fb at `0x93232` | Notify. Stored permission `0x04` (read-encrypt), with no value-read callback | — / — |
| Audio RX CCC | `0x79064` | `0x2902` | Read/write `0x03` | `0x6FDA6` / `0x3DD38` |
| Audio TX declaration | `0x79078` | `0x2803` -> e002 | Write + write without response `0x0C` | `0x6FF98` / — |
| Audio TX value | `0x7908C` | 632de002-604c-446b-a80f-7963e950f3fb at `0x93210` | Encrypted write `0x08` in permission field. Stored mask `0x0C` also contains read-encrypt, with no read callback | — / `0x222A0` |
| SMP primary | `0x92964` | `0x2800` -> 8d53dc1d-1db7-4cd3-868b-8a527460aa84 at `0x93278` | Read | `0x6FDD4` / — |
| SMP declaration | `0x92978` | `0x2803` -> da2e7828 | Notify + write without response `0x14` | `0x6FF98` / — |
| SMP value | `0x9298C` | da2e7828-fbce-4e01-ae9e-261174997c48 at `0x93267` | Plain write permission `0x02` | — / `0x37654` |
| SMP CCC | `0x929A0` | `0x2902` | Read/write `0x03` | `0x6FDA6` / `0x3DD38` |

The audio UUIDs, direction and properties agree with [ble-protocol.md §§1–2](../../reference/ble-protocol.md). The e001 UUID also occurs in the advertising data at `0x931F3`. The SMP init at `0x3793C` calls registration at `0x37930` with service record RAM `0x2000251C` (flash initializer `0x92958`). The SMP value and CCC carry no encryption requirement at the attribute layer. This does not establish which operations an unbonded client can complete. The tables support Battery Service (`0x180F`). I found neither a Nordic UART service UUID nor a Device Information service declaration in this image.

### Command dispatch

The e002 write callback `0x222A0` checks the UUID and forwards to the registered receiver. `0x2248C` and `0x22444` feed the BLE queue. The worker calls `0x22534` at `0x22F60`. That function decodes the envelope with nanopb descriptor `0x78A54` (tags 1–4), appends the payload, and decodes the command once `seq + 1 == num_fragments`. The inner descriptor is `0x780F8`. The call at `0x22616` enters `0x20164`. At `0x201DA`, a Thumb `TBH` dispatches on `which_content - 1`. For each tag in 1–31, the target is `0x201DE + 2 * le16[0x201DE + 2 * (tag - 1)]`.

| Tag | Wire key | Case entry | Evidence in 1.1.5 |
|---:|---|---:|---|
| 6 | `32` | `0x20244` | Set current time. Descriptor `0x78000` has uint64 field 1. Handler calls `0x1FECC` and prepares a time response. |
| 7 | `3A` | `0x202B2` | Delete through the supplied page index. Descriptor `0x77FDC` has uint32 field 1. Handler logs the cutoff and calls `0x1EDA4`. |
| 8 | `42` | `0x203A4` | Download/mode flags. Descriptor `0x77FB4` has bool fields 1–2. Batch wins if both are set. The other combinations select live or off as documented. |
| 14 | `72` | `0x20504` | Get device info. Builds DeviceInfoMsg (reply field 1) and queues a response. |
| 15 | `7A` | `0x206E4` | Unpair. Descriptor `0x77E5C` has bool field 1. Handler logs `do_not_reset` and schedules distinct actions according to its value. |
| 17 | `8A 01` | `0x2072E` | Start recording. Dedicated log and recording state path. |
| 18 | `92 01` | `0x20776` | Stop recording. Dedicated log and recording state path. |
| 21 | `AA 01` | `0x208A8` | Get device status. Builds DeviceStatus (reply field 5). |
| 26 | `D2 01` | `0x208F0` | Set LED brightness. Descriptor `0x77D24` has uint32 field 1. Handler caps accepted values at 100, saves configuration and signals the LED/status update. |
| 28 | `E2 01` | `0x209AC` | Set server public key. Descriptor `0x77CDC` has a fixed 65-byte field 1. Handler calls `0x217F8` and logs encryption setup. |

**Deltas from the protocol document**

| Area | 1.1.5 result |
|---|---|
| Required command numbers | All nine match. Command 28 also matches. |
| Commands 2, 5 and 12 | The decoder recognizes these tags. Their jump-table entries go to the same unknown-command path at `0x20A34`. |
| Commands 32–34 | Absent from the compiled descriptor and beyond the dispatch range. Field 30 is still RequestData. |
| Pendant replies | Descriptor `0x7828C` contains fields 1–8, including ResponseData at 6. Real-time-audio message fields 9 and 10 are absent. The command 8 live mode is still present. |
| DeviceInfo fields | Descriptor `0x784F4` contains fields 1–15, including firmware string at 3, six-byte BLE MAC at 9 and 65-byte public key at 15. Field 16 (`factory_reset_id`) is absent. Status descriptor `0x783C4` contains fields 1–9. |
| Request acknowledgement | RequestData descriptor `0x7833C` has request ID and `do_not_ack`. The dispatcher saves the ID and checks the flag before calling the response queue at `0x229E8`. The BLE path for 14 reaches that queue. Command 7 has no dedicated data reply, but its BLE path can also queue a generic response. Delivery and request ID matching on a real link remain unverified. |
| Shell unpair | The saved 1.1.5 help lists `dev unpair`. The app image associates the unpair command with `dev`. Use the 1.1.5 spelling when referring to stock shell behavior. |

Static evidence establishes schema, dispatch and GATT configuration. It leaves live ATT errors, notification delivery, delete batching and reboot behavior open.

### Reproduce the analysis

```sh
image=refs/axAilotl__limitless-pendant-firmware/usb-shell-dumps/pendant-1.1.5-signed-app-0x14000-0x93D43.bin
scratch=$(mktemp -d)
shasum -a 256 "$image"
strings -a -t x "$image" > "$scratch/stock.strings"
arm-none-eabi-objdump -D -b binary -m arm -M force-thumb \
  --adjust-vma=0x14000 "$image" > "$scratch/stock.asm"
JAVA_HOME=/opt/homebrew/opt/openjdk@21 \
  /opt/homebrew/opt/ghidra/libexec/support/analyzeHeadless "$scratch" stock115 \
  -import "$image" -loader BinaryLoader -loader-baseAddr 0x14000 \
  -processor ARM:LE:32:v8-m
```

In the Ghidra 12.1.3 project, seed Thumb functions at `0x35010`, `0x222A0`, `0x22534`, `0x20164` and `0x3793C` with a headless script that calls `disassemble`, `createFunction` where needed, and `analyzeChanges`. Follow the dispatch halfwords with objdump if the decompiler merges cases. For nanopb, each descriptor's first word points to the field info and the halfword at descriptor +16 is the field count. The low two bits of each first field word encode its length as 1, 2, 4 or 8 words. The next six bits hold the low tag bits. The fields listed above all have tags below 64.

## 2. Own firmware for the desk unit

### Layout and first-boot choice

The stock app's `flash_area` table at `0x7B19C` has 16-byte entries (ID, offset, size, device pointer). The vendor 1.1.5 loader table at `0x10A08` agrees. In the app table, internal flash is device `0x76E54` and NAND is `0x76EA4`. All ranges are half-open. NAND addresses are offsets on the stock NAND flash device.

| Device / area | Stock range | First own build |
|---|---|---|
| APP MCUboot (ID 1) | `[0x00000,0x14000)` | Same. 80 KiB maximum. |
| APP primary (ID 5) | `[0x14000,0x100000)`, `0xEC000` bytes | `[0x14000,0xF7000)`, `0xE3000` bytes. Header `0x200`, vectors at `0x14200`. |
| APP settings for RePendant | Stock table has a separate internal area ID 10 at `[0xFF000,0x100000)` | Reserve eight 4 KiB pages at `[0xF7000,0xFF000)` for own NVS. Require all eight pages erased in the stock readback before first boot. Preserve ID 10. |
| NAND app secondary (ID 3) | `[0x10000,0xFC000)`, `0xEC000` bytes | Keep the stock 1.1.5 image in place. Direct recovery uses the internal slot. |
| NAND net secondary (ID 9) | `[0xFC000,0x13C000)`, `0x40000` bytes | Reserve unchanged. The saved header reported size zero. |
| Other stock NAND areas | `[0,0x10000)`, `[0x13C000,0x300000)`, capture area `[0x300000,0x17700000)` | Preserve the NAND, including the FTL metadata, settings and audio. |
| NET internal (AP1) | `[0x01000000,0x01040000)`. Stock B0N at `0x01000000`, provision at `0x010085A8`, HCI at `0x01008800`. | Build a matched own B0N, provision and HCI set. RePendant provision region starts at `0x01008580`. HCI still starts at `0x01008800`. |

RePendant ships an internal slot at `0x20000` and keeps a 32 KiB settings partition. The proposed layout moves the app back to `0x14000` and places own settings below the last stock page. If the proposed settings pages contain stock bytes, the first-boot plan stops until a settings region can be qualified and preserved. The first build uses RePendant's diagnostic profile. Its recorder and storage provisioning can follow once the stock data is backed up. RePendant defines its own BLE protocol. A stock-compatible client requires a separate implementation of the on-wire contract above. [RePendant build guide](https://github.com/COREkunas/RePendant/blob/9a711e8af90ea7853f9b873b203c323262b66a14/docs/BUILDING.md)

### Build and validate offline

1. Use NCS **v3.4.0** and its matching toolchain. Start `nrfutil sdk-manager toolchain launch --ncs-version v3.4.0 --shell`. Use the local SDK at `$HOME/ncs/v3.4.0` and a private source copy of `refs/COREkunas__RePendant` at `9a711e8af90ea7853f9b873b203c323262b66a14`. The `usb_firmware` sysbuild adds `independent_firmware/boards/openpendant/open_pendant` as its board source. Use its hardware pinout. From the copied root, run `python tools/fetch_dependencies.py` and `python tools/verify_opus_integration.py --source-only`.
2. In the copy, edit `usb_firmware/sysbuild/app_partitions.overlay`. Use `reg = <0x0 0x14000>` for `boot_partition`, `<0x14000 0xe3000>` for `slot0_partition`, and `<0xf7000 0x8000>` for `storage_partition`. Rename the unit addresses to match. The shared overlay sets the app code partition. `sysbuild/mcuboot.overlay` includes it and chooses `boot_partition`. Keep DTS partitioning (`SB_CONFIG_PARTITION_MANAGER=n`), single-app boot mode, slot-0 signature validation, CDC ACM/button recovery and UICR-based debug policy. Zephyr defaults the MCUboot app's `CONFIG_ROM_START_OFFSET` to `0x200`. Check it in the resolved app config.
3. Generate separate owner ECDSA-P256 keys once, outside the repo. Build with the full RePendant network set, including its PCD recovery configuration. If MCUboot overflows 80 KiB, rebuild with SWD-only radio servicing. Set `SB_CONFIG_NETCORE_APP_UPDATE=n`, remove the `single_slot_network.cmake` registration from `sysbuild.cmake`, remove the network image access hooks, PCD and flash simulator settings and their SRAM staging overlay, then recheck the generated SRAM layout and app serial recovery. The app and radio keys still stay separate. A loader above `0x14000` fails the build gate.

```sh
SDK="$HOME/ncs/v3.4.0"
export ZEPHYR_BASE="$SDK/zephyr"
CFW=/absolute/path/to/private/RePendant-copy
BUILD="$CFW/build/stock-offset"
KEYS="$HOME/.local/share/pendant-own-keys"
IMGTOOL="$SDK/bootloader/mcuboot/scripts/imgtool.py"
umask 077
mkdir -p "$KEYS"
APP_KEY="$KEYS/app-p256.pem"
NET_KEY="$KEYS/net-p256.pem"
test -e "$APP_KEY" || python "$IMGTOOL" keygen -t ecdsa-p256 -k "$APP_KEY"
test -e "$NET_KEY" || python "$IMGTOOL" keygen -t ecdsa-p256 -k "$NET_KEY"
cd "$SDK"
west build -b open_pendant/nrf5340/cpuapp --sysbuild \
  -s "$CFW/usb_firmware" -d "$BUILD" -- \
  -DOPENPENDANT_RECORDING_PROFILE=OFF \
  -DOPENPENDANT_NATIVE_STORAGE=OFF \
  -DOPENPENDANT_LONG_CONTROL=OFF \
  "-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"$APP_KEY\"" \
  "-DSB_CONFIG_SECURE_BOOT_SIGNING_KEY_FILE=\"$NET_KEY\""
```

4. Check the generated app and loader `zephyr.dts`, `.config`, ELF/map and address-bearing HEX. Check that both APP domains use the intended partition, signature type and UICR-based protection settings. Check that `NRF_*APPROTECT_LOCK` and `PCD_LOCK_NETCORE_DEBUG` are disabled wherever applicable. Verify the app with the public key and check the signed binary header and Thumb reset vector. Archive the output hashes, frozen west manifest and config with the private backup.

```sh
openssl pkey -in "$APP_KEY" -pubout -out "$KEYS/app-p256.pub.pem"
python "$IMGTOOL" dumpinfo "$BUILD/usb_firmware/zephyr/zephyr.signed.bin"
python "$IMGTOOL" verify -k "$KEYS/app-p256.pub.pem" \
  "$BUILD/usb_firmware/zephyr/zephyr.signed.bin"
```

| SWD input relative to `$BUILD` | Allowed absolute HEX data range |
|---|---|
| `b0n_provision_merged.hex` | `[0x01000000,0x01008800)`. Check B0N below `0x01008580` and its own key provision record in `[0x01008580,0x01008800)`. |
| `signed_by_b0_hci_ipc.hex` | `[0x01008800,0x01040000)`. Verify the B0N validation record and provisioning key against the owner network key using the NCS signing format. |
| `mcuboot/zephyr/zephyr.hex` | `[0,0x14000)`. Verify the embedded verification key against the owner app key. |
| `usb_firmware/zephyr/zephyr.signed.hex` | `[0x14000,0xF7000)`. Verify both signatures and compare the signed payloads. Sysbuild signs the HEX and BIN independently. |

Use `tools/swd/flash.py` for offline image and range verification. Keep the raw NET HEX separate from `signed_by_mcuboot_and_b0_hci_ipc.bin`, the optional recovery transport wrapper. The stock HCI controller uses an older stack. Keep stock B0N, provision and HCI together if qualifying an app-only experiment. For the matched build above, install the complete own set. [Local SWD tools](../../../tools/swd/README.md) · [MCUboot image tool](https://docs.mcuboot.com/imgtool.html)

### First SWD session and flash decision

1. Use RePendant's verified pad wiring. Start with CMSIS-DAP at **125 kHz**, target **1.8 V VTref**, and expect **DPIDR `0x6BA02477`**. Inspect AP0 (APP) and AP1 (NET) and confirm reads on both. Read APP FICR `0x00FF0204/208` and compare `0xF709FDA6/0xCEEC651D`. Re-read APP UICR `0x00FF8000` and `0x00FF801C` and expect `0x50FA50FA` at both. Check NET access separately. Stop on a protected AP, unexpected ID, or an unstable read. [RePendant wiring](https://github.com/COREkunas/RePendant/blob/9a711e8af90ea7853f9b873b203c323262b66a14/docs/FIRST_FLASH.md) · [Nordic AP selection](https://docs.nordicsemi.com/r/bundle/nan_042/page/app/nan_production_programming/select_coprocessor.html)
2. Before a write, capture both full internal flashes and both UICR pages twice. From an OpenOCD session with independently examined APP and NET Cortex-M targets, select the matching target with `targets pendant.app` or `targets pendant.net`, halt it and run these reads with absolute output paths. Keep the session attached. Check dump sizes, compare the two reads with `cmp`, and save SHA-256 checksums.

| Target | OpenOCD read (in a private dump directory) |
|---|---|
| APP | `dump_image stock-app-flash.bin 0x00000000 0x100000` |
| APP | `dump_image stock-app-uicr.bin 0x00FF8000 0x1000` |
| NET | `dump_image stock-net-flash.bin 0x01000000 0x40000` |
| NET | `dump_image stock-net-uicr.bin 0x01FF8000 0x1000` |

Use an OpenOCD build whose `nrf5` driver supports both nRF53 flash bases. Save this candidate config privately and start with `openocd -f pendant-swd.cfg`. Issue `pendant.net arp_examine` while the stock app has released the network core, before halting it for the read. Use `flash info 0 sectors` and `flash info 1 sectors` to check both bank geometries.

```tcl
adapter driver cmsis-dap
transport select swd
adapter speed 125
swd newdap pendant swd -expected-id 0x6ba02477
dap create pendant.dap -chain-position pendant.swd
target create pendant.app cortex_m -dap pendant.dap -ap-num 0
target create pendant.net cortex_m -dap pendant.dap -ap-num 1 -defer-examine
flash bank pendant.app.flash nrf5 0x00000000 0 0 0 pendant.app
flash bank pendant.net.flash nrf5 0x01000000 0 0 0 pendant.net
```

RePendant used a guarded pyOCD/DFP helper for NET programming. The OpenOCD setup requires local qualification. Stop if AP1 examination or reads fail, or if a bank reports bad sector geometry. If stock SPU blocks writes, qualify a controlled APP reset-halt before any write and recheck both APs and the stock dumps. Keep UICR as read.

3. Preserve external data separately. SWD internal dumps omit SPI NAND. Retain the saved flash/FTL map and privately export needed audio and settings while stock runs. Before any later NAND change, capture the readable NAND incl. both staging slots and FTL metadata with the owner-approved reader, then verify hashes and record unreadable ranges. Avoid booting a profile that mounts or formats stock NAND.
4. **No recover, ERASEALL, or page erase in this sequence.** Overlay the validated HEX segments onto copies of the stock dumps. Compare every changed 32-bit word. `(old & new) == new` is the 0-to-1 transition check. Require erased preimages (`0xFFFFFFFF`) for writes because a dump cannot establish how many times a programmed word has already been written. If any word fails, stop before the first write. Expect this gate to stop a normal replacement. Open APPROTECT permits debug access. Replacing populated firmware generally requires separately authorized **sector-local** erasure, with backed-up full-page preimages and an exact sector list. [Nordic NVMC write rules](https://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/nvmc.html)
5. Only if every domain passes the no-erase check, generate separate binary runs of contiguous, word-aligned changed data for the verified nRF53 driver. Select NET, write and verify B0N plus provision, then HCI. Some provisioning bytes share the page starting at `0x01008000`. Verify the entire page. Select APP, write and verify MCUboot, then the signed app. Use `flash write_image /absolute/path/to/run.bin ADDRESS bin` and `verify_image /absolute/path/to/run.bin ADDRESS bin` for each run while both cores are halted. Compare full internal flash readbacks with the expected overlays and both UICR readbacks with the stock dumps before reset. Keep both cores halted on failure. [OpenOCD flash commands](https://www.openocd.org/doc/html/Flash-Commands.html)
6. After a future authorized and fully verified install, reset with SWD attached and check USB app identity, button/LED and HCI initialization. Confirm button-entry USB MCUboot recovery, return to the app, cold boot, then recheck SWD access and UICR. Use the new build's USB settings and strings for enumeration checks. Verify a signed app-update artifact with the installed key before any subsequent recovery upload. The restore set is the same unit's full stock APP and NET dumps and the unchanged stock NAND. Restore stock NET if it changed, then stock APP, check full readback and boot while SWD is still attached. A restore that needs a 0-to-1 write also needs sector-erase authorization. The vendor NAND secondary is usable only with vendor trust restored or as a private source image.

### Qualify NAND secondary before enabling updates to it

Keep the first boot on internal direct recovery. Separately, qualify the fixed NAND staging area `[0x10000,0xFC000)`. Add `slot1_partition` (`reg = <0x10000 0xec000>`) over the stock NAND logical device in both app and loader devicetrees. Port or implement an adapter for the stock logical byte and erase geometry, including ECC, bad-block mapping and committed readback after power loss. Zephyr's raw SPI NAND driver alone gives no stock FTL mapping. Keep NET updates on SWD for this profile. Select `SB_CONFIG_MCUBOOT_MODE_OVERWRITE_ONLY=y` in place of single-app mode, drop single-slot-only PCD configuration and keep the same owner app key. Check both resolved flash maps, clean trailers, write alignment and maximum sector count. Limit the signed image to the usable size of the smaller internal primary.

Have the updater write the signed BIN through the slot1 flash area API and read it back before calling `boot_request_upgrade(BOOT_UPGRADE_PERMANENT)`. Boot MCUboot and check signature acceptance, copy to internal flash and boot through the vectors at `0x14200`. Test wrong-key rejection before copying, a bad block and interrupted staging and copy on a backed-up test target before authorizing replacement of the stock fallback on this unit. Overwrite-only needs a verified SWD restore path.

The files analyzed here establish the stock partition boundaries and BLE mapping. The exact own build output, NAND adapter, probe access, flash and boot remain to be verified.
