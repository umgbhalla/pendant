# Brick-proof flashing + recovery runbook — OUR unit

> **Historical runbook (stock loader era).** Superseded by our own loader (`2FE3:0110`) and active runbook [REPRODUCE.md](../../../REPRODUCE.md). Do not execute stock-recovery/SWD steps as written.

Device **CEEC651DF709FDA6**, Limitless Pendant, nRF5340 (app + net core), stock
fw 1.1.5, MCUboot. Written 2026-12-17 on nemesis. This is the ordered, concrete
procedure for the **one unit we have**. Read \`docs/reference/our-unit-state.md\`,
\`docs/archive/exploit/prior-art-flashing.md\` and \`docs/reference/firmware-re.md\` first.

> **Nothing here has been run against the device.** Another process owns
> \`/dev/cu.usbmodem101\` and the BLE link. These are the exact, version-checked
> commands to run **later**, by hand, with a probe attached and the port free.
> Our single most important fact: **UICR.APPROTECT = SECUREAPPROTECT =
> 0x50FA50FA (debug OPEN)** — so we **read and preserve**, we never ERASEALL.

---

## 0. Tools (installed + version-checked locally, 2026-12-17)

| Tool | Version | Path | Talks to | Use |
|---|---|---|---|---|
| **pyocd** | 0.47.0 | \`~/.local/bin/pyocd\` | CMSIS-DAP (MCU-Link, Pi Pico/picoprobe) **and** J-Link | primary read/dump/program |
| Nordic DFP (CMSIS pack) | **8.44.1** | pyocd pack store | — | nRF5340 target support (same ver RePendant used) |
| **nrfutil** | 9.0.0 | \`~/.local/bin/nrfutil\` | **J-Link only** (SEGGER) | read/dump/program via J-Link; \`device\` cmd 9.0.0 |
| imgtool | (from MCUboot/NCS) | NCS tree | offline | verify image signatures |

Install (already done):
\`\`\`sh
uv tool install pyocd                       # -> pyocd 0.47.0
pyocd pack install nrf5340                  # -> target nrf5340_xxaa, DFP 8.44.1
# nrfutil: official arm64 binary + the device command plugin
curl -fsSL -o ~/.local/bin/nrfutil \
  https://files.nordicsemi.com/artifactory/swtools/external/nrfutil/executables/aarch64-apple-darwin/nrfutil
chmod +x ~/.local/bin/nrfutil
nrfutil install device                      # -> nrfutil-device 9.0.0
\`\`\`
Confirm pyocd sees the part: \`pyocd list --targets | grep nrf5340\` → \`nrf5340_xxaa\`.

> **nrfjprog** (legacy nRF Command Line Tools) is **not** installed and is
> deprecated in favour of \`nrfutil device\`. If you insist on it, it needs the
> SEGGER J-Link pack + the old nRFCLT; its equivalents are shown in §3 as
> comments. On a CMSIS-DAP probe (MCU-Link / Pi Pico) neither nrfjprog nor
> nrfutil works — **use pyocd**.

---

## 1. Probe + wiring (verified by RePendant on this hardware)

Probe: **NXP MCU-Link in CMSIS-DAP mode** (target J6, 10-pin 1.27 mm), or any
CMSIS-DAP/J-Link that honours a **1.8 V** target reference (a ~\$4 Pi Pico with
picoprobe works if level-correct). The pendant SWD rail is **1.8 V — never feed
3.3 V**.

| Pendant pad | Probe 10-pin | Note |
|---|---|---|
| GND | 3 (GND) | direct |
| 1.8 V | 1 (Vref) | **reference only**, never a supply |
| SWDIO | 2 (SWDIO) | through 1 kΩ |
| SWCLK | 4 (SWCLK) | through 1 kΩ |
| RESET | 10 (nRESET) | **left disconnected** in the verified setup |

Power order: power the **probe over USB first**, then the pendant from its own
battery (an unpowered probe can be back-powered). Measure **Vref≈1.8 V**; if it is
3.3 V, unstable, or collapses — **stop**. Start SWD at **125 kHz**.

Pre-flight checklist (all must be true before any SWD write):
- [ ] Battery > 50 % (read \`battery info\` on the USB shell beforehand; a
      brown-out mid-write is a top brick cause).
- [ ] USB serial owner closed; nothing else holds \`/dev/cu.usbmodem101\`.
- [ ] A full backup exists and is hash-verified (§2) — **the only safety net**.
- [ ] You can finish the whole SWD session without resetting the target
      mid-flow (see §3 note).

---

## 2. FULL BACKUP over SWD — BEFORE any write

Dump everything readable, both cores, to \`dumps/\` (gitignored), then verify.
**Do this first, every time. There is no stock-firmware restore image anywhere
(see §5); this backup is the entire recovery story.**

\`\`\`sh
cd /Users/zeus/hub/pendant
mkdir -p dumps/swd-backup && cd dumps/swd-backup
P="pyocd commander -t nrf5340_xxaa -f 125000"   # 125 kHz, our unit
\`\`\`

### 2a. Application core (CMSIS-DAP or J-Link) — pyocd
\`\`\`sh
# app-core internal flash, full 1 MB  (0x00000000..0x00100000)
$P -c "savemem 0x00000000 0x100000 appcore_flash_1M.bin"
# UICR  (holds APPROTECT/SECUREAPPROTECT = 0x50FA50FA) — 4 KB page
$P -c "savemem 0x00FF8000 0x1000 appcore_uicr.bin"
# FICR  (read-only factory info incl. DEVICEID = CEEC651DF709FDA6) — 4 KB
$P -c "savemem 0x00FF0000 0x1000 appcore_ficr.bin"
\`\`\`

### 2b. Network core — nrfutil (J-Link) is the reliable path
\`\`\`sh
# net-core code (B0N 0x01000000, provision 0x010085A8, net app 0x01008800)
nrfutil device dump-to-file netcore_code.hex   --code --core network
nrfutil device dump-to-file netcore_uicr.hex   --uicr --core network
nrfutil device dump-to-file netcore_ficr.hex   --ficr --core network
# app-core equivalents via J-Link (cross-check against 2a):
nrfutil device dump-to-file appcore_code.hex   --code --core application
nrfutil device dump-to-file appcore_uicr.hex2  --uicr --core application
\`\`\`
pyocd net-core alternative (CMSIS-DAP), **with caveat**: select the net core and
read its 256 KB space. RePendant hit a *zero-sector-size* bug reading the net
core with stock pyOCD + DFP 8.44.1, so prefer nrfutil/J-Link here and treat a
pyocd net dump as a cross-check only:
\`\`\`sh
$P -c "core 1" -c "savemem 0x01000000 0x40000 netcore_flash_256k.bin"   # verify sanity!
\`\`\`

### 2c. Verify the backup (sizes + hashes) — do NOT proceed if this fails
\`\`\`sh
ls -l appcore_flash_1M.bin        # expect exactly 1048576 bytes
ls -l appcore_uicr.bin appcore_ficr.bin   # 4096 each
shasum -a 256 *.bin *.hex | tee BACKUP.sha256
# sanity-check the vectors you already know from the on-device read:
xxd -l 16 appcore_flash_1M.bin
#   expect: 60f8 0420 (SP=0x2004F860)  d547 0000 (reset=0x000047D5)  for stock 1.1.5
xxd -s 0x14000 -l 4 appcore_flash_1M.bin   # expect 3db8 f396 -> MCUboot magic 0x96F3B83D
# UICR words:
xxd -s 0x0 -l 4  appcore_uicr.bin          # APPROTECT       = fa50 fa50 (0x50FA50FA)
xxd -s 0x1C -l 4 appcore_uicr.bin          # SECUREAPPROTECT = fa50 fa50 (0x50FA50FA)
\`\`\`
Keep this backup **private** (never push; \`dumps/\` is gitignored). Optionally
load it into the simulator (\`sim/pendant-boot-sanity.resc\`, point \`$boot\` at
\`appcore_flash_1M.bin\`) to confirm it is a coherent, bootable image.

---

## 3. Confirm debug access WITHOUT erasing (APPROTECT is open)

Because APPROTECT is already 0x50FA50FA, a probe attaches and reads/programs
directly — **we never run CTRL-AP ERASEALL** (that would wipe flash/RAM/UICR and
destroy the data we are preserving). Confirm the open debug port by reading the
**DP IDR**, expected **0x6BA02477** at 125 kHz:

\`\`\`sh
# pyocd: read DP register 0 (DPIDR)
pyocd commander -t nrf5340_xxaa -f 125000 -c "readdp 0"
#   expect: 0x6ba02477      (nRF5340 debug port)
# and confirm protection is OPEN on both cores (must say 'None' = fully open):
nrfutil device protection-get --core application     # -> Protection: None
nrfutil device protection-get --core network         # -> Protection: None
nrfutil device core-info                             # cross-check memory map
\`\`\`
OpenOCD cross-check (if you use the axAilotl scripts; OpenOCD not installed here):
\`swd newdap ... -expected-id 0x6BA02477\` (their \`swd.cfg\` listed the generic
\`0x2ba01477\`; **our unit returns 0x6BA02477** — use that).

If \`readdp 0\` returns 0x0 or 0xFFFFFFFF, or protection is not \`None\`: **stop**,
re-check wiring/Vref/speed. Do **not** "fix" it with a recover/ERASEALL — on this
unit that would be destructive and pointless (debug is already open).

> **One-session rule still applies for the write phase (§4):** do not reset the
> target between programming the net core and the app core; program, read back,
> and only reset into new firmware once every region verifies.

---

## 4. Flash own-key MCUboot + app (RePendant sequence: NET first, then APP)

Prereqs: built per \`refs/COREkunas__RePendant/docs/BUILDING.md\` (NCS v3.4.0, your
own EC-P256 app + network keys), and **sanity-checked in the simulator + \`imgtool
verify\`** (\`docs/reference/simulation.md\` §3.3). Artifacts of interest:

| File (under BUILD_DIR) | Goes to |
|---|---|
| \`b0n_provision_merged.hex\` | net-core B0N + provision (0x01000000 / 0x010085A8) |
| \`signed_by_b0_hci_ipc.hex\` | signed net app (0x01008800) |
| \`mcuboot/zephyr/zephyr.hex\` | app-core bootloader (0x0) |
| \`usb_firmware/zephyr/zephyr.signed.hex\` | signed app (0x14000) |

RePendant note: a single "flash this combined HEX" step is **not** a qualified
recipe; program the domains separately, net first, no reset between stages.

> **DANGER — nrfutil erase default:** `nrfutil device program` defaults to
> `chip_erase_mode=ERASE_ALL`, which **erases the core's UICR and flash**. On our
> unit that would wipe UICR.APPROTECT/SECUREAPPROTECT (0x50FA50FA → 0xFFFFFFFF),
> re-arming debug protection on the next reset and destroying the open-debug
> state we depend on — and on the net core it erases the provision. **Always**
> pass `--options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE` (or
> `ERASE_NONE`) so UICR is left intact. Never use ERASE_ALL / ERASE_CTRL_AP on
> this unit. (pyocd `load` only erases the sectors it writes, so it does not have
> this footgun — another reason pyocd is primary for the app core.)

### 4a. Network core first (J-Link / nrfutil — the net path is the dangerous one)
\`\`\`sh
# program net B0N + provision + signed radio, no verify-by-reset yet
nrfutil device program --firmware b0n_provision_merged.hex --core network   --options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ
nrfutil device program --firmware signed_by_b0_hci_ipc.hex --core network   --options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ
\`\`\`
(pyocd/CMSIS-DAP equivalent — use only if net readback is trustworthy on your
setup, see §2b caveat: \`pyocd load --format hex -t nrf5340_xxaa -f 125000 b0n_provision_merged.hex\`.)

### 4b. Application core (loader, then signed app)
\`\`\`sh
# loader at 0x0
pyocd load --format hex -t nrf5340_xxaa -f 125000 --no-reset mcuboot/zephyr/zephyr.hex
# signed app at 0x14000
pyocd load --format hex -t nrf5340_xxaa -f 125000 --no-reset usb_firmware/zephyr/zephyr.signed.hex
#   (nrfutil/J-Link alt: nrfutil device program --firmware <hex> --core application #      --options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ)
\`\`\`
Our unit's UICR already reads 0x50FA50FA, so — unlike the axAilotl ERASEALL flow —
you do **not** need to rewrite APPROTECT. Leave UICR alone.

### 4c. Read back, compare, THEN reset
\`\`\`sh
# read back the regions you wrote and diff against the signed hex/bin
pyocd commander -t nrf5340_xxaa -f 125000 -c "savemem 0x0 0x14000 rb_loader.bin"
pyocd commander -t nrf5340_xxaa -f 125000 -c "savemem 0x14000 0xEC000 rb_app.bin"
#   compare rb_* to your build artifacts (cmp / sha256). Only if every region
#   matches:
pyocd reset -t nrf5340_xxaa
\`\`\`
After reset, confirm the unit enumerates (new USB app shell / MCUboot recovery)
**before** removing SWD. Power down, then remove the SWD wires.

---

## 5. RECOVERY

### 5a. A write failed or was interrupted mid-way
- **Do not reset or unplug.** Keep the SWD session attached. APPROTECT is open, so
  you still have full debug access — re-read the region, re-program it, re-verify.
- If the **app core** is half-written: it is recoverable. Re-flash the loader+app
  over SWD, or (if a working loader is present) over USB serial recovery (§5b).
  The internal app slot is single-bank, in-place — an interrupted app write
  leaves no bootable app until re-uploaded, but it is **not** a hard brick.
- If the **net core** is half-written: this is the dangerous one. PCD writes the
  net app **in place at 0x01008800 with no fallback**, and a bad PCD path can
  latch \`PCD_CMD_MAGIC_FAIL\` so \`image 3\` can no longer reach the net core —
  recovery then needs SWD (destructive on that part). Re-drive the net program
  over SWD from the attached session. **Never** flash a net image whose in-image
  SHA-256 does not match its payload.

### 5b. Unauthenticated serial recovery (no probe) — the USB lifeline
The stock app-core MCUboot has a serial-recovery mode that needs **no signature at
upload time** and **no probe**:
- Enter it: hold the side button while plugging USB until the **red LED**; the
  device re-enumerates from \`2fe3:0110\` → **USB \`2fe3:0100\`** (an SMP/mcumgr
  transport; the normal app shell is NOT SMP).
- Upload with \`mcumgr\` / the SMP uploader. Frame limit is small (≤48 data
  bytes/frame; ~40-byte chunks; a ~127-char base64 frame is the ceiling, larger
  frames are silently dropped). Image targets: **0/1** app primary in-place,
  **2** app secondary (NAND), **3** net via PCD, **4** net secondary.
\`\`\`sh
mcumgr --conntype serial --connstring 'dev=/dev/cu.usbmodem101,baud=115200,mtu=512' \
       --timeout 20 --tries 3 \
       image upload -n 0 --maxwinsize 1  <a-VENDOR-SIGNED-or-your-loader-trusted .img>
mcumgr ... reset
\`\`\`
What serial recovery **can** do: move the app to any **vendor-signed** release
(downgrade/upgrade, in place, ~1–2 min), or push **net-core** code (hash-only).
What it **cannot** do: install an arbitrary own-signed **app** (the stock loader
re-verifies the vendor P-256 key at boot) or reach the loader region. So serial
recovery saves you only if a **trusted loader is still present** — which is why
the app-core loader write (§4b) is the point of no USB return.

### 5c. Full stock restore is UNPROVEN
Nobody has a complete, verified return-to-stock. The community factory backup has
an app image but **not the original network-core firmware**, and no one has
round-tripped a sealed unit back to stock. Therefore:
- The **§2 backup is the only guaranteed recovery** for this unit. Treat it as
  sacred: verified hashes, kept private, and ideally confirmed loadable in the sim.
- Keep an SWD route available at all times (don't close the debug window you rely
  on). With APPROTECT open + a full backup, re-writing the app core back to the
  backed-up bytes is straightforward; the **net core is the only genuinely risky
  region** because its original bytes live nowhere but your §2 dump.

---

## 6. Go / No-Go gates and the one brick cause to avoid

**No-Go (do not write) unless ALL are true:**
1. \`readdp 0\` = **0x6BA02477** and \`protection-get\` = **None** on both cores.
2. \`dumps/swd-backup/\` complete: app flash = 1048576 B, UICR/FICR 4096 B each,
   net code dumped, \`BACKUP.sha256\` written, vectors/magic spot-checked (§2c).
3. Battery > 50 %, Vref steady at 1.8 V, 125 kHz link stable.
4. Image passed the sim boot sanity (\`docs/reference/simulation.md\` §3.3) **and**
   \`imgtool verify\` against your own key.
5. You can complete the whole net→app write in one SWD session without an
   intervening reset.

**The single most likely brick cause: a failed or interrupted NET-CORE write.**
It is in-place at 0x01008800 with **no fallback copy**, PCD can latch
\`PCD_CMD_MAGIC_FAIL\`, and its original firmware is preserved **only** in your §2
backup. Mitigate: battery up, stable link, only flash net images whose in-image
SHA-256 matches, keep the SWD session attached through the whole net stage, read
back and compare before reset. If you must choose, do the **app core** work first
to gain confidence on this hardware, and treat the net core as the final,
highest-care step.

(Secondary brick cause: brown-out mid-write — hence the >50 % battery gate.)

---

## 7. One-page command recap

\`\`\`sh
P="pyocd commander -t nrf5340_xxaa -f 125000"
# confirm open debug (no erase):
$P -c "readdp 0"                 # 0x6ba02477
nrfutil device protection-get --core application   # None
# BACKUP FIRST:
$P -c "savemem 0x00000000 0x100000 appcore_flash_1M.bin"
$P -c "savemem 0x00FF8000 0x1000  appcore_uicr.bin"
$P -c "savemem 0x00FF0000 0x1000  appcore_ficr.bin"
nrfutil device dump-to-file netcore_code.hex --code --core network
shasum -a 256 * | tee BACKUP.sha256
# FLASH (net first, then app), read back, reset only on full match:
nrfutil device program --firmware b0n_provision_merged.hex --core network --options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ
nrfutil device program --firmware signed_by_b0_hci_ipc.hex --core network --options chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ
pyocd load --format hex -t nrf5340_xxaa -f 125000 --no-reset mcuboot/zephyr/zephyr.hex
pyocd load --format hex -t nrf5340_xxaa -f 125000 --no-reset usb_firmware/zephyr/zephyr.signed.hex
$P -c "savemem 0x0 0x14000 rb_loader.bin" -c "savemem 0x14000 0xEC000 rb_app.bin"   # diff vs build
pyocd reset -t nrf5340_xxaa
\`\`\`
