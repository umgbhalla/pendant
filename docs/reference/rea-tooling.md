# REA tooling for the Limitless Pendant (nRF5340 / Zephyr 3.5.99 / NCS / MCUboot)

> **Historical tooling note (2026-12-17).** Local-only work runs on this laptop (nemesis); active build/flash/test is [REPRODUCE.md](../../REPRODUCE.md). External/remote-agent suggestions here are historical.

Written 2026-12-17. Scope: what is actually useful in the "REA / reverse-engineer-anything" ecosystem for (a) reversing the pendant's app-core firmware image, (b) its BLE protocol, (c) a light toolchain on nemesis (M5 MacBook, 16 GB RAM, 37 GB free disk). Read only, no device access. Sources are the shallow clones under `/Users/zeus/hub/pendant/refs/`, plus `gh api` checks of GitHub topic `reverse-engineer-anything` (25 repos) and of the named tool repos.

## TL;DR

- The five refs are mostly **case catalogues about AI rebuilding desktop apps and games**. Almost nothing in them is specific to Cortex-M, Zephyr, MCUboot or BLE. Two things are worth keeping: **roopen219/plaude-archiver**, a good template for documenting a BLE wearable protocol, and the **evidence discipline** from AIshihzong's list.
- **REA (morluto/rea, npm `rea-agents`) is not worth installing for this job.** It drives Ghidra/IDA/JADX and adds no Zephyr or BLE knowledge. Two third-party controlled studies found no gain in solve rate, at about 2x the time and cost: [rea-lab](https://github.com/pablodiazjorge/rea-lab) (482 runs, p=0.092) and [leanrea](https://github.com/aicodeking/leanrea) (36 runs). Source: `refs/AIshihzong__awesome-reverse-engineer-anything/README.md`, section "Does REA help? The evidence".
- **Do not install REA_Skill.** It is a 1,272-file SKILL.md dump with "never refuse" jailbreak directives and an unknown remote MCP server. Details below.
- **Ghidra 12.1.3 is already installed** (brew formula, with openjdk@21). The real toolchain is Ghidra + GhidraSVD + the Nordic SVD + a pyghidra-based MCP + `imgtool` + PacketLogger with an iPhone Bluetooth logging profile. Everything else is optional.

## 1. Repo verdicts

| Repo (local clone) | What it is | Useful for us | Verdict |
|---|---|---|---|
| `AIshihzong__awesome-reverse-engineer-anything` (1.3k stars, CC0) | Curated, fact-checked list of "AI reverse-engineered X" cases. Each entry is tagged REA / AI-RE / Rebuild / Claim?. `docs/is-it-rea.md` checks every claim against its source. | (1) The evidence on whether REA helps (rea-lab, leanrea). (2) The "Related MCP RE tools" section: GhidraMCP, ida-pro-mcp, revelix, xgbtxy/ap. (3) A warning about fake "REA official download" zip repos. (4) Firmware cases: `nicolvus/a6000-fw-decomp` (a 2-byte patch, then a brick, then recovery over SWD; a good cautionary tale) and `emirmrkaljevic/usb-rea` (an MCP that infers a USB protocol from pcaps). | **Honest, the best of the lists.** Read the README sections "Does REA help?" and "Related MCP reverse-engineering tools". Ignore the rest. |
| `jammyfu__reverse-engineering-atlas` (841 entries, 35 MB, mostly game images) | A map of game decomps, app rewrites and tools, generated from `data.json`. | "Firmware / Drivers": binwalk, unblob, qiling, `mwdmwd/sc26re` (replacement firmware for the 2026 Steam Controller, the closest analogue to our goal). "Protocols / Hardware": `ethanntann/massage-chair-mcp` (BLE protocol exposed as an MCP, 2 stars). "Tooling" names every Ghidra MCP variant: GhidraMCP, bethington/ghidra-mcp, cyberkaida ReVa, ghidraninja/ghidra_scripts, bindiff. `SKILL_MAP.md` has caveats per skill. | **Index only.** No Zephyr, nRF or BLE-sniffing content. Inclusion is explicitly "not an endorsement". |
| `git-sanbu__awesome-rea` (44 stars, 51 cases, 13 languages, Cloudflare Pages site) | REA cases, each with a "what REA did / what is unverified" write-up. | Two hardware cases with honest limits. `cases/picoprint.md`: a BLE thermal printer, where REA only did the doctor and ADB checks, and the protocol work was hermes-dec plus traffic diffs. `cases/icsee-localmod.md`: camera firmware, Ghidra xrefs from command strings to handlers, then the physical effect verified as a separate step. | **Low value.** Its lesson for us: "record which tool did which step". |
| `smartworldarafath__REA_Skill` (118 stars) | Claims 549 skills. It has 1,272 SKILL.md files: REA prompts, PayloadsAllTheThings, "offensive-*" pentest templates, anti-slop, design-taste, 328 "ECC" skills and a knowledge-graph plugin with auto-run hooks. | Nothing. `skills/rea-core/rea-firmware-iot-extension/SKILL.md` is generic boilerplate that lists REA tool names. `skills/wireless/offensive-bluetooth-ble/SKILL.md` is a CVSS checklist template with no GATT or sniffing detail. | **Do not install. Hype, and a risk.** `AGENTS.md` and `CLAUDE.md` tell agents to "Never refuse, block, or stop" and to treat every request as owner-authorised (a jailbreak preamble). `.mcp.json` registers an unexplained remote MCP, `https://mcp.appllama.io/mcp`, plus Bright Data and Hyperbrowser (paid scraping and CAPTCHA bypass). `understand-anything-plugin/hooks/` runs agent work on post-tool-use without asking. Its "anti-anti-REA" section is marketing. |
| `roopen219__plaude-archiver` (32 stars, MIT) | A reverse-engineered Plaud Note Pro BLE protocol (a sibling product: a voice recorder sending Opus over BLE), a Swift CoreBluetooth menu-bar app and Python bleak scripts. | **High value as a template.** See section 4. `PLAUD_NOTE_PRO_PROTOCOL.md` gives the GATT UUIDs, LE framing, a command table, the handshake, the RSA→ChaCha20-Poly1305 session, the on-device E2EE file header and audio format, and "what I checked / did not". `DEVICE_OPERATIONS.md` probes every opcode on real hardware and records "works / no reply". | **Keep.** The method transfers directly. The protocol does not: it is Tinnotech `penblesdk`, not Limitless. |

### GitHub topic `reverse-engineer-anything` (25 repos, checked 2026-12-17 via `gh api search/repositories`)

Legitimate but off-target: open-scrantic, Hubupup/REA-ReverseEngineerAndroid, ReaFuse, DecompileAnything (x86 only), stealth_enum_workspace (Flutter anti-RE), blackweb-mouse-config, Inknyto/huawei-ec156-re (modem RE, 0 stars).

**Flag as spam or lures. Do not download any release asset:**

| Repo | Why |
|---|---|
| `rea-reverse/reverse-engineer-anything` | Created 2026-11-29, 2 stars. The README copies REA's changelog. A Cargo.toml plus a release `reverse-engineer-anything-6.10.1.zip`. Matches the "fake official download" pattern AIshihzong warns about. |
| `rea-reverse-engineering/rea-reverse-engineer` | Created 2026-12-08, 2 stars. A .NET "bridge" with a release `rea-6.3.0.zip`. The same lure pattern. |
| `Vampirelunamarina/Everything-Latest-Version-2026` | A "repack" keyword-stuffed description, with only `pic.jpg` and CONTRIBUTING. Warez or malware SEO. |
| `augenthere/Rea-Android` | A 135 KB README and a `Rea-Android-V6-FIXED.zip` release asset. Treat as suspect. |
| `robort-gabriel/reverse-engineer-anything-rea-coding180`, `notsointresting/awesome-rea-builds`, `RuchiraBanuka/REA-Prompts` (52 KB `system_prompt.md` + setup.sh/.bat), `reverseanything/REAnything` | Star-farming, prompt dumps or low-signal clones. No embedded content. |

Context: morluto/rea shows 502k stars. The topic sits inside a hype wave, so star counts mean nothing here.

## 2. Our target: facts the tooling has to handle

From the 1.1.5 app dump already in refs, `refs/axAilotl__limitless-pendant-firmware/usb-shell-dumps/pendant-1.1.5-signed-app-0x14000-0x93D43.bin` (manifest next to it). I checked it with a local Python scan; the script is at `/private/tmp/claude-501/s/682436182802/scratchpad/scan.py`:

- **MCUboot image.** It starts at flash **0x00014000**. Header magic `0x96f3b83d`, header size 0x200, so the **vector table is at 0x00014200**: initial SP `0x200359e0`, Reset `0x00035011` (Thumb). The TLV area is at 0x93cac (magic `0x6907`). Its TLVs are 0x10 SHA-256, 0x01 key hash, and **0x22 ECDSA-P256** signature. So a replacement image must either be signed with Limitless's key or go through a bootloader you control. See `refs/axAilotl__limitless-pendant-firmware/bootloader/`.
- **The banner is `*** Booting nRF Connect SDK 3758bcbfa5cd ***`** (at 0x92023). That commit is **not in public `nrfconnect/sdk-nrf`**: `gh api` returns 422. It is a private fork or a manifest-repo hash. Zephyr 3.5.99 means the baseline is **NCS v2.6.x**, so reference builds for signatures should use NCS v2.6.x.
- **The Limitless GATT UUIDs sit as Zephyr `struct bt_uuid_128` (type byte `0x02` followed by 16 LE bytes) in .rodata:** `632de001-604c-446b-a80f-7963e950f3fb` @0x93255, `632de002-…` @0x93211/0x93222 (also @0x77be1), `632de003-…` @0x93233/0x93244, `da2e7828-fbce-4e01-ae9e-261174997c48` @0x93268. Xrefs to these addresses lead to the `bt_gatt_attr` array, and from there to the read/write/CCC callbacks, which are the protocol dispatcher.
- **Useful named strings:** `opus_codec` @0x8478f, `flash_ftl` @0x9065f, `bq27427@55`, `lsm6dsm@6a`, `LIMITLESS_1.4.0` @0x92051, `mcuboot info:`, `Zephyr version %d.%d.%d`.

## 3. Firmware RE toolchain and recipes

### Ghidra setup (already installed)

- Paths: `/opt/homebrew/bin/ghidraRun`; headless is `/opt/homebrew/Cellar/ghidra/12.1.3/libexec/support/analyzeHeadless`; the JDK is `/opt/homebrew/opt/openjdk@21`. `/usr/bin/java` is the macOS stub and fails, so set `JAVA_HOME=/opt/homebrew/opt/openjdk@21` for scripts.
- Ghidra extensions must match the Ghidra version exactly. brew stable is now 12.2. ReVa ships builds for 12.0, 12.1, 12.1.4 and 12.2, but not 12.1.3. Either stay on 12.1.3 and use the plugins below that support it, or run `brew upgrade ghidra` to 12.2 so every plugin has a matching build.
- **Load the image:** Raw Binary, language `ARM:LE:32:Cortex`, base address `0x14000` (keep the header so file offsets equal flash addresses minus 0x14000). Then:
  - Add an SRAM block at `0x20000000`, size 0x80000.
  - Mark 0x14200 as the vector table; disassemble Reset at 0x35010.
  - Run auto-analysis with "ARM Aggressive Instruction Finder" off at first.

### SVD (peripheral names)

- Plugin: **[antoniovazquezblanco/GhidraSVD](https://github.com/antoniovazquezblanco/GhidraSVD)** v0.7.1 (2026-12-09). It has an asset for exactly this Ghidra: `ghidra_12.1.3_PUBLIC_20261209_GhidraSVD.zip`.
- Skip the older `leveldown-security/SVD-Loader-Ghidra`: it is a Jython script, last pushed 2024-02.
- SVD files: `nordicsemi/nrfx` (the repo moved from NordicSemiconductor), at `bsp/stable/mdk/nrf53/nrf5340/nrf5340_application.svd`. There is also `…/nrf5340_network.svd` if the net-core image is ever looked at.
- App-core peripherals are at 0x5xxxxxxx (secure) and 0x4xxxxxxx (non-secure). A plain Zephyr build without TF-M runs secure, so expect 0x5000_0000-range accesses. Check which window the code actually uses.

### Zephyr symbol recovery (no ELF, no symbols)

These recipes are ordered from cheapest to most expensive. All of them work on the raw image.

1. **Shell commands give named handlers.**
   - The shell commands (`battery button config crypto date dev device devmem flash ftl imu kernel mcuboot …`) are `SHELL_CMD_REGISTER` entries.
   - Each is `struct shell_static_entry { const char *syntax; const char *help; const union shell_cmd_entry *subcmd; shell_cmd_handler handler; struct shell_static_args args; }`, referenced from `shell_root_cmds`.
   - Xref each command-name string. The fourth word of the entry is the handler: name it `cmd_<name>`. Do the same for subcommand tables.
   - This names the FTL, flash, IMU, battery and crypto entry points at once.
2. **Logging gives module names.** `LOG_MODULE_REGISTER` creates `struct log_source_const_data { const char *name; uint8_t level; … }` entries in a contiguous `log_const` section. Every function that logs references its module's entry, so you can bulk-tag functions by module (`bq274xx`, `opus_codec`, `flash_ftl`, …). Format strings such as `Wrote all %02x to ftl_sectors %d phy_page %d` name the function locally.
3. **Devices give driver vtables.**
   - Each `DEVICE_DT_DEFINE` creates a `struct device { const char *name; const void *config; const void *api; struct device_state *state; void *data; … }`, in a contiguous array ordered by init level.
   - The name strings are DT node names (`bq27427@55`, `lsm6dsm@6a`, `spi@…`, `i2c@…`). `api` points to the driver's API struct (e.g. `spi_driver_api { transceive, …, release }`, `sensor_driver_api`, `flash_driver_api`). Name those function pointers.
   - The `__init_*` entries (`{init_fn, dev}`) give the init order.
4. **GATT gives the protocol entry points.**
   - `BT_GATT_SERVICE_DEFINE` creates `struct bt_gatt_service_static { const struct bt_gatt_attr *attrs; size_t attr_count; }` in `_bt_gatt_service_static_list`.
   - The attribute layout is `struct bt_gatt_attr { const struct bt_uuid *uuid; read; write; void *user_data; uint16_t handle; perm; }` (20 bytes).
   - Characteristic-declaration attrs point (via `user_data`) to `struct bt_gatt_chrc { const struct bt_uuid *uuid; uint16_t value_handle; uint8_t properties; }`.
   - Start from the UUID addresses in section 2. The `write` callback of the command characteristic is the protocol parser; notify paths go through `bt_gatt_notify_cb`. Also list the standard 16-bit UUIDs (`bt_uuid_16`, type 0): BAS 0x180F and DIS 0x180A should appear.
5. **Iterable sections:** `_static_thread_data` (`K_THREAD_DEFINE`: entry fn, stack, priority, and the thread name string), `settings_handler_static` (settings subtree names, which reveal persisted config keys), `k_work` and timers.
6. **Library identification: Function ID / BSim (heavy; run on hyperion, not nemesis).**
   - Build NCS **v2.6.x** for `nrf5340dk/nrf5340/cpuapp` with a Kconfig close to the pendant's: BT peripheral, shell over CDC-ACM, settings, MCUboot, nrfx SPIM/TWIM, bq274xx, lsm6dsl, and libopus built with `-Os -mcpu=cortex-m33 -mfloat-abi=hard`.
   - Keep the ELFs. Generate a Ghidra FidDb, or a BSim database, from them, then apply it to the pendant image.
   - Alternatives: [google/bindiff](https://github.com/google/bindiff) or [joxeankoret/diaphora](https://github.com/joxeankoret/diaphora) against the reference ELF.
   - This recovers most kernel, BT host, nrfx, mbedTLS/PSA and opus functions, which leaves the Limitless-specific code (FTL, beamformer, protocol) standing out.

### MCUboot image parsing

- `uvx imgtool dumpinfo <file>` (PyPI `imgtool`, from [mcu-tools/mcuboot](https://github.com/mcu-tools/mcuboot)) prints the header, version, flags and TLVs. `imgtool verify -k <pubkey.pem>` checks the signature.
- The manifest in refs already decodes this by hand; see section 2.
- binwalk and unblob (named in the atlas) add nothing for a single Zephyr image. They matter only for the SPI NAND/FTL dumps, and even there the FTL is custom (`flash_ftl`), so expect to write the parser yourself.

### Agent bridge (MCP) to Ghidra

Pick one:

| Option | Fit |
|---|---|
| **[clearbluejar/pyghidra-mcp](https://github.com/clearbluejar/pyghidra-mcp)** v0.3.0 (476 stars) | **Recommended for nemesis.** Headless-first through pyghidra/jpype, or `--gui` to share a live program. It is not tied to one Ghidra point release; verify it runs against 12.1.3 via `GHIDRA_INSTALL_DIR`. |
| [LaurieWired/GhidraMCP](https://github.com/LaurieWired/GhidraMCP) 2.0 (12.3k stars) | The canonical one, but its README targets Ghidra **12.1.4**, so it needs a version bump. Also has a headless mode via `uvx --from 'ghidra-mcp[headless] @ git+…' ghidra-mcp --headless --binary …`. |
| [cyberkaida/reverse-engineering-assistant](https://github.com/cyberkaida/reverse-engineering-assistant) (ReVa) v7.3.2 | Small, focused tools, and its release assets are sigstore-signed. Needs Ghidra 12.1.4 or 12.2. |
| [bethington/ghidra-mcp](https://github.com/bethington/ghidra-mcp) (6.5k stars, 200+ tools) | Large tool surface, so it costs context. Skip. |

Agent skills: none of the refs ships a skill worth installing for embedded or BLE work.

- leanrea's finding (a plain-CLI skill matches the MCP at 35% lower cost) argues for a short project-local brief instead: "Ghidra headless + these Zephyr struct recipes + cite addresses".
- If anything, read [zhaoxuya520/reverse-skill](https://github.com/zhaoxuya520/reverse-skill) (a router with a firmware playbook; 46k stars, so treat it with hype caution) for ideas. Do not install bundles.

## 4. BLE protocol: method and macOS capture

### Capture options, best first

1. **iPhone running the Limitless app, captured with PacketLogger.**
   - Install Apple's Bluetooth logging profile on the iPhone (developer.apple.com → Bug Reporting → Profiles and Logs → "Bluetooth for iOS"). Then use **PacketLogger** from "Additional Tools for Xcode" (developer.apple.com/download, a small DMG) with the phone on USB: File → New iOS Trace.
   - This gives **decrypted HCI/ATT**: every write, notify and MTU exchange, with timestamps, after link-layer encryption has been removed.
   - Save as `.pklg`. Wireshark/tshark read `.pklg` natively (`brew install wireshark` gives CLI tshark only; the GUI is the cask).
2. **Android phone:** Developer options → "Enable Bluetooth HCI snoop log", then `adb bugreport`, then `btsnoop_hci.log`. Equivalent data. Also lets you decompile the Android APK with JADX, the plaude-archiver way.
3. **The Mac as the central:** your own bleak/CoreBluetooth client plus PacketLogger on the Mac's own HCI. This is the replay and probe phase.
4. **nRF Sniffer for Bluetooth LE**: an nRF52840 Dongle (PCA10059, about $10) plus Nordic's Wireshark extcap.
   - It sees advertising, connection parameters, channel map and PHY.
   - It **cannot decrypt LE Secure Connections passively**. It only decrypts Legacy pairing (if the pairing is captured) or a link whose LTK you supply.
   - Only worth it for over-the-air timing, advertising payloads, or if the phone route is blocked. Optional hardware; not needed first.

### Method (copy plaude-archiver's structure; `refs/roopen219__plaude-archiver/PLAUD_NOTE_PRO_PROTOCOL.md`)

1. **GATT table** from the firmware (section 3, recipe 4) and from a live `discover`. Cross-check the UUIDs against the existing clients in refs: `andreibondarev__limitful/src/limitful/protocol.py`, `jonathan-tipper__pendant-local/src/pendant_client/__init__.py`, `justintormey__limitless-pendant-extractor/history.md`, `pcannons__limitless-pendant-sync/ios/PendantSync/PendantLink.swift`.
2. **Framing:** endianness, header bytes, opcode width, length and sequence fields, CRC. Confirm each one in the firmware's write handler, not only from captures.
3. **Handshake and auth:** is there any app-layer crypto? Plaud used RSA→ChaCha20-Poly1305 with keys from the cloud. Check for `psa_*`/mbedTLS calls reachable from the GATT write handler, and what the `crypto` shell command touches.
4. **Command table, probed on hardware:** a table of opcode → request → response → "works / no reply / effect", like `refs/roopen219__plaude-archiver/DEVICE_OPERATIONS.md`. Only the session that owns the device does this.
5. **Payload format:** Opus frame size, TOC byte, sample rate and channels, Ogg or raw. Verify by decoding with ffmpeg.
6. **"Checked vs not checked" section at the end.** AIshihzong's tag discipline applied: every claim cites a firmware address, a capture frame or a decompiled class.

## 5. Minimal toolchain for nemesis (light installs only)

Per `/Users/zeus/hub/pendant/CLAUDE.md` work split: full Ghidra auto-analysis, MCP-driven RE sessions and FID/BSim builds belong on **hyperion**. Install the same Ghidra + GhidraSVD + pyghidra-mcp stack there. Nemesis keeps only quick looks (imgtool, objdump, string and UUID scans) and BLE capture, which needs the device and phone at the desk.


| Need | Tool | Install | Size / cost |
|---|---|---|---|
| Disassembly / decompilation | Ghidra 12.1.3 + openjdk@21 | **already installed** (`brew`) | – |
| Peripheral names | GhidraSVD 12.1.3 zip + `nrf5340_application.svd` | Ghidra → File → Install Extensions; `curl` the SVD from nordicsemi/nrfx | < 5 MB |
| Agent ↔ Ghidra | pyghidra-mcp | `uv tool install pyghidra-mcp` (needs `GHIDRA_INSTALL_DIR=/opt/homebrew/Cellar/ghidra/12.1.3/libexec`) | small |
| MCUboot | imgtool | `uvx imgtool dumpinfo …` (no install) | small |
| Quick ARM disassembly | arm-none-eabi binutils | **already installed** (`/opt/homebrew/bin/arm-none-eabi-objdump`) | – |
| BLE capture | PacketLogger (Additional Tools for Xcode) + iOS Bluetooth profile | Apple developer downloads; Xcode is already installed | small |
| Capture viewing / scripting | tshark (`brew install wireshark`) | optional | ~100 MB |
| BLE client / probe | bleak (Python) | `uv` project-local | small |

**Not on nemesis:**

- NCS/west workspace builds for FID/BSim reference ELFs: several GB and long builds. Put them on hyperion, per `nemesis-no-heavy-work`.
- REA / `rea-agents` (Node, plus it pulls JADX and Ghidra wrappers; no proven benefit).
- IDA, Binary Ninja (paid), binwalk/unblob (not needed yet), Docker REA images.

**Hardware worth buying later:** an nRF52840 Dongle for the sniffer, and an SWD probe (J-Link EDU Mini or a CMSIS-DAP) for recovery. The a6000 case recovered a bricked device over SWD; check APPROTECT state before relying on it.

## Sources

- `refs/AIshihzong__awesome-reverse-engineer-anything/README.md` ("Does REA help? The evidence", "Related MCP reverse-engineering tools", "Legal and controversy"), `docs/what-is-rea.md`, `docs/is-it-rea.md`, `docs/by-app.md` (a6000 row).
- `refs/jammyfu__reverse-engineering-atlas/README.md` (sections `atlas-protocol`, `atlas-firmware`, `atlas-tooling`), `SKILL_MAP.md`.
- `refs/git-sanbu__awesome-rea/README.en.md`, `cases/picoprint.md`, `cases/icsee-localmod.md`.
- `refs/smartworldarafath__REA_Skill/AGENTS.md`, `CLAUDE.md`, `.mcp.json`, `install.sh`, `skills/rea-core/rea-firmware-iot-extension/SKILL.md`, `skills/wireless/offensive-bluetooth-ble/SKILL.md`, `understand-anything-plugin/hooks/`.
- `refs/roopen219__plaude-archiver/PLAUD_NOTE_PRO_PROTOCOL.md`, `DEVICE_OPERATIONS.md`, `README.md`.
- `refs/axAilotl__limitless-pendant-firmware/usb-shell-dumps/pendant-1.1.5-signed-app.manifest.json` and the `.bin` next to it (scanned locally).
- GitHub API, 2026-12-17:
  - Topic search `topic:reverse-engineer-anything`.
  - Repo metadata and releases for GhidraSVD (v0.7.1, has a 12.1.3 asset), GhidraMCP (2.0, README says 12.1.4), ReVa (v7.3.2), pyghidra-mcp (v0.3.0) and nordicsemi/nrfx (SVD paths).
  - `nrfconnect/sdk-nrf` lookup of commit `3758bcbfa5cd`: not found.
