# Custom app-core firmware build plan

> **Historical design (2026-12-17/18).** The loader was already replaced and tracked clean firmware now lives in `firmware/`; active build/ops are in [REPRODUCE.md](../../../REPRODUCE.md) and [GOAL.md](../../../GOAL.md).

> **Correction (2026-12-17):** The stock loader is
> `MCUBOOT_OVERWRITE_ONLY` (`BOOT_UPGRADE_ONLY`), **not** scratch-swap — see
> [mcuboot-stock-fingerprint.md](../../reference/mcuboot-stock-fingerprint.md). Earlier text here
> described stock scratch swap and proposed a multi-slot/scratch build; that is
> superseded. Stock overwrite-only copies from an external NAND secondary slot,
> while v1 below is **single-slot** (no secondary/scratch, direct serial upload
> to the one app slot) because the NAND/FTL flash-area backend is not yet
> available. A custom loader can later move to overwrite-only multi-slot with a
> NAND/FTL adapter without changing the internal partition boundaries.

Static build roadmap and offline build record for the owner's nRF5340 Pendant.
No device operations or flash writes are part of this plan. The assumed future
install owns app-core MCUboot flash `[0x00000, 0x14000)` (80 KiB); this document
does not authorize or describe an install procedure.

## Bottom line

**The target app-core layout now builds offline with NCS v3.4.0** using the
RePendant board and sysbuild scaffold, a fresh local EC-P256 key, and a minimal
app. Artifacts are under gitignored `build/custom-fw/`:

- **Loader:** `53,672 B` (`0xd1a8`), raw at `0x0`, reset vector `0x3529`, fits
  in the `0x14000` (81,920 B) region with **28,248 B** headroom.
- **App:** minimal boot placeholder signed with the same fresh key; signed image
  is `28,662 B` (`0x6ff6`), linked for slot0 at `0x14000`, header at `0x14000`,
  vectors at flash `0x14200`, signed image verifies with `imgtool`.
- **Layout:** loader `[0x000000, 0x014000)`, app primary
  `[0x014000, 0x100000)` (`0xEC000`), single app slot, no secondary/scratch.
- **Config:** `CONFIG_SINGLE_APPLICATION_SLOT=y`, ECDSA-P256,
  `CONFIG_BOOT_VALIDATE_SLOT0=y`, CDC-ACM serial recovery, GPIO button +
  retained boot-mode entrance, `CONFIG_FPROTECT=y` with 16 KiB granularity.
- **No device was touched; nothing was flashed or connected.**

The one intentionally deferred piece is the stock external NAND/FTL secondary
slot. Stock overwrite-only updates from NAND area 3; v1 instead uses single-slot
serial recovery, which uploads image 0 directly into `slot0_partition`. There is
still no loader-region write primitive, so this image is only ready for when
persistence lands (SWD/probe or another loader-write path).

## What to reuse

| Reference | Evidence and reusable parts | Do not assume |
|---|---|---|
| `refs/COREkunas__RePendant/` | Working board target `open_pendant/nrf5340/cpuapp`; board files in `independent_firmware/boards/openpendant/`; working USB CDC ACM overlay pattern; sysbuild, MCUboot signing, serial recovery, and NCS 3.4 build examples in `usb_firmware/`. | The app partition overlay sets MCUboot to `0x00000–0x1FFFF` and app slot0 to `0x20000–0xF7FFF`. `sysbuild.conf` selects `MCUBOOT_MODE_SINGLE_APP` and net-core/PCD update machinery not needed for the app-only placeholder. Its layout is not the target layout; only the board/sysbuild structure was reused. |
| `refs/axAilotl__limitless-pendant-firmware/bootloader/ours/` | `mcuboot-rev2.conf` and overlay show an app-core loader at offset `0x14000`, ECDSA-P256, CDC ACM recovery, one app slot. Its README documents a 56,276-byte owner-key rev2 loader built with Zephyr 3.5 / SDK 0.16.4. Useful as a compact single-slot config comparison. | rev2 is single-slot, not stock overwrite-only-with-NAND-secondary. Its DK overlay is a build reference, not the Pendant board description. Do not copy its binary or private-key material into a new build. |
| `refs/shade-familiar__limitless-libre/` | Hardware and staged-firmware planning only. | Its `boards/README.md` says the board definition is not created; `firmware/README.md` says no firmware code exists. The documented `limitless_pendant_nrf5340_cpuapp` target and rollback workflow are future plans, not a working build. |
| `refs/BasedHardware__omi/` and `refs/afalagangilpatrick-oss__omi-pendant-custom-firmware/` | Working nRF5340 Zephyr firmware/build structure and generic sysbuild/MCUboot examples; Omi uses a custom board. | Different board and hardware. Reuse build-system patterns only, not its pin map, partitions, firmware, or OTA assumptions. |

### Project/configuration used by the offline build

The working scratch project is in gitignored `build/custom-fw/src/`:

- `CMakeLists.txt`, `prj.conf`, `src/main.c` — minimal boot-placeholder app.
- `app.overlay` — shared `mcuboot-button0 = &pendant_button` alias and
  GPREGRET1 `boot-mode` retention byte.
- `sysbuild.conf` — `SB_CONFIG_BOOTLOADER_MCUBOOT=y`,
  `SB_CONFIG_MCUBOOT_MODE_SINGLE_APP=y`, `SB_CONFIG_MCUBOOT_UPDATEABLE_IMAGES=1`,
  `SB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y`,
  `SB_CONFIG_NETCORE_NONE=y`, `SB_CONFIG_PARTITION_MANAGER=n`,
  `SB_CONFIG_MCUBOOT_NRF53_MULTI_IMAGE_UPDATE=n`.
- `sysbuild.cmake`, `sysbuild/app_partitions.overlay` — same internal-flash map
  for app and MCUboot: `boot_partition [0x0, 0x14000)`, `slot0_partition
  [0x14000, 0x100000)` (`0xEC000`), no slot1/storage.
- `sysbuild/mcuboot.overlay`, `sysbuild/mcuboot.conf`,
  `sysbuild/mcuboot/prj.conf` — CDC-ACM recovery, ECDSA-P256, slot0
  validation, FPROTECT, single-slot.
- `keys/custom-app-ec256.pem` (fresh, chmod 600),
  `keys/custom-app-ec256.pub.pem`, `keys/custom-app-ec256.pub.c` — **new local
  key generated for this build**, not reused from `refs/` or `dumps/`. Back it
  up or replace it before any real install; `build/` is ignored by Git.

For a later app, keep the board/sysbuild scaffold and swap in the real app with
its own `CMakeLists.txt`, `prj.conf`, overlays, and the same permanent signing
key. If the stock NAND/FTL multi-slot path is revisited, add the flash-area
adapter and a NAND-backed `slot1_partition`; do not change the loader/app
internal-flash boundaries.

## Layout and update model

Confirmed stock layout and v1 custom-build constraints:

| Region | Address / area | Status |
|---|---|---|
| App-core MCUboot | `[0x000000, 0x014000)` | Confirmed 80 KiB stock loader region. Replacement must be raw app-core MCUboot at address zero, not an MCUboot-wrapped image. |
| App primary | `[0x014000, 0x100000)`, size `0xEC000` | Confirmed stock primary range. App MCUboot header is `0x200` bytes; vectors begin at `0x14200`. `docs/archive/history/astra-firmware-plan.md` proposes a smaller `[0x14000,0xF7000)` primary to preserve internal settings, but that proposal is not validated and was not used by v1. |
| NAND app secondary | logical area 3, `[0x10000,0xFC000)`, size `0xEC000` | Confirmed stock logical range; not an app-core address. **Not used by v1 single-slot build.** |
| NAND scratch | not used | Stock is overwrite-only and has no scratch partition; v1 single-slot also has no scratch partition. |
| NAND net secondary | logical area 9, `[0xFC000,0x13C000)` | Separate network-core staging area; not needed by a USB-only app-core placeholder. |
| Net core | separate nRF5340 network-core flash | B0N, provisioning, and HCI IPC are separate images. They are not part of the app-core MCUboot binary. v1 leaves the net core unchanged and builds no net-core image. |

The stock app-primary and app-secondary areas are both reported as `0xEC000`.
For future overwrite-only multi-slot support, resolve the actual primary,
secondary, and settings boundaries in both generated `zephyr.dts` files and
verify compatibility against the exact MCUboot source before enabling it. The
stock binary contains the compatibility warnings, but that fingerprint alone
does not identify a complete bootloader-safe NAND/FTL descriptor.

For the first app milestone, keep the net core unchanged and disable Bluetooth
in the app. USB CDC ACM does not require a replacement net-core image. BLE later
requires a compatible HCI IPC network image and matching shared-memory/IPC
settings.

## MCUboot configuration targets

The v1 loader starts from the RePendant board/sysbuild configuration but uses a
fresh minimal MCUboot configuration for the stock address map. Resolved target
settings in `build/custom-fw/build/mcuboot/zephyr/.config`:

```conf
CONFIG_SINGLE_APPLICATION_SLOT=y
CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y
CONFIG_BOOT_VALIDATE_SLOT0=y
CONFIG_MCUBOOT_SERIAL=y
CONFIG_BOOT_SERIAL_CDC_ACM=y
CONFIG_USB_CDC_ACM=y
CONFIG_USB_DEVICE_VID=0x2FE3
CONFIG_USB_DEVICE_PID=0x0110
CONFIG_BOOT_SERIAL_ENTRANCE_GPIO=y
CONFIG_BOOT_SERIAL_DETECT_DELAY=0
CONFIG_BOOT_SERIAL_NO_APPLICATION=y
CONFIG_BOOT_SERIAL_BOOT_MODE=y
CONFIG_BOOT_SERIAL_WAIT_FOR_DFU=n
CONFIG_RETAINED_MEM=y
CONFIG_RETENTION=y
CONFIG_RETENTION_BOOT_MODE=y
CONFIG_BOOT_ERASE_PROGRESSIVELY=y
CONFIG_BOOT_MGMT_CUSTOM_STORAGE_ERASE=n
CONFIG_FPROTECT=y
# CONFIG_FPROTECT_BLOCK_SIZE is not user-configurable in NCS 3.4.
# It resolves from NRF_SPU_FLASH_REGION_SIZE to 0x4000 (16 KiB).
```

Notes on the configuration:

- `CONFIG_FPROTECT_BLOCK_SIZE=0x4000` must **not** be assigned in
  `mcuboot.conf`: NCS 3.4 Kconfig rejects it as not directly user-configurable.
  The default resolves to `CONFIG_NRF_SPU_FLASH_REGION_SIZE=0x4000`.
- `CONFIG_BOOT_SERIAL_DIRECT_IMAGE_UPLOAD` is intentionally unset in v1. In NCS
  3.4 its Kconfig dependency for `SINGLE_APPLICATION_SLOT` on nRF5340 requires
  the nRF53 image-access hook plus flash simulator (`BOOT_IMAGE_ACCESS_HOOK_NRF5340
  && FLASH_SIMULATOR && zephyr,sim-flash`), i.e. RePendant's net-core/PCD
  staging machinery. Without it, MCUboot serial recovery opens image 0's primary
  slot directly (`slot0_partition`), so uploads to image 0 still overwrite the
  single app slot. If the stock image-number field/direct-upload symbol is
  required later, add that hook/simulator path or move to the multi-slot NAND
  overwrite-only configuration.
- USB IDs use the stock values `0x2FE3:0x0110` for CDC-ACM recovery
  compatibility; product/manufacturer strings are local development strings.
- The GPIO entrance uses the RePendant board's `pendant_button` alias
  (`mcuboot-button0`); confirm the Pendant button pin independently before
  relying on the button path in hardware. `BOOT_SERIAL_NO_APPLICATION` and the
  retained boot-mode byte provide the remaining recovery entry paths.
- `MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` / serial recovery is **not** a
  loader-region update path. The stock image fingerprint confirms serial
  recovery, direct-image-upload support, and ECDSA-P256 validation; v1 proves
  an owner-key loader/app pair builds, not that every stock serial behavior is
  identical.

### SPU policy

Use the MCUboot pre-handoff protection path to lock the **boot partition only**
after a valid app is selected. In the installed NCS v3.4 MCUboot,
`boot/zephyr/main.c` calls `fprotect_area(FPROTECT_REGION_OFFSET,
FPROTECT_REGION_SIZE)` before `do_boot()` when `CONFIG_FPROTECT` is enabled. With
the single-app devicetree map, `sysflash.h` defines the range from
`boot_partition`: offset `0x0`, size aligned up to 16 KiB = `0x14000`. The
generated `zephyr.dts` confirms `boot_partition reg = <0x0 0x14000>`. Renode's
current platform does not model NVMC/SPU behavior, so actual SPU lock semantics
still require later hardware readback; do not treat simulation as proof of the
lock.

Keep APPROTECT/UICR policy separate from the loader-region SPU policy. The build
does not write UICR. Decide whether debug remains open or is locked only as a
separate, explicit security decision; do not inherit RePendant's development
debug settings accidentally. The v1 build does not carry RePendant's
`development_access.cmake` UICR overrides.

## Local toolchain and reproducible commands

The installed workspace is `~/ncs/v3.4.0` (Zephyr 4.4.0, MCUboot revision
`ncs-v3.4.0`, west 1.5.0, GCC 14.3.0). The toolchain Python is important:
running this checkout's `imgtool.py` under the system Python failed because
`intelhex` was unavailable; the bundled Python has the dependency and was
verified to run the tool.

### Fresh key (generated for the offline build)

```sh
ROOT=/Users/zeus/hub/pendant
CFW="$ROOT/build/custom-fw"
SDK="$HOME/ncs/v3.4.0"
TC=/opt/nordic/ncs/toolchains/ccc010f809
PY="$TC/opt/python@3.12/bin/python3.12"
IMGTOOL="$SDK/bootloader/mcuboot/scripts/imgtool.py"

umask 077
mkdir -p "$CFW/keys"
"$PY" "$IMGTOOL" keygen -t ecdsa-p256 -k "$CFW/keys/custom-app-ec256.pem"
"$PY" "$IMGTOOL" getpub -k "$CFW/keys/custom-app-ec256.pem" -e pem \
  -o "$CFW/keys/custom-app-ec256.pub.pem"
"$PY" "$IMGTOOL" getpub -k "$CFW/keys/custom-app-ec256.pem" -e lang-c \
  -o "$CFW/keys/custom-app-ec256.pub.c"
```

The fresh key's hashes and public key:

- `custom-app-ec256.pem` sha256:
  `700afb73b6a889b6f843576bf7b80e17ec0f329b6d3f8203695e73232dfacd94`
- `custom-app-ec256.pub.pem` sha256:
  `5e24a9b806a1c2b269e1b54a9dcadde3b993596e3ba8b518af9d72576683e8c4`
- SPKI bytes (`ecdsa_pub_key`, 91 bytes) begin
  `3059301306072a8648ce3d020106082a8648ce3d030107034200044a4e3c...`.

Do **not** overwrite the existing `dumps/keys/pendant-app-ec256.pem` key unless
it is the intended permanent app key; the v1 build used the separate fresh key
above. Never regenerate a key after an install: the embedded loader public key
and app signature must match.

### Build (offline, target layout)

```sh
source "$HOME/ncs/env-v3.4.0.sh"
export ZEPHYR_BASE="$SDK/zephyr"
# west resolves to the toolchain's west; the project is under build/custom-fw/src
rm -rf "$CFW/build"
cd "$SDK"
west build -b open_pendant/nrf5340/cpuapp --sysbuild \
  -s "$CFW/src" -d "$CFW/build" -- \
  "-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"$CFW/keys/custom-app-ec256.pem\""
```

The Kconfig key-file value needs literal quotes (`\"…\"`), as in the tested
RePendant wrapper. The build is app-core only: no b0n/HCI-IPC/net-core images
are produced, and the RePendant checkout is used read-only for board files
(`BOARD_ROOT`). The app's raw `zephyr.bin` contains the 0x200-byte leading
header padding produced by Zephyr's MCUboot integration; the signed binary is
the installable artifact.

Sysbuild's generated signing command (see `build/custom-fw/build/src/build.ninja`)
is equivalent to:

```sh
"$PY" "$IMGTOOL" sign --version 0.0.0+0 --slot-size 0xec000 \
  --header-size 0x200 --overwrite-only --align 1 \
  -k "$CFW/keys/custom-app-ec256.pem" \
  "$CFW/build/src/zephyr/zephyr.bin" \
  "$CFW/build/src/zephyr/zephyr.signed.bin"
```

The app version is currently `0.0.0+0`; set an app `VERSION`/version overlay
when a real app is added. If signing outside sysbuild is needed, use the same
`--slot-size 0xec000`, `--header-size 0x200`, and `--overwrite-only` unless the
loader mode changes; sysbuild's generated command is preferred so imgtool flags
agree with the loader's resolved update mode.

### Verify outputs

```sh
APP_BIN="$CFW/build/src/zephyr/zephyr.signed.bin"
APP_PUB="$CFW/keys/custom-app-ec256.pub.pem"
"$PY" "$IMGTOOL" dumpinfo "$APP_BIN"
"$PY" "$IMGTOOL" verify -k "$APP_PUB" "$APP_BIN"
shasum -a 256 "$CFW/build/mcuboot/zephyr/zephyr.bin" \
  "$CFW/build/src/zephyr/zephyr.signed.bin" "$APP_PUB"
```

## Offline build result (2026-12-17)

Build log: `build/custom-fw/build.log`.

| Artifact | Bytes | Address / extent | sha256 |
|---|---:|---|---|
| `build/custom-fw/build/mcuboot/zephyr/zephyr.bin` | 53,672 (`0xd1a8`) | raw loader at `0x0`, hex `0x0–0xd1a7` (no data >= `0x14000`) | `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010` |
| `build/custom-fw/build/mcuboot/zephyr/zephyr.elf` | 1,549,684 | loader ELF | `87e04c89def3e57d798bec9f89762cfee2487cb9e22303a71c845352e66a4417` |
| `build/custom-fw/build/src/zephyr/zephyr.signed.bin` | 28,662 (`0x6ff6`) | header `0x14000`, payload `0x14200`, signed image ends `0x1aff6` (hex `0x14000–0x1aff7`) | `7bc59976612989d0c53ac0a69bf71eb0a865c991105b9b22e1c86b0a1e44008a` |
| `build/custom-fw/build/src/zephyr/zephyr.bin` | 28,512 (`0x6f60`) | raw app with 0x200 leading header pad, vectors at offset `0x200` | `34ce549ec1baa197f417b2f5ac581e8ecf4c27174ee99ea869db4f336f91cf39` |
| `build/custom-fw/build/src/zephyr/zephyr.elf` | 926,156 | app ELF | `—` |

### Header / vector checks

- **Loader start (raw at zero):** `SP = 0x20007288` (inside SRAM
  `0x20000000–0x2007FFFF`), `reset = 0x00003529` (Thumb bit set; target
  `0x3528`, inside `[0, 0x14000)`). First word is not MCUboot magic
  `0x96f3b83d`.
- **Loader build size:** `53,672 / 81,920 B` (65.52% of region); RAM
  `33,032 / 448 KiB`. Hex has zero bytes at or above `0x14000`.
- **App header at `0x14000`:** `magic = 0x96f3b83d`, `load_addr = 0x0`,
  `hdr_size = 0x200`, `img_size = 0x6d60`, `flags = 0x0`, version `0.0.0+0`;
  payload sha256
  `b7676156511a48fe2fb05a45752434978f5cc090da4b609bfec7fb3b62f5a27d`;
  image digest (TLV SHA256) `848f53480ea0d407c43967804719e70035a4c72746071605101abfd23bd18569`.
- **App vectors at flash `0x14200` (signed offset `0x200`):** `SP =
  0x200018a0`, `reset = 0x00014e49` (Thumb bit set; target `0x14e48`, inside
  slot0 `[0x14000, 0x100000)`).
- **Signature/key match:** `imgtool verify -k custom-app-ec256.pub.pem` →
  `Image was correctly validated`; KEYHASH TLV is
  `ae5dbd821b56f1d3c44a84cf91dc4e47e1a2a27c25daf2cebc4a1708686113ed`.
  MCUboot's generated `mcuboot/zephyr/autogen-pubkey.c` is byte-identical to
  the generated `.pub.c` and the 91-byte SPKI appears in the loader binary.
- **Partitions in both `zephyr.dts` files:** `boot_partition = <0x0 0x14000>`,
  `slot0_partition = <0x14000 0xec000>`; no slot1/scratch/storage partition.
- **Resolved loader settings:** `SINGLE_APPLICATION_SLOT=y`,
  `BOOT_UPGRADE_ONLY`/swap options absent (single-slot mode),
  `BOOT_VALIDATE_SLOT0=y`, `BOOT_SIGNATURE_TYPE_ECDSA_P256=y`,
  `MCUBOOT_SERIAL=y`, `BOOT_SERIAL_CDC_ACM=y`, `BOOT_SERIAL_ENTRANCE_GPIO=y`,
  `BOOT_SERIAL_NO_APPLICATION=y`, `BOOT_SERIAL_BOOT_MODE=y`,
  `BOOT_SERIAL_WAIT_FOR_DFU=n`, `FPROTECT=y`,
  `NRF_SPU_FLASH_REGION_SIZE=0x4000`, `FPROTECT_BLOCK_SIZE=0x4000`.
  `MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` is not set (see note above).
- **Build warnings:** only expected devicetree duplicate-unit-address warnings
  from the board includes and Kconfig deprecation warnings for
  `BOOT_ECDSA_TINYCRYPT`/`USB_DEVICE_DRIVER`/`USB_DEVICE_STACK`; no build
  blocker remained after removing the illegal `FPROTECT_BLOCK_SIZE` assignment.

## Output acceptance gates

1. **Loader fits:** `mcuboot/zephyr/zephyr.bin` must be at most `0x14000`
   (81,920 bytes), and the loader HEX must contain no data at or above
   `0x14000`. **Met:** 53,672 B, hex max `0xd1a7`.
2. **Loader is raw at zero:** MCUboot's first two words are a valid initial SP
   in app-core SRAM (`0x20000000–0x2007FFFF`) and an odd Thumb reset vector
   whose cleared address lies inside `[0, 0x14000)`. It must not begin with
   MCUboot image magic `0x96F3B83D`. **Met:** `0x20007288`, `0x3529` →
   `0x3528`.
3. **App uses the stock offset:** signed app begins with MCUboot magic
   `0x96F3B83D`, `ih_hdr_size == 0x200`, initial vectors at signed-image offset
   `0x200`, and a Thumb reset address in the selected primary slot. Thus the
   flash vector table begins at `0x14200` when the slot begins at `0x14000`.
   **Met:** magic `0x96f3b83d`, `hdr_size 0x200`, vectors at `0x14200`,
   reset target `0x14e48`.
4. **Signatures/key match:** imgtool verification passes with the public key
   derived from `custom-app-ec256.pem`; MCUboot's generated `autogen-pubkey.c`
   must embed that same public key. Preserve the ELF, map, `.config`,
   `zephyr.dts`, signed image, and SHA-256 hashes with the build record. **Met.**
5. **Map/update compatibility:** generated app and loader devicetrees expose
   the intended primary region and no internal secondary/scratch; resolved
   Kconfig shows ECDSA-P256, slot-0 validation, single-slot mode, and serial
   recovery. Verify any future NAND/FTL secondary and overwrite-only multi-slot
   configuration from the exact MCUboot source. **Met for v1 single-slot.**
6. **Protection policy:** confirm the resolved FPROTECT range is `0x0–0x13FFF`
   at 16 KiB granularity and the resulting app permissions match the chosen
   policy. Keep UICR changes out of the build. **Resolved from
   `boot_partition` size `0x14000`; hardware readback still pending.**

## Remaining blockers and next steps

- **No loader write primitive yet.** We have a valid owner-key loader and
  signed placeholder app, but no path to write `[0x0,0x14000)` on the unit.
  That persistence work is out of scope for this offline build; when it lands,
  program the loader at `0x0` and the signed app at `0x14000`, then verify
  readback and boot behavior.
- **NAND/FTL multi-slot overwrite-only is the remaining stock-parity piece.**
  Stock uses overwrite-only with an external NAND secondary (logical area 3)
  and a bootloader-visible SPI-NAND/FTL flash-area backend. The current loader
  is single-slot and has no NAND/FTL driver, no `slot1_partition`, and no
  secondary update path. To support stock-style staged NAND updates, add the
  FTL adapter and a correct slot1 NAND descriptor, switch to
  `SB_CONFIG_MCUBOOT_MODE_OVERWRITE_ONLY`, and verify `boot_slots_compatible()`
  and erase/write geometry. This is optional for the first boot milestone.
- **`MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD` symbol is gated in single-slot NCS
  3.4 on nRF5340** (requires `BOOT_IMAGE_ACCESS_HOOK_NRF5340`,
  `FLASH_SIMULATOR`, and a `zephyr,sim-flash` node). v1 leaves it unset and
  relies on default serial recovery writing image 0 to `slot0_partition`. If
  the stock direct-upload image-number semantics are needed, either port the
  RePendant hook/simulator path or implement the NAND multi-slot path.
- **NCS 3.4 is not a build blocker, but is not stock-source parity.** The stock
  device reports Zephyr 3.5.99 and private-looking NCS revision `3758bcbfa5cd`;
  a matching older source tree may still be needed to reproduce stock serial
  behavior or diagnose size/driver differences. The installed v3.4 tree uses
  Zephyr 4.4 / MCUboot 2.3.0-dev.
- **80 KiB remains a hard limit.** v1 leaves 28,248 B headroom. Adding NAND/FTL
  code and multi-slot logic must be measured against `0x14000`; reduce
  bootloader features rather than moving the app start.
- **The stock SPKI does not carry over.** The vendor ECDSA-P256 SPKI begins at
  stock loader address `0x1125F` (hash
  `95126e317331ae1921dbcb4338a4821d92e2d0bf9a1503c5dd524e2c222b4634`).
  Replacing the complete loader region replaces that trust anchor. This build
  embeds the fresh custom key above; no binary patch of vendor SPKI is needed.
- **Key permanence:** backup `custom-app-ec256.pem` (or regenerate a final
  permanent key before any install) and keep it out of Git. Losing it means
  future app updates need SWD again.

## Reference notes

- [firmware-build.md](firmware-build.md): tested NCS v3.4 RePendant build,
  outputs, key handling, and incompatibility with the stock `0x14000` layout.
- [astra-firmware-plan.md](astra-firmware-plan.md): stock area table and
  proposed `0x14000` app offset; its reduced primary/NVS proposal needs
  revalidation before use.
- [mcuboot-stock-fingerprint.md](../../reference/mcuboot-stock-fingerprint.md): stock
  overwrite-only update backend, direct serial upload, ECDSA-P256, and
  limitations of the RePendant MCUboot ELF as stock configuration evidence.
- `refs/axAilotl__limitless-pendant-firmware/bootloader/ours/README.md`: owner
  key-loader experience, size reference, and its single-slot rev2 caveats.
