# Firmware build — OpenPendant (RePendant) from source, our own keys

> **Historical build note (2026-12-17/18).** Superseded by the tracked clean firmware and active runbook [REPRODUCE.md](../../../REPRODUCE.md); do not follow old SWD/RePendant layout steps on the owned device.

Built 2026-12-17 on nemesis (macOS arm64). **No device was touched**: nothing was flashed and nothing connected to /dev/cu.usbmodem101 or BLE. Nothing is committed.

## Result
The **full build succeeded**: the RePendant/OpenPendant `usb_firmware` image for `open_pendant/nrf5340/cpuapp` with the recording, native-storage and long-control profiles. Sysbuild produced all four images: the app (MCUboot-signed), app-core MCUboot, net-core b0n plus provisioning, and the net-core HCI-IPC radio image (b0n-signed and MCUboot-wrapped). Everything is signed with **our** keys. The fallback (hello_world + MCUboot) was not needed.

## Versions
| piece | version |
|---|---|
| nRF Connect SDK | **v3.4.0** (`~/ncs/v3.4.0`, west workspace, nrf tag v3.4.0) |
| Zephyr | 4.4.0 (sdk-zephyr bf801e4e) |
| MCUboot | sdk-mcuboot c1d2d12, imgtool 2.2.0 |
| Toolchain | `/opt/nordic/ncs/toolchains/ccc010f809` (nrfutil toolchain-manager 0.15.0) |
| Compiler | Zephyr SDK 1.0.1, arm-zephyr-eabi-gcc 14.3.0 |
| Build tools | west 1.5.0, CMake 4.2.1, Ninja 1.13.2, Python 3.12.4 (bundled) |
| nrfutil | 9.0.0 (Homebrew cask `nrfutil` 1.4.2 launcher) |
| Source | refs/COREkunas__RePendant @ 9a711e8 (fw 0.4.63 "recording-lights"), Apache-2.0 |
| Opus | 1.6.1 tarball, sha256 6ffcb593…411a1, SOURCE_VERIFIED (482 files) |

Note that this is **Zephyr 4.4 / NCS 3.4**, not the stock firmware's Zephyr 3.5.99 / NCS ~2.6.

## Exact steps
```sh
# 1. nrfutil + SDK/toolchain manager (light installs)
brew install --cask nrfutil
nrfutil install sdk-manager toolchain-manager
nrfutil sdk-manager install v3.4.0     # toolchain -> /opt/nordic/ncs/toolchains/ccc010f809, SDK -> ~/ncs/v3.4.0
#   (The SDK tree was already complete from an earlier attempt: `west list` showed every project present.
#    The redundant ~2 GB bundle re-download was stopped. On a fresh machine, let this finish.)

# 2. Pinned Opus source, which RePendant needs (whisper.cpp only matters for the Android app, so skipped)
cd refs/COREkunas__RePendant
mkdir -p .tools/downloads third_party
curl -fsSL -o .tools/downloads/opus-1.6.1.tar.gz https://downloads.xiph.org/releases/opus/opus-1.6.1.tar.gz
shasum -a 256 .tools/downloads/opus-1.6.1.tar.gz   # must be 6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1
tar -C third_party -xzf .tools/downloads/opus-1.6.1.tar.gz
nrfutil toolchain-manager launch --ncs-version v3.4.0 -- python3 tools/verify_opus_integration.py --source-only

# 3. Our signing keys (one-time; see "Keys" below)
I=~/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py
nrfutil toolchain-manager launch --ncs-version v3.4.0 -- python3 $I keygen -t ecdsa-p256 -k dumps/keys/pendant-app-ec256.pem
nrfutil toolchain-manager launch --ncs-version v3.4.0 -- python3 $I keygen -t ecdsa-p256 -k dumps/keys/pendant-net-ec256.pem

# 4. Build (wrapper records the exact west command)
tools/build-firmware.sh          # needs a fresh build dir; takes ~2 min
```
`tools/build-firmware.sh` runs this inside the v3.4.0 toolchain env, with `ZEPHYR_BASE=~/ncs/v3.4.0/zephyr`:
```sh
west build -b open_pendant/nrf5340/cpuapp --sysbuild -s refs/COREkunas__RePendant/usb_firmware \
  -d refs/COREkunas__RePendant/build/ours -- \
  -DOPENPENDANT_RECORDING_PROFILE=ON -DOPENPENDANT_NATIVE_STORAGE=ON -DOPENPENDANT_LONG_CONTROL=ON \
  -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<abs>/dumps/keys/pendant-app-ec256.pem\" \
  -DSB_CONFIG_SECURE_BOOT_SIGNING_KEY_FILE=\"<abs>/dumps/keys/pendant-net-ec256.pem\"
```
Two gotchas came up, and the script handles both:
- The key-file `SB_CONFIG_*` values are Kconfig **strings** and need literal `\"…\"` quotes. Without them Kconfig ignores the assignment ("malformed string literal") and aborts.
- RePendant's Opus audit step (`verify_opus_integration.py`) refuses a build dir outside the RePendant checkout ("Audit paths must stay within this workspace app build"). So the build runs in `refs/COREkunas__RePendant/build/ours`, and `build/openpendant` is a symlink to it. Both paths are gitignored: `refs/` already was, and `build/` has been added to .gitignore.

Full build log: `build/openpendant-build.log`.

## Artifacts (`build/openpendant/` → `refs/COREkunas__RePendant/build/ours/`)
| file | bytes | address range | what |
|---|---:|---|---|
| `usb_firmware/zephyr/zephyr.signed.bin` | 558148 | (load @ slot0 0x00020000) | **app**, MCUboot image v0.4.63+0, ECDSA-P256 signed with our app key |
| `usb_firmware/zephyr/zephyr.signed.hex` | 1535068 | 0x00020000–0x000a8442 | same image, address-mapped for SWD |
| `mcuboot/zephyr/zephyr.hex` | 153774 | 0x00000000–0x0000d568 | **app-core MCUboot**, embeds our app public key |
| `b0n_provision_merged.hex` | 52700 | 0x01000000–0x01004ab8 + 0x010085a8–0x010085c8 | **net-core b0n** + provisioning page (our net key hash) |
| `net_provision.hex` | 116 | 0x010085a8–0x010085c8 | provisioning data only |
| `signed_by_b0_hci_ipc.hex` | 346976 | 0x01008800–0x010274c4 | **net-core radio (hci_ipc)**, b0n-validated with our net key, SWD input |
| `signed_by_mcuboot_and_b0_hci_ipc.bin` | 126811 | n/a | net image **wrapped** for MCUboot/PCD USB recovery; signed with our app key. Not for raw SWD use |
| `usb_firmware/zephyr/zephyr.elf` | 6865180 | n/a | app ELF with symbols (for Ghidra/gdb) |

No image writes UICR (0x00FF8000…). APPROTECT stays as it is.

Memory use (from the log):
- app: FLASH 557996 / 884570 B (63%), RAM 448360 B / 440 KB (**99.5%**, Opus + buffers)
- MCUboot: 54632 B / 128 KB, plus a 256 KB NET_UPDATE_RAM window
- b0n: 19128 / 34176 B
- hci_ipc: 125972 B / 222 KB

### Signature checks done
- `imgtool verify -k pendant-app-ec256.pem zephyr.signed.bin` → "Image was correctly validated". Verifying with the net key → "No signature found", which is correct.
- The app image TLV KEYHASH is `f6190d65…69ca`, the SHA-256 of our app SPKI.
- The wrapped net `.bin` verifies against the app key.
- The provisioning page contains sha256(our net raw pubkey)[:16] = `3324b91c751c5b60223e47963c873251`. The b0n-signed net image carries our net pubkey.

## Flash layout vs stock (important before any SWD flash)
| region | stock 1.1.5 (our unit) | OpenPendant build |
|---|---|---|
| app MCUboot | 0x00000–0x14000 (80 KiB), vendor key | 0x00000–0x20000 (128 KiB), **our key** |
| app slot0 | 0x14000… (hdr 0x200, entry 0x35010) | 0x20000–0xF8000 (864 KiB), single slot, no swap/rollback |
| app slot1 | NAND (external) | none (`MCUBOOT_MODE_SINGLE_APP`) |
| settings/NVS | stock layout | 0xF8000–0x100000 (32 KiB) |
| net b0n / provision | B0N (stock) | 0x01000000 (0x8580) / 0x01008580 (0x280) |
| net app | stock radio | 0x01008800–0x01040000 (222 KiB) |

These layouts are **incompatible**. Flashing our MCUboot overwrites the stock app's start (0x14000–0x20000), and the stock app cannot boot under our bootloader anyway because of the key and the offset. It is all-or-nothing on **both** cores. A stock restore depends on having a full SWD dump of both cores first.

## Keys
- `dumps/keys/pendant-app-ec256.pem`: ECDSA P-256 (PKCS#8 PEM, unencrypted). Signs the app MCUboot image and the wrapped net update. SPKI sha256 `f6190d655f3bbad8ebc2b743f80f70de078794199c90c5d05514a3d6009269ca`.
- `dumps/keys/pendant-net-ec256.pem`: ECDSA P-256. Signs the net-core image for b0n. SPKI sha256 `010815316d5d5aa6c5454c47641f0a26ec40ac33d7c8dbcaf7e537f6772e67d0`.
- The `.pub.pem` and `.pub.c` (imgtool getpub) files sit beside the keys. The directory is chmod 700 and the keys are 600. All of `dumps/` is gitignored (verified with `git check-ignore`).
- **Back these keys up off-laptop (password manager or encrypted USB).** Once our MCUboot is on the device, losing the app key means every future app update needs SWD again. Never regenerate them for an installed unit, and never use the SDK's example `root-ec-p256.pem`.

## Blockers / realistic next step
Nothing blocks the build. What's left is hardware and safety:
1. **SWD probe** (MCU-Link/J-Link/CMSIS-DAP at 1.8 V Vref). Our unit's APPROTECT is already open (docs/reference/our-unit-state.md).
2. **Full dump first**: read app flash 0x0–0x100000, net flash 0x01000000–0x01040000, and the UICR of both cores. Store them in `dumps/`. This is the only restore path back to stock; nobody has proven a stock restore.
3. Pull any wanted recordings off the NAND with the local client before flashing. OpenPendant uses its own Dhara NAND layout.
4. Program in RePendant FIRST_FLASH.md order: net `b0n_provision_merged.hex` + `signed_by_b0_hci_ipc.hex` → app `mcuboot/zephyr/zephyr.hex` + `usb_firmware/zephyr/zephyr.signed.hex` → readback-compare. **Skip** the recover/ERASEALL step, since debug is already open. Do not use `west flash` or a merged hex blindly.
5. After that, updates go over USB: MCUboot serial recovery with `zephyr.signed.bin` and the wrapped net `.bin`, signed with our keys, with no probe needed.

To build our own app instead of RePendant's, keep the board (`independent_firmware/boards/openpendant`) and the `usb_firmware/sysbuild*` files, and swap `src/`. The same wrapper and keys apply.
