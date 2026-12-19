# Limitless Pendant — firmware reverse-engineering & replacement path

Target: Limitless Pendant, Nordic **nRF5340 QKAA** (aQFN94, dual Cortex-M33: app 128 MHz + net 64 MHz), Zephyr 3.5.99 / nRF Connect SDK, MCUboot, fw 1.1.5 build \`0e21a768aec0\`. USB CDC-ACM Zephyr shell at \`/dev/cu.usbmodem101\` (USB \`2fe3:0110\`).

Sources (all under \`/Users/zeus/hub/pendant/refs/\`):
- \`axAilotl__limitless-pendant-firmware/\` — the authoritative RE archive (device dumps, net/bootloader binaries, SWD + USB recovery proofs). **Trust this over limitless-libre.**
- \`shade-familiar__limitless-libre/\` — aspirational clean-room project, early, pin map + partition table are *guesses*.
- \`afalagangilpatrick-oss__omi-pendant-custom-firmware/omi/firmware/\` — Omi CV1 (a *different* XIAO-nRF5340 board); useful as a Zephyr/MCUboot build reference only.
- \`BasedHardware__omi/omi/firmware/\` — upstream Omi.

> WARNING: pin maps and the 64KB/256KB/256KB partition table in **limitless-libre/docs** are extrapolated from Omi and are **not confirmed** on Limitless hardware. The *real* layout, below, comes from axAilotl device dumps.

---

## 1. Flash / partition map

### 1a. App-core internal flash (1 MB @ \`0x00000000\`) — CONFIRMED by device readback
| Region | Offset | Size | Notes |
|---|---|---|---|
| **MCUboot (app-core bootloader)** | \`0x00000000\` | \`0x14000\` (80 KB) | loader code ends ~\`0x11E54\` (1.0.1-era) / \`0x11EB4\` (1.1.5-era). SPKI (trust root) at \`0x1125F\` (1.0.1-era) or \`0x112BF\` (1.1.5-era). |
| **App slot 0 (primary, single slot)** | \`0x00014000\` | \`0xEC000\` (944 KB) | runs to end of internal flash (\`0x00100000\`). Full slot dump = 966,656 B. 1.1.5 signed image occupies \`0x14000..0x93D43\` (523,587 B); rest is stale/erased. |

There is **no secondary app slot in internal flash.** The MCUboot config is effectively single-slot-in-internal; the secondary/staging area lives on NAND (see 1c). Image header: magic \`0x96F3B83D\`@0, hdr_size 512 (\`0x200\`), then vector table. Confirmed on \`usb-shell-dumps/pendant-1.1.0-slot0-internal.bin\` (img_size \`0x000E0EC8\`=921,288, ver 1.1).

### 1b. Network-core internal flash (256 KB @ \`0x01000000\`) — CONFIRMED (extracted from vendor \`merged_domains.hex\`)
| Region | Offset | Size |
|---|---|---|
| **B0N** (net-core bootloader) | \`0x01000000\` | \`0x55E0\` (21,984 B) |
| *(gap, not in build)* | \`0x010055E0\` | — |
| **provision** (version + \`sha256(pubkey)\`) | \`0x010085A8\` | \`0x208\` (520 B) |
| **net app** (BT controller / HCI) | \`0x01008800\` | \`0x29B04\` (170,756 B) |

\`0x01008800\` = \`PM_CPUNET_B0N_CONTAINER_SIZE\`. B0N + net-app payload are **byte-identical across 1.0.1 / 1.1.5 / 1.1.20** — net firmware has never changed. \`net-b0n-3686abd4.bin\` SHA256 \`3686abd4…\`; net app payload \`sha256(app[0:0x29a54]) = 0d00cb8e…\` for every build.

### 1c. External SPI NAND (4× chips, via Zephyr FTL) — CONFIRMED by shell
- Geometry (FTL): 2048 blocks, 4096 B/page, 64 pages/block; journal ~502 MB, map cap ~400 MB, ~**380 MB usable**.
- Devices: \`spi@a000\`, \`nand_flash@0\`. Device reports 4 SPI-NAND chips: **chips 01 + 03 report Err -3 at boot, 02 + 04 good** (two of four NAND dies failing/unreadable).
- NAND holds: **app secondary slot** (USB recovery \`image 2\`), **net secondary slot** (\`image 4\`), and settings/NVS storage. "net_secondary version \`88.89.8195…\`" is an *uninitialized SRAM read* (FTL area unmapped, reads erased) — not real.

### 1d. nRF5340 fixed regions
ROM 1 MB @ \`0x00000000\`; SRAM 512 KB @ \`0x20000000\`; FICR \`0x00FF0000\`; **UICR \`0x00FF8000\`** (APPROTECT \`0xFF8000\`, SECUREAPPROTECT \`0xFF801C\`). PCD SRAM handshake area at \`0x20000000\` (magic \`0xB5B4B3B6\` COPY / \`0x25BAFC15\` FAIL).

---

## 2. MCUboot config, signing keys, OTA

### 2a. Keys / trust root (single key slot in app-core bootloader)
| Channel | SPKI SHA-256 (keyhash TLV \`0x01\`) |
|---|---|
| **production/release** | \`95126e317331ae1921dbcb4338a4821d92e2d0bf9a1503c5dd524e2c222b4634\` |
| **development** | \`60ae7f65f255d3f90d7145fabb0bf84c00e4c351226f561478759f3d6e215e0c\` |

SPKI is a DER \`SubjectPublicKeyInfo\` for **ECDSA P-256** (\`id-ecPublicKey\` + \`prime256v1\`, \`xxd\` of bootloader @\`0x1125F\` = \`30 59 30 13 06 07 2a8648ce3d0201 06 08 2a8648ce3d030107 03 42 00 04 …\`). Image signature = ECDSA P-256 (TLV \`0x22\`, DER, 71 B) over the image, keyhash in TLV \`0x01\`, SHA-256 in TLV \`0x10\`. Release and dev units carry **different bootloaders** (dev embeds the dev key).

### 2b. Is the vendor key enforced? **YES on the app core.**
The app-core MCUboot verifies the ECDSA-P256 signature against the embedded SPKI before boot. No private key exists on any device (public only). You **cannot** boot an unsigned/our-signed app while the stock bootloader is present. No rollback counter in any stock image, so **downgrades to any vendor-signed release are allowed**.

### 2c. Can we OTA unsigned? **App core: NO. Net core: effectively YES.**
- **App:** uploads over USB recovery (image 0/1/2) are a raw byte copy with *no* crypto at upload time, but MCUboot re-verifies the signature at next boot. Only vendor-signed apps boot. (\`candidate_serial_image_upload\` @\`0x3bcc\` = stock \`img_mgmt_upload\` with \`MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD\`, no validate hook.)
- **Net core: UNSIGNED CODE RUNS.** The B0N (\`SB_VALIDATE_FW_HASH\`, NCS default for \`SOC_NRF5340_CPUNET\`) validates only a **SHA-256 hash stored inside the image it is flashing** — no P-256 code exists in the B0N at all (confirmed: SHA-256 IV present, P-256 b/Gx/Gy absent; single crypto routine @\`0x1040ae\`). Proven on a sealed retail unit: a net image with bumped version + recomputed hash but a **stale/invalid signature booted normally** (BT HCI 5.4 banner). The path: USB recovery \`image 3\` → RAM flash-sim staging → \`boot_serial_uploaded_hook\` → \`network_core_update\` → \`pcd_network_core_update\` → net flash \`0x01008800\`, gated only by \`img_index==3\`, MCUboot magic, and reset-vector > \`0x01000000\`. **This is the one place arbitrary code runs on a stock, sealed unit with no SWD and no key.**

### 2d. How axAilotl replaced the bootloader (to run their own app)
Vendor bootloader can't be OTA'd (flashed at manufacture, never updated in field). To run own-key apps they **replace the app-core bootloader over SWD**:
- **SWD pads:** on the AD-Board V3.2, silkscreen \`SWO\` / \`GND\` / \`BUTTON\` pad cluster (the "SWD debug surface"), plus gold test-pad grid. DPIDR verified with MCU-Link at **1.8 V VTref** (2026-11-13). Probe: CMSIS-DAP, SWD, adapter speed 125, expected DAP id \`0x2ba01477\`.
- **APPROTECT state:** stock units ship with **APPROTECT armed at runtime** (UICR words read \`0x50FA50FA\` = *un*locked value in the m115 dump, but the chip arms protection — see note). CTRL-AP **AP2** (IDR \`0x12880000\`) **ERASEALL** wipes the app core and opens a debug window until next reset / session detach. Procedure (\`swd/\`):
  1. CTRL-AP AP2 ERASEALL (\`nrferaseall.tcl\`), examine core — do NOT reset (erased UICR re-arms protect on reset; keep window open whole session).
  2. Write \`0x50FA50FA\` to UICR APPROTECT (\`0xFF8000\`) and SECUREAPPROTECT (\`0xFF801C\`) via raw NVMC so debug survives reset.
  3. Program loader @\`0x0\` + app @\`0x14000\`, word-at-a-time via NVMC (\`CONFIG\`=\`0x50039504\`=1, poll READYNEXT \`0x50039408\` bit0, \`mww\`).
  4. Read back both regions; reset into new fw only if every word matches.
- Their loaders (\`bootloader/ours/\`): **rev2** = upstream MCUboot, single app slot \`0x14000/0xEC000\`, ECDSA-P256, CDC-ACM serial recovery, VID/PID \`2FE3:0110\`, leaves loader+app regions **shell-writable** (SPU FLASHREGION[0]=\`0x17\` unlocked). **rev3** = vendor 1.1.5 release loader with their pubkey swapped in at \`0x112BF\` (exactly 64 bytes differ), keeps stock lockdown (\`0x115\`) + PCD + button path. Key: \`cissa-pendant-ec256-pub.pem\` (private half unpublished). After SWD install, everything is USB; under rev2 even the loader is rewritable from the stock shell (NVMC via \`devmem\`, paced ~15 words/s).
- Also referenced working CFW: **COREkunas/RePendant** (first flash via SWD).

---

## 3. USB shell capabilities (read-only safe set)

Two USB personalities:
- **App shell** \`2fe3:0110\` (normal) — Zephyr shell, CDC-ACM. **NOT an SMP transport** (mcumgr frames get no reply here).
- **MCUboot serial recovery** \`2fe3:0100\` (red LED; hold side button while plugging USB) — SMP/mcumgr transport.

Stock app shell cmds: \`battery button config crypto date dev device devmem flash ftl imu kernel mcuboot mcuboot_info settings storage time\`.

**Read-only reads that are SAFE** (from \`tools/census.txt\`, driven by \`tools/pendant_ro_session.py\`, which denylists write-\`devmem\`/erase/upload/reset):
- \`mcuboot_info stored_images_info\` — app version + slots.
- \`kernel version\`, \`device list\`, \`device get battery|nand|storage\`, \`storage status\`, \`flash status\`, \`flash bad_blocks\`, \`ftl status\`.
- **\`devmem <addr> 32\`** = 32-bit read of any address. Memory-dump method: word-read the app slot \`0x14000+\` (this is how the whole 1.1.5 image and the 1.1.0 slot were dumped). Also read:
  - \`0x1125F\` / \`0x112BF\` — which bootloader build (SPKI location → batch).
  - \`0x50006500/04/40/44/48/4C/08\` — CTRL-AP / debug-protection lock states.
  - \`0x50003600..0x50003614\`, \`0x50003440\` — SPU FLASHREGION permissions/locks.
  - \`0xFF8000 / 0xFF8004 / 0xFF801C\` — UICR APPROTECT / SECUREAPPROTECT.
  - \`0x95000..0xD8000\` — stale bytes past image end (can hold unarchived older fw versions; this is how a 1.0.1 tail was recovered after 1.1.5 overwrote only the sectors it needed).
- **\`devmem\` WRITE form** (\`devmem <addr> 32 <val>\`) exists and drives NVMC directly — on a stock unit flash regions are SPU-locked so it can't rewrite the loader/app, but under the rev2 own-loader it can program/erase flash page-by-page. **Do not write from the shell on a stock unit without understanding SPU lock state.**

To dump flash safely right now (device owned by another session — do not run): \`python3 tools/pendant_ro_session.py /dev/cu.usbmodem101 tools/census.txt\`.

---

## 4. Hardware pin map

**Confirmed silicon (PCB photos, unit F939):** nRF5340 QKAA (N5340 QKAA lot 2425BM), **nRF7002 Wi-Fi companion (marking "N7002 QFAAB0")** — Wi-Fi chip now CONFIRMED present, not assumed. 40.000 MHz crystal, USB-C (gasket collar) with \`DM\`/\`DP\`/\`GND\`/\`USB5V1\` test points, \`SWO\`/\`GND\`/\`BUTTON\` SWD pads on AD-Board V3.2. Board revs seen: Main Board V3.2 (24-0827) and V3.7 (24-0927), label \`C1-X0525 / MainV1.0.1 / 1FD5C3\`.

**Confirmed peripherals (Zephyr shell):** \`flash-controller@39000\`, \`spi@a000\` (NAND), \`i2c@9000\`, \`bq27427@55\` (fuel gauge), \`lsm6dsm@6a\` (IMU), \`pwm@21000\`, \`gpio@842500\` (P0), \`gpio@842800\` (P1), \`crypto@50844000\`, \`cdc_acm_uart0\`, \`mbox@2a000\`, \`ipc0\`, \`watchdog@18000\`.

**Pin assignments (from limitless-libre, Omi-derived — HIGH confidence for shared peripherals, UNVERIFIED on this unit; verify via GPIO before driving outputs):**
| Function | Pins |
|---|---|
| I2C sensors | SDA=P1.15, SCL=P1.14; IMU IRQ=P1.13 |
| PDM mic | CLK=P1.01, DIN=P1.00, EN=P1.04, THSEL=P1.05, WAKE=P1.02 |
| SPI NAND | SCK=P1.07, MOSI=P1.09, MISO=P1.08, CS=TBD |
| RGB LED (PWM0) | R=P0.22(ch2), G=P0.21(ch1), B=P0.20(ch0) |
| Button | P0.26 (pull-up, active-low) |
| Power/charge | PWR=P0.05, BatADC=P0.06, Charge=P0.07 |
| Haptic motor | P0.25 |
| IMU enable | P1.12 |
| nRF7002 Wi-Fi (QSPI, standard Nordic layout — low confidence) | SCK=P0.17, IO0-3=P0.13/14/15/16, CSN=P0.18 |

(Omi uses QSPI NOR + LSM6DS3TR-C; Limitless differs: SPI NAND ×4 + LSM6DSM + beamforming mics + 230 mAh cell.)

---

## 5. How far limitless-libre gets
**Essentially nowhere yet.** It is a planning repo: README, a 16-week plan, a hardware map, an empty \`boards/\` and \`firmware/\` (no code, no \`.dts\`, no board def). Pin map and partition table are Omi extrapolations; the partition table it publishes (64K MCUboot / 256K slot0 @0x10000 / 256K slot1 / storage) is **wrong** for this device (real layout in §1). Its "safe mcumgr secondary-slot" flashing advice does not match the hardware (single internal slot; secondary is NAND). Use axAilotl's archive for ground truth; use limitless-libre only for the Omi pin hypotheses.

---

## 6. Concrete path to run OUR OWN Zephyr firmware

### Prereqs (build)
nRF Connect SDK — axAilotl's own-loader was built on the **vendor's tree revision (NCS \`3758bcbfa5cd\`, Zephyr 3.5, SDK 0.16.4, CMake 3.31.x — CMake 4.x fails)**. limitless-libre targets NCS 2.9.0. Board base \`nrf5340dk_nrf5340_cpuapp\`; create a \`limitless_pendant\` board def using §4 pins and the §1 partition layout (single app slot \`0x14000/0xEC000\`, no internal secondary). Generate your own EC-P256 key (\`imgtool keygen -t ecdsa-p256\`).

### Path A — WITH SWD probe (full control, required to replace bootloader)
1. Attach CMSIS-DAP / MCU-Link to \`SWO\`/\`GND\`/\`BUTTON\` pads, **VTref = 1.8 V**, SWD. Confirm DPIDR / DAP id \`0x2ba01477\`.
2. Build own MCUboot (\`bootloader/ours/mcuboot-rev2.conf\` + \`nrf5340dk_nrf5340_cpuapp.overlay\`, point \`CONFIG_BOOT_SIGNATURE_KEY_FILE\` at *your* pubkey). Build app for the single-slot layout; \`imgtool sign --key your-key.pem\`.
3. In one OpenOCD session (don't reset mid-flow): CTRL-AP AP2 **ERASEALL** → write \`0x50FA50FA\` to UICR \`0xFF8000\` + \`0xFF801C\` → program loader @\`0x0\`, app @\`0x14000\` (NVMC word writes) → read back → reset only on full match. (\`swd/install-ours.tcl\`, \`mkwords.py\`, \`swd.cfg\`.)
4. After this, updates are USB: rev2 accepts serial-recovery uploads **and** is \`devmem\`-writable from the shell; net core via SWD (B0N \`0x01000000\`, provision \`0x010085A8\`, net app \`0x01008800\`) or, under rev3, via USB recovery image 3.

### Path B — WITHOUT SWD probe (no case opening, limited)
You **cannot** replace the app-core bootloader or run an unsigned *app* — the stock loader enforces the vendor P-256 key. What you CAN do over USB recovery (\`2fe3:0100\`) with only \`pyserial\`:
- Move the app to **any vendor-signed release** (image 0, in-place) — downgrade/upgrade freely (1.1.0↔1.1.20 proven, ~60–105 s).
- **Run arbitrary NET-CORE firmware** (image 3): the B0N checks only an in-image hash, so your own-built net image (recompute the \`0x29a54\` validation-info SHA-256; signature can be left stale) boots. This replaces the BT controller only; the app core still runs vendor-signed code. This is the only "our code on a stock sealed unit" route without SWD, and it is net-core-only.
- No BLE/USB path exists to the app-core loader region. So **full own-app replacement requires SWD at least once.** (RePendant confirms: first flash via SWD.)

### USB recovery mechanics (both paths' restore/update)
Enter: hold side button on plug-in until red LED, re-enumerates \`2fe3:0110\`→\`2fe3:0100\`. Framing: \`06 09 + base64(u16 len + SMP + CRC16-CCITT) + 0a\`, continuation \`04 14\`; **≤48 data bytes/frame** (≥128-char base64 frames silently dropped; buffer ~128 B). Data written in 4-byte units; continue from acknowledged \`off\`. Image targets: **0/1**=app primary in-place (966,656 B), **2**=app secondary (NAND), **3**=net via PCD, **4**=net secondary (NAND); loader region unreachable from recovery. Clients: \`net/upload-net.py\` (\`--state\` read-only probe, \`--image N --file …\`, \`--reset\`) or \`mcumgr\`.

Restore a bricked unit (vendor-signed, proven, no teardown):
\`\`\`
mcumgr --timeout 20 --tries 3 --conntype serial \
  --connstring 'dev=/dev/ttyACM0,baud=115200,mtu=512' \
  image upload -n 0 --maxwinsize 1 ota/limitless-pendant-1.1.20-production-release-e03aa55de923.img
mcumgr ... reset
\`\`\`

---

## 7. Risks

- **App-core bootloader replacement (SWD) is the high-risk step.** A bad loader write leaves the unit needing SWD to recover. ERASEALL first and keep the debug window open the whole session; UICR re-arms APPROTECT on reset, so an interrupted flow can relock you out. Attaching to a *running* (non-erased) target gave PPB write faults here — always ERASEALL first.
- **Net core is the dangerous OTA path.** PCD writes the net app **in place at \`0x01008800\`; no fallback copy.** A PCD error path (\`0x102680\`) writes \`PCD_CMD_MAGIC_FAIL\` and spins forever — \`image 3\` can then no longer reach the net core, and recovery needs SWD (destructive on this part). Only flash net images whose in-image hash matches; never a deliberately-wrong-hash image.
- **The PCD copy erases sector \`0x01008000\`, destroying the net provision** (\`0x010085A8\`). Harmless with the stock hash-only B0N, but a future ECDSA-validating B0N would need the provision restored by other means.
- **Two of four NAND dies (chips 01, 03) already fail at boot (Err -3).** Any firmware relying on full NAND capacity / FTL must handle this; the usable store is degraded on this specific unit.
- **Internal single-slot app layout** means there is no safe A/B app slot in internal flash — an interrupted app upload (image 0, in-place, page-erases as it goes) leaves no bootable app until re-uploaded via recovery. Lower brick risk than loader writes (recoverable over USB) but not zero.
- **Settings do not survive** app version changes in either direction (fall back to defaults; re-pair expected).
- Battery > 50% before any flash; the \`bq27427@55\` is readable via shell.

---

## 8. Safe-right-now checklist (device owned by another session — DO NOT run while they hold the port)
Read-only, no risk: \`mcuboot_info stored_images_info\`; \`device get battery|nand|storage\`; \`flash bad_blocks\`; \`ftl status\`; \`devmem\` reads of §3 addresses (UICR APPROTECT, SPU FLASHREGION, CTRL-AP, bootloader SPKI at \`0x1125F\`/\`0x112BF\`, app slot \`0x14000+\`). Nothing that writes \`devmem\`, erases, uploads, resets, or enters recovery mode. The \`tools/pendant_ro_session.py\` denylist enforces exactly this.
