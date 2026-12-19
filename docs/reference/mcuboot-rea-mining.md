# Mining the REA ecosystem for MCUboot RE: what actually applies

Written 2026-12-17. Scope: the four sub-tasks for the stock app-core bootloader
(`0x0–0x13FFF`, Cortex-M33, NCS 2.6.x / MCUboot):

- **A** — fingerprint a stripped, known-source bootloader image;
- **B** — match it to an exact upstream version/commit;
- **C** — diff patched (vendor) vs unpatched (upstream) code;
- **D** — an offline test harness.

Sources: local clones under `refs/` (`AIshihzong__awesome-reverse-engineer-anything`,
`jammyfu__reverse-engineering-atlas`, `git-sanbu__awesome-rea`,
`smartworldarafath__REA_Skill`), the GitHub topic page (re-fetched today, still 25
repos), and `gh api` checks of every tool named below. No device access; the only
binary touched is the readback already in
`refs/axAilotl__limitless-pendant-firmware/bootloader/`.

## TL;DR

1. **Nothing in the REA ecosystem knows anything about MCUboot, Zephyr or nRF53.**
   The topic page is 25 repos: three case catalogues, two Android kits, one Flutter
   obfuscator, one screensaver, and the rest star-farming or lure releases. There is
   no firmware case in any of them that goes below "find the vector table, identify
   the RTOS" (`JoasASantos/REA-Prompts`,
   `Skills/reap-07-firmware-and-embedded/SKILL.md`).
2. **The winning method here is not AI.** It is *string-provenance diffing* against
   the vendor's actual open-source fork, then *build-and-diff*. I ran the first step
   while writing this and it already answered B and part of C (see §2). That cost
   `strings` and two `grep`s.
3. **The AI layer is worth exactly one thing**: an agent driving Ghidra headless on a
   ~30 KB binary to bulk-rename and bulk-diff. The controlled evidence says MCP
   orchestration does not beat a plain CLI on solve rate and costs ~2x
   (`README.md` §"Does REA help? The evidence": rea-lab 482 runs, McNemar p=0.092;
   leanrea 74/75 vs 75/75 at 38 % less wall time). Kuna's README makes the same
   argument from the other side and ships no MCP on purpose.
4. **For D, the answer is upstream and not in the ecosystem at all**: `mcuboot/sim`
   (Rust, `simflash`, untimely-reset tests) plus a hand-written `boot_serial` fuzz
   target. Neither MCUboot nor Zephyr ships one (checked: no `fuzz/` in
   `mcu-tools/mcuboot`; no fuzz test under `zephyr/tests/subsys/mgmt/mcumgr`).

## 1. Catalog: what maps to A/B/C/D

Verdict column is mine, for *this* target.

| Entry | Type | What it actually does | Maps to | Verdict |
|---|---|---|---|---|
| `nrfconnect/sdk-mcuboot` tag `v2.0.99-ncs1` | upstream fork | Nordic's MCUboot fork, pinned by NCS v2.6.0 `west.yml` | **B, C** | **The reference tree.** Verified: NCS v2.6.0/2.6.1/2.6.2 pin `v2.0.99-ncs1`(+`-1`/`-2`) |
| `mcu-tools/mcuboot` `sim/` | upstream | Rust simulator: runs bootutil swap/validate against simulated flash, incl. untimely resets | **D** | **Use it.** `cargo test`, feature-gated signatures |
| Ghidra **Version Tracking** (built in, 12.1.3 installed) | tool | Correlator session between two programs; exact-bytes / exact-mnemonics / reference correlators | **C** | **Best diff for our case.** Same compiler+config ⇒ most functions match byte-exactly, vendor additions stand alone |
| Ghidra **FunctionID** (built in) | tool | FID DB built from a reference ELF, applied to a stripped image | A, C | Useful for mbedTLS/nrfx/zcbor bulk naming |
| Ghidra **BSim** (built in) | tool | Fuzzy function matching over a PostgreSQL DB | A | Overkill for 30 KB; skip |
| [google/bindiff](https://github.com/google/bindiff) | tool | BinDiff 8; Ghidra/IDA/Binja plugins; `BinDiff8.dmg` exists for macOS | C | Optional cross-check; weaker than exact-bytes on tiny firmware |
| [joxeankoret/diaphora](https://github.com/joxeankoret/diaphora) | tool | AGPL diffing | C | **Skip** — IDA-only, we have no IDA licence |
| [Noelo-Lab/kuna](https://github.com/Noelo-Lab/kuna) | tool | Ghidra-derived decompiler in Rust, single binary, macOS, CLI-first, `kuna decompile x.bin 0x8000 --addr`; has `ARM_LE_patterns.xml`; can replace Ghidra's headless decompiler | A, C | **Worth one experiment** — 1.2k stars, active, no Java, no MCP |
| [DatanoiseTV/revenant](https://github.com/DatanoiseTV/revenant) | agent | Docker pipeline: SoC ID, pin map, DTS, Zephyr/STM32 project skeleton; radare2 + optional Ghidra; needs an LLM provider | A | **Skip** — we already know the SoC, pins and RTOS; 19 stars; adds nothing for a bootloader |
| [AdilKhan19/patchhound](https://github.com/AdilKhan19/patchhound) | agent | Local Ollama binary diff, address-normalised logic hashing, MCP | C | **Noise for us** — x86/x64 prologue heuristics, PE/ELF x86 only, 0 stars. The *idea* is already in Ghidra Version Tracking |
| [nicolvus/a6000-fw-decomp](https://github.com/nicolvus/a6000-fw-decomp) | case | 2-byte patch to a camera MCU, a later build bricked it, recovered over SWD; per-report evidence IDs, offline verification before flashing | method | **Read the method, not the code.** Closest thing to our risk profile |
| `git-sanbu/awesome-rea` `cases/icsee-localmod.md` | case | String → xref → handler tracing in Ghidra, physical effect verified as a *separate* step | A, C | **The tracing pattern we need** (see §3) |
| REA discussion #2254 | case | Stripped bzip2: answer checked against an unstripped build of the same source; states exactly what it does *not* show | **B, C** | **The validation template.** Build the ground truth, then check every claim against it |
| [UnknownHacker1/rea-groundtruth](https://github.com/UnknownHacker1/rea-groundtruth) | harness | Compares agent reports against actual code, one-command repros | B, C | Cheap discipline; copy the idea, not the repo |
| [AlicanAkyol/blindsight](https://github.com/AlicanAkyol/blindsight) | harness | Regression gate: a renamed function can make the agent stop reading it | — | 2 stars; idea only |
| `JoasASantos/REA-Prompts` `reap-07` | prompt | "find vector table, identify RTOS from strings, map task loop" | A | Shows the ecosystem's ceiling for firmware; we are past it |
| [storytold/craft-anything](https://github.com/storytold/craft-anything) | agent | 320 inspection tools, claims firmware; clean-room oriented, 53k stars | — | **Skip** — clean-room rewrite engine, wrong shape for a 1:1 bootloader diff |
| [isneoz1/revelix](https://github.com/isneoz1/revelix) | agent | Ghidra decompiler as WASM, 136 tools, no Java/Python | A | 15 stars, unverified, huge surface; revisit only if Ghidra install becomes the bottleneck |
| [xgbtxy/ap](https://github.com/xgbtxy/ap) | tool | README now describes a *Windows agent CLI*; the atlas entry ("firmware blobs") is stale | — | **Noise** |
| [emirmrkaljevic/usb-rea](https://github.com/emirmrkaljevic/usb-rea) | tool | Infers a USB protocol from pcaps, generates a libusb driver | — | Not applicable (we have the shell) |
| [roopen219/plaude-archiver](https://github.com/roopen219/plaude-archiver) | case | BLE protocol template | — | Already mined in `rea-tooling.md` |
| [alphalinux/mbm-decompiler](https://github.com/alphalinux/mbm-decompiler), [maci0/ad5m-decomp](https://github.com/maci0/ad5m-decomp) | case | Firmware decompiled to source that **reassembles bit-identically** | B, C | **The verification standard to copy**: don't claim a version match, prove it byte-for-byte |
| [mwdmwd/sc26re](https://github.com/mwdmwd/sc26re) | case | Tools + experimental replacement firmware for a consumer device | — | Closest *goal* analogue; nothing reusable technically |
| [ghidraninja/ghidra_scripts](https://github.com/ghidraninja/ghidra_scripts) | tool | binwalk import, YARA, misc | A | Optional |
| `pyghidra-mcp` v0.3.0 / `GhidraMCP` 2.0 / ReVa v7.3.2 | MCP | Agent ↔ Ghidra bridges | A, C | See §4; prefer CLI + `analyzeHeadless` |

GitHub topic `reverse-engineer-anything`, re-fetched 2026-12-17: unchanged, still 25
repos, still no embedded/bootloader case. The fake-release pattern
(`rea-reverse/reverse-engineer-anything`, `rea-reverse-engineering/rea-reverse-engineer`,
`augenthere/Rea-Android`, `reverseanything/REAnything`) is still there. Do not
download release assets from that topic.

## 2. The method that actually paid off (A → B → C, run today)

Not from the REA ecosystem. It is a four-step string-provenance diff, and step 1
already gave a defensible answer.

**Step 1 — string inventory of the readback.**
`strings -a -n 8 refs/.../nrf5340-appcore-boot-0x0-0x14000.bin` yields ~50 log
strings in source order: `Starting bootloader`, `Unable to find bootable image`,
`Bootloader chainload address offset`, `Jumping to the first image slot`,
`Protect mcuboot flash failed, cancel startup.`, `Never should get here`,
`Enter the serial recovery mode`, `RX: 0x%x`, `Erasing range 0x%jx:0x%jx`, …
The order matches the source order in `boot/zephyr/main.c`, which is itself evidence
of a clean, un-reordered match.

**Step 2 — provenance each string against the candidate trees** (`grep -r` over
`sdk-mcuboot@v2.0.99-ncs1` vs `mcuboot@main`):

| string | in `sdk-mcuboot v2.0.99-ncs1` | in upstream `mcuboot` |
|---|---|---|
| `Protect mcuboot flash failed, cancel startup.` | **yes** — `boot/zephyr/main.c` | **no** |
| `Enter the serial recovery mode` | yes | yes (`boot/zephyr/main.c`) |
| `insufficient version in secondary slot` (lowercase i) | yes | yes — **not a version bound**; NCS v3.4.0 `loader.c:794` still lowercase |
| `flash_nand init failed` | no | no (0 hits in GitHub code search) |
| `SPI device is not ready` | no | no (Zephyr SPI driver string, 12 hits in `zephyrproject-rtos/zephyr`) |

**Step 3 — the version bound (corrected).** The claimed lowercase-vs-capitalised
string bound is **invalid**: `~/ncs/v3.4.0/bootloader/mcuboot/boot/bootutil/src/loader.c:794`
(newer than upstream v2.4.0) still logs `insufficient version in secondary slot`
lowercase, so that string does not bound the version. The `sdk-mcuboot@v2.0.99-ncs1`
pin is the right starting reference (NCS 2.6.x + Zephyr 3.5.99), but exact version
matching must come from code/byte diffing, not this string.

**Step 4 — what that buys for C.** Two findings fall straight out:

- The SPU lock is **not** opaque vendor magic. It is `fprotect_area(PROTECT_ADDR,
  PROTECT_SIZE)` at the end of `boot/zephyr/main.c`, immediately after
  `Jumping to the first image slot` and `mcuboot_status_change(...)`, with
  `BOOT_LOG_ERR("Protect mcuboot flash failed, cancel startup.")` on failure. The
  whole pre-lock window is therefore **readable source**: serial recovery
  (`boot_serial_enter`, `boot_serial_check_start`), `boot_go`/swap, image
  validation — all before the single `fprotect_area()` call.
  This corrects `docs/reference/rea-tooling.md` §2 and `docs/archive/exploit/spu-flash-lock-findings.md` §27,
  which treat the lock as vendor-private behaviour.
- `flash_nand init failed` + Zephyr's `SPI device is not ready` in a *bootloader*
  image means the bootloader compiles an SPI path. Upstream `sdk-mcuboot` has no
  `nand`/`spi` reference at all (`grep -rniE 'nand|spi device' boot` → empty). So the
  pendant's bootloader has a **vendor flash-area backend that talks SPI** — which is
  consistent with the secondary slot living in SPI NAND and with two of four chips
  erroring at boot. That is the one large non-upstream surface in the pre-lock
  window, and therefore the prime suspect for a software primitive. *(Hypothesis:
  needs confirmation by xref'ing the NAND strings to the `flash_area` vtable.)*

## 3. The one transferable REA workflow

`cases/icsee-localmod.md` (git-sanbu) records it in one line: *"trace a bounded
command, check authenticated responses, then verify the physical action and
persistence as separate steps"* — string → xref → handler, with the effect verified
independently. For us the "bounded command" is `fprotect_area`:

1. xref `Protect mcuboot flash failed` → the failure branch → the call above it is
   `fprotect_area`. Name it.
2. xref backwards to `main`'s block order; mark the region between `boot_go` and
   `fprotect_area` as the **pre-lock window**.
3. Inside that window, xref the NAND strings and the `flash_area` open calls; that
   gives the vendor's write path with its exact reachability.
4. Verify separately (this is the part the REA cases get right and the hype gets
   wrong): a claim about reachability is only proven by an offline repro in the
   simulator, not by a decompiler screenshot.

## 4. Agent/MCP tooling: licence, install, macOS, offline

| Tool | Version (2026-12-17) | Licence | Install | macOS | Offline | Notes |
|---|---|---|---|---|---|---|
| Ghidra + `analyzeHeadless` | 12.1.3 (brew, already installed) | Apache-2.0 | present | yes | yes | `JAVA_HOME=/opt/homebrew/opt/openjdk@21`; VersionTracking/FunctionID/BSim features present |
| pyghidra-mcp | v0.3.0 (2026-11-02) | Apache-2.0 | `uv tool install pyghidra-mcp` | yes | yes | headless-first; not pinned to a Ghidra point release |
| GhidraMCP | 2.0 (2026-10-10) | Apache-2.0 | extension zip | yes | yes | README targets Ghidra 12.1.4; ours is 12.1.3 |
| ReVa | v7.3.2 (2026-11-13) | Apache-2.0 | extension zip, sigstore-signed | yes | yes | needs 12.1.4/12.2 |
| Kuna | v1.157 | Apache-2.0 | `install.sh` / release binary | yes | **yes** | no MCP by design; ARM LE patterns present |
| BinDiff 8 | v8 | Apache-2.0 | `BinDiff8.dmg` | yes | yes | GUI needs yFiles (commercial); the Ghidra plugin does not |
| revenant | 2026-07-05 | Apache-2.0 | Docker | via Docker | **no** — needs an LLM provider | deterministic fallback exists but is a skeleton |
| PatchHound | v0.3.0 | MIT | pip, needs Ollama | yes | yes (with local Ollama) | x86/x64 only |
| mcuboot `sim` | v2.5.0 tree | Apache-2.0 | `cargo test` | yes | yes | needs git submodules |

**Recommendation on the AI layer**: `analyzeHeadless` + a project-local brief beats
both MCP servers for a 30 KB binary. Add `pyghidra-mcp` only if the agent has to
iterate interactively (rename → re-read decompilation → xref) more than a few dozen
times. Do not install `rea-agents`; it pulls JADX and Ghidra wrappers for features we
never touch.

## 5. Signal vs noise, plainly

**Signal (low-level ARM firmware):** the vendor fork itself; `mcuboot/sim`; Ghidra
Version Tracking + FunctionID; Kuna; BinDiff; the a6000 case's risk discipline; the
icsee tracing pattern; the bzip2-discussion validation pattern.

**Noise for this target:** everything APK/Electron/game (that is ~90 % of the
ecosystem and all of `REA_Skill`); `patchhound` (x86); `diaphora` (needs IDA);
`revenant` (embedded-Linux/MCU bring-up, not bootloader diffing); `craft-anything`
(clean-room rewrite); `revelix` (unproven); `usb-rea` (wrong transport);
`binwalk`/`unblob`/`UEFITool`/`qiling`/`firmware-analysis-toolkit` (embedded Linux,
UEFI, full-system emulation — none of it applies to a 80 KB MCU bootloader);
`REA_Skill` in full (jailbreak preamble + unexplained remote MCP, see
`rea-tooling.md` §1).

## 6. Ranked shortlist

1. **String-provenance diff against `sdk-mcuboot@v2.0.99-ncs1`** (no new tooling).
   *On MCUboot:* keep it as the first step of every future question. It already fixed
   the reference tag, localised the `fprotect_area` call, proved serial recovery is
   compiled in, and surfaced the one vendor code path (SPI/NAND). Extend it to the
   *other three* bootloader variants in `bootloader/` (1.0.1-dev, 1.1.5-dev,
   1.1.5-release) — a string-level diff of the four readbacks tells you whether the
   vendor ever changed boot logic, not just the signing key, which is currently
   unknown and matters for "is the retail unit's loader the same code as the one we
   can build".

2. **Build `sdk-mcuboot@v2.0.99-ncs1` for `nrf5340dk/nrf5340/cpuapp` with the
   reconstructed Kconfig, then Ghidra Version Tracking against the readback.**
   *On MCUboot:* this is C, done properly. Reconstruct the config from the strings
   that are present (`CONFIG_BOOT_SERIAL=y`, `MCUBOOT_INDICATION_LED=y`,
   `BOOT_SERIAL_WAIT_FOR_DFU` vs `BOOT_SERIAL_BOOT_MODE`, swap mode from the
   `loader.c` message set), build, and correlate. Because it is the same compiler and
   near-identical config, exact-bytes correlator should match most functions; every
   unmatched function is a vendor edit or a config difference, and the list will be
   short enough to read by hand. Do this on hyperion, not nemesis (NCS workspace +
   build is several GB).

3. **`mcuboot/sim` as the offline harness (D), plus a purpose-built `boot_serial`
   fuzz target.**
   *On MCUboot:* `cargo test` in `sim/` already exercises swap and validation under
   untimely resets against simulated flash — that covers the "swap path" half of
   Vector B offline and deterministically. For the serial-recovery half, compile
   `boot/boot_serial/src/boot_serial.c` + `zcbor_bulk.c` on the host with stub flash
   areas and fuzz the SMP frame parser with libFuzzer/AFL++ (macOS: AFL++ via brew,
   or clang `-fsanitize=fuzzer`). Note honestly: **no such harness exists upstream**
   (no `fuzz/` in mcuboot; no fuzz test under `zephyr/tests/subsys/mgmt/mcumgr`), so
   this is ours to write, and it is the only way to turn "maybe a bug in the
   pre-lock path" into evidence.

4. **Ghidra FunctionID from the NCS v2.6.x reference ELF.**
   *On MCUboot:* bulk-name mbedTLS/PSA, zcbor, nrfx and Zephyr functions in the
   readback in one pass, so the manual reading budget goes to the vendor NAND path
   and `fprotect_area` instead of to `aes_gcm_*`. Cheap, offline, already installed.

5. **Kuna as the decompiler backend (experiment, one afternoon).**
   *On MCUboot:* point `kuna decompile-project` at the raw bootloader at base `0x0`
   (ARM LE patterns are present) and compare its C against Ghidra's on
   `boot_serial` and the swap state machine. If it is cleaner, it also replaces
   Ghidra's `decompile` binary inside headless Ghidra, which speeds up every
   agent-driven pass. Treat as an optimisation, not a dependency.

6. **BinDiff 8 (cross-check only).**
   *On MCUboot:* run it once between our reference build and the readback to
   cross-check Ghidra Version Tracking's unmatched set. If the two disagree on a
   function, that function is worth reading. Do not make it the primary diff — on a
   ~30 KB image with heavy inlining its call-graph heuristics are noisier than
   exact-bytes.

7. **`pyghidra-mcp` (only if interactive iteration is needed).**
   *On MCUboot:* use it to let the agent rename-and-re-read around the pre-lock
   window without a human in the loop per query. Expect no solve-rate gain over a
   scripted headless pass, only fewer round trips.

8. **The a6000 case as a process template, not a tool.**
   *On MCUboot:* copy its structure — one report per hypothesis with a pinned
   evidence ID, offline verification before anything is flashed, and an explicit
   "what this does not show" section. Given that the end state of Vector B is writing
   the loader region, the brick-recovery section (SWD path, already proven in
   `flashing-runbook.md`) has to exist *before* the first write, not after.

## 7. Gaps the ecosystem does not fill

- No MCUboot-, Zephyr- or nRF-aware tool anywhere in it. Every "firmware" entry is
  embedded Linux, UEFI, or MCU bring-up.
- No fuzz harness for SMP/serial recovery, upstream or in the ecosystem.
- No case that matches a stripped MCU bootloader to a known open-source version. The
  bzip2 discussion is the closest, and it is x86-64 Linux with a locally built
  ground truth — which is exactly the shape of our problem, minus the cross-compiler.
- The one thing that would genuinely speed us up (a `west`-buildable NCS 2.6.x
  workspace + Version Tracking run) is infrastructure, not an agent.

## Sources

- `refs/AIshihzong__awesome-reverse-engineer-anything/README.md` §"Does REA help? The
  evidence", §"Hardware, protocols and drivers", §"Security and evaluations",
  §"Related MCP reverse-engineering tools"; `AGENTS.md`.
- `refs/jammyfu__reverse-engineering-atlas/README.md` `#atlas-firmware`, `#atlas-tooling`.
- `refs/git-sanbu__awesome-rea/cases/icsee-localmod.md`, `cases/picoprint.md`.
- `refs/smartworldarafath__REA_Skill/AGENTS.md` (not installed).
- GitHub topic page, fetched 2026-12-17: https://github.com/topics/reverse-engineer-anything
- https://github.com/morluto/rea/discussions/2254 (stripped bzip2 vs unstripped build)
- https://github.com/nrfconnect/sdk-mcuboot tag `v2.0.99-ncs1`, `boot/zephyr/main.c`
  (~L600–745: serial recovery entry, `boot_go`, `fprotect_area`), `boot/bootutil/src/loader.c`
- https://github.com/nrfconnect/sdk-nrf `west.yml` at v2.6.0/2.6.1/2.6.2 (mcuboot revision)
- https://github.com/mcu-tools/mcuboot `sim/README.rst`, `boot/bootutil/src/loader.c`
  (v2.3.0 vs v2.4.0 string capitalisation), tags list
- https://github.com/google/bindiff (BinDiff 8, `BinDiff8.dmg`), releases API
- https://github.com/Noelo-Lab/kuna README (CLI, ARM patterns, no MCP)
- https://github.com/DatanoiseTV/revenant, https://github.com/AdilKhan19/patchhound,
  https://github.com/isneoz1/revelix, https://github.com/xgbtxy/ap — READMEs + repo API
- Local: `refs/axAilotl__limitless-pendant-firmware/bootloader/*.bin` (string scan),
  `docs/reference/rea-tooling.md`, `docs/archive/exploit/spu-flash-lock-findings.md`, `docs/archive/exploit/UNLOCK-ROADMAP.md`
