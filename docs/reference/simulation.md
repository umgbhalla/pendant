# Chipset simulation (Renode) — validate firmware before we flash hardware

Written 2026-12-17 on nemesis (Apple M-series, arm64, macOS 27.2). Everything
here is **local**: no probe, no device, no cloud. The goal is to boot a firmware
image in an emulator and sanity-check it *before* risking the one unit we have.

> Device under test is simulated only. Do **not** point any of this at
> \`/dev/cu.usbmodem101\` or the BLE device — another process owns the hardware.

---

## 0. TL;DR — what the sim can and cannot do

Renode has **no built-in nRF5340 platform** (it ships only nRF52840). We hand-wrote
a minimal nRF5340 **application-core** platform (\`sim/nrf5340_cpuapp.repl\`) and
booted the **real stock app-core MCUboot** on it. That is enough to validate the
early boot path, and nothing more.

| Area | Sim can validate | Sim CANNOT validate (hardware / sacrificial only) |
|---|---|---|
| CPU | Cortex-M33 core executes real Thumb-2 code; reset handler runs | cycle-accurate timing, FPU/DSP corner cases |
| Boot | vector table (initial SP + reset PC), image load, that the reset handler runs without an immediate HardFault | the full MCUboot→app chain-load (stalls at unmodelled peripherals) |
| MCUboot image | header magic \`0x96F3B83D\`, header size, slot layout, signature **structure** (parse offline with \`imgtool\`) | on-device signature **verification** (no CRYPTOCELL-312 model) |
| UART | console TX via the EasyDMA UARTE (proven with Zephyr shell on nRF52840) | the pendant console is **USB CDC-ACM**, not UARTE — so no MCUboot banner here regardless |
| Memory map | flash @ 0x0 (1 MB), RAM @ 0x20000000 (512 KB), UICR/FICR tags | real NVMC program/erase semantics, SPU region locks |
| — not modelled at all — | | SPI-NAND ×4, Opus codec, BLE radio / net core, nRF7002 Wi-Fi, CryptoCell, regulators/oscillators, IPC/PCD, I²C sensors (BQ27427, LSM6DSM), PDM mic |

**Consequence:** the sim is a *boot/vector-table/image-parse* check, not a
functional pendant. Audio, NAND, radio, crypto and the net core must be tested on
hardware (carefully, with the SWD backup in hand — see \`docs/archive/history/flashing-runbook.md\`).
A full-system firmware stall in the sim at a regulator/oscillator busy-wait is
**expected** and is where sim validation ends.

---

## 1. Install Renode (one-time)

Renode is not in Homebrew. Use the official macOS **arm64** portable build.

\`\`\`sh
cd /tmp
curl -fSL -o renode.dmg \
  https://github.com/renode/renode/releases/download/v1.17.1/renode-1.17.1.osx-arm64-portable.dmg
# verify (the exact dmg we installed on 2026-12-17):
shasum -a 256 renode.dmg
#   4582bf2e2e7b9e413559dac9c87839cd4067c7da37890765011c692e44561e60  renode.dmg
hdiutil attach renode.dmg -nobrowse
cp -R "/Volumes/Renode_1.17.1/Renode.app" /Applications/Renode.app
hdiutil detach "/Volumes/Renode_1.17.1"
\`\`\`

It is fully self-contained (.NET 10 bundled, no mono/dotnet install needed).
Verify:

\`\`\`sh
/Applications/Renode.app/Contents/MacOS/renode --version
#   Renode v1.17.1  / build 1.17.1+20261123gite91f8232b / runtime .NET 10.0.14
\`\`\`

The repo ships a wrapper, **\`sim/renode\`**, so repo-relative \`@sim/...\` and
\`@refs/...\` paths work. Run it from the repo root.

### Headless invocation notes (macOS, no GUI)

* **Batch** (runs the script, prints to stdout, exits — scripts must end in \`quit\`):
  \`sim/renode --disable-xwt -P -1 <script>.resc\`
* **Interactive** (keep a monitor to type commands): delete the trailing \`quit\`,
  launch \`sim/renode --disable-xwt --port 1234 <script>.resc\`, then \`telnet localhost 1234\`.
  Only one Renode can hold port 1234 — if you get \`[AddressAlreadyInUse]\`/abort,
  \`pkill -f MacOS/renode\` first.
* Do **not** pass both \`--disable-xwt\` and \`--disable-gui\` (they are aliases;
  Renode prints usage and exits).

---

## 2. Prove the simulator works: nRF52840 Zephyr shell

Start with the easiest possible proof — Renode's bundled nRF52840 platform booting
a prebuilt Zephyr shell. \`sim/nrf52840-smoke.resc\`:

\`\`\`sh
sim/renode --disable-xwt --port 1234 sim/nrf52840-smoke.resc
# then: telnet localhost 1234   ->   type: start
\`\`\`

Verified result on this Mac (UART file backend captured):

\`\`\`
cpu: Setting initial values: PC = 0x5291, SP = 0x20002220
nrf52840: Machine started.
...
uart:~$          <- the Zephyr shell prompt, printed over the emulated UART
\`\`\`

That confirms: Renode runs here, boots a real Cortex-M Zephyr ELF, executes it,
and the EasyDMA UART model produces console output. (The ELF is a stock Antmicro
demo that Renode fetches and caches; for a fully offline run, download it once and
point \`$bin\` at the local copy.)

---

## 3. nRF5340 application core: boot OUR image

### 3.1 The platform — \`sim/nrf5340_cpuapp.repl\`

Hand-written (upstream Renode has nothing for nRF5340). Cortex-M33 + NVIC + 1 MB
flash @ 0x0 + 512 KB RAM @ 0x20000000 + UARTE0/1 (reusing the nRF52840 EasyDMA
model) + CLOCK, with the **secure 0x50000000** peripheral region matching our unit
(NVMC 0x50039000, GPIO 0x50842500/0x50842800, CRYPTOCELL 0x50844000). Everything
the SoC has but the sim does not emulate (NVMC, SPU, GPIO, CRYPTOCELL, SPI-NAND,
IPC, regulators, FICR, UICR) is \`Tag\`-ged so stray accesses log cleanly and return
0 instead of faulting.

### 3.2 Boot sanity-check — \`sim/pendant-boot-sanity.resc\`

Loads the stock app-core MCUboot at 0x0 and an MCUboot app image at the 0x14000
primary slot, mirrors our unit's open APPROTECT, and single-steps the reset
handler (\`cpu Step\`, which always terminates — unlike \`RunFor\`, which would hang
on the firmware's busy-wait for the unmodelled regulator/oscillator at 0x50015xxx).

\`\`\`sh
sim/renode --disable-xwt -P -1 sim/pendant-boot-sanity.resc
\`\`\`

Verified result on this Mac, booting the **real** stock app-core bootloader
(\`refs/axAilotl.../bootloader/nrf5340-appcore-boot-0x0-0x14000.bin\`) plus an
MCUboot app image:

\`\`\`
cpu: Setting initial values: PC = 0x47D5, SP = 0x2004F860.   <- vector table parsed
pendant: Machine started.
nvic: Writing to NonsecureAccessControl requires ...         <- M33 TrustZone init runs
pendant: Machine paused.                                     <- clean exit
\`\`\`

The initial **SP (0x2004F860) and reset PC (0x47D5)** read straight out of the
image's vector table and match the words at offsets 0x0/0x4 of the binary — i.e.
the reset vector is well-formed and the CPU accepts it. Stepping (interactive /
telnet, \`cpu PC\` / \`cpu SP\` / \`cpu ExecutedInstructions\`) shows the handler
advancing through real code (observed: FICR reads → clock/regulator setup → GPIO
(LED) writes → PC lands ~0xD3xx with the stack in use (SP ~0x2004CF10) after
50 000 instructions), then it busy-waits on the unmodelled regulator — the
expected end of the line.

### 3.3 Loading **our own** MCUboot + app (the real pre-flash check)

Once you have built per \`refs/COREkunas__RePendant/docs/BUILDING.md\` (NCS v3.4.0,
own EC-P256 keys), point the sanity script at your artifacts and re-run:

\`\`\`
# edit the two $ lines at the top of sim/pendant-boot-sanity.resc:
$boot=@BUILD_DIR/mcuboot/zephyr/zephyr.bin                 # loader -> 0x0
$app =@BUILD_DIR/usb_firmware/zephyr/zephyr.signed.bin     # signed app -> 0x14000
\`\`\`

What to look for before you ever touch SWD:

1. **Vector table sane** — "Setting initial values" shows SP in RAM (0x2004xxxx /
   0x200xxxxx) and an odd (Thumb) reset PC inside the loader (0x0..0x14000). A SP
   of 0 or 0xFFFFFFFF, or a PC outside flash, means a broken/misaligned image —
   **do not flash it.**
2. **App slot header** — \`sysbus ReadDoubleWord 0x14000\` = \`0x96F3B83D\`
   (MCUboot \`IMAGE_MAGIC\`), \`0x14008\` = \`0x200\` (header size). Confirms the app
   is a properly wrapped MCUboot image at the right offset for our single-slot
   layout.
3. **Reset handler runs** — the CPU steps thousands of instructions with no
   immediate HardFault (Renode would log \`CPU abort\`/HardFault on a bad image).
4. **Offline, do the crypto the sim can't**: \`imgtool verify -k your-pub.pem
   zephyr.signed.bin\` to check the signature, and confirm address bounds / no NVS
   or UICR overlap. The sim validates *structure and execution start*; \`imgtool\`
   validates the *signature*; together they cover what the stock loader checks at
   boot.

If all four pass, the image is structurally bootable. It still has to survive the
real peripherals on hardware — that is what the runbook's backup protects against.

---

## 4. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| \`[AddressAlreadyInUse] 0.0.0.0:1234\` then abort (exit 134) | a stale Renode holds the port. \`pkill -9 -f MacOS/renode\`, wait 2 s, retry. |
| Run never finishes / floods \`...non existing peripheral...\` | firmware busy-waits on an unmodelled peripheral. Use \`cpu Step N\` (bounded), not \`start\`+\`RunFor\`. Add \`logLevel 3 sysbus\` to mute the access warnings. |
| \`>>>\` echo / \`cpu PC\` lines don't appear in \`-P -1\` batch | monitor command output only shows in interactive/telnet mode; the \`[INFO]\` logger lines (vector table, machine start) still print to stdout in batch. |
| first nRF52840 run is slow | it downloads \`NRF52840.svd.gz\` once (then cached). Our nRF5340 platform uses no SVD and is fast. |

---

## 5. Files

| Path | What |
|---|---|
| \`sim/renode\` | wrapper around \`/Applications/Renode.app\` (run from repo root) |
| \`sim/nrf52840-smoke.resc\` | proof the simulator works (Zephyr shell, UART) |
| \`sim/nrf5340_cpuapp.repl\` | hand-written nRF5340 app-core platform |
| \`sim/pendant-boot-sanity.resc\` | load MCUboot+app, check vector table + reset handler |
| \`sim/nrf5340_prelock_harness.repl\` | pre-lock platform: mapped FICR/UICR + logging non-destructive nRF5340 NVMC model |
| \`sim/pendant-prelock-harness.resc\` | bounded loader step + full-range flash write watchpoint + synthetic NVMC/write proof |
| \`docs/archive/exploit/prelock-sim-harness.md\` | exact commands, verified output, NVMC map/FICR caveat, limits, next experiment |

### 5b. Offline pre-lock harness

For pre-lock investigation (NVMC register model, full loader-range write
watchpoint, synthetic write/erase logging) use
\`sim/pendant-prelock-harness.resc\`; see
[prelock-sim-harness.md](../archive/exploit/prelock-sim-harness.md). Note: the base platform's
zero-returning FICR tag makes stock \`SystemInit\` TRIMCNF writes target
address \`0x0\`; the pre-lock platform loads the unit's FICR/UICR dumps instead.
