# GOAL — own the Limitless Pendant firmware, purely through software

Status: **WIN STATE 3 ACHIEVED** (app + net cores owned; local audio, BLE audio transport, Wi-Fi STA/DHCP/UDP hardware-verified) · updated 2026-12-18 · owner's own device · local-only · no probe/SWD.

## The goal (top line)

**Make the Limitless Pendant run our own firmware persistently, with no hardware
probe or hardware modification.**

Win state, in order:

1. **Persistent custom control of the app core** — **ACHIEVED 2026-12-18**: our
   app boots from internal flash across reset.
2. **Own the loader / trust root** — **ACHIEVED 2026-12-18**: stock MCUboot at
   `0x0–0x13FFF` replaced over USB by our loader (`build/custom-fw`, our ECDSA key)
   which validates and boots our signed app at `0x14000`.
3. **Own the rest of the device** — **ACHIEVED 2026-12-18**: app-side retention
   recovery trigger, own net-core image + app/net-core IPC/recovery policy, local
   PDM microphone capture, live Opus 1.6.1 fixed-point encoding, durable
   OPNDOP1 segment framing/storage, RFC 9180 HPKE sealing of stored segments,
   live local protobuf-framed streaming over USB, stored-page
   FlashPage/StorageBufferMsg protobuf sync over USB, nRF7002 full system/STA
   driver + WPA2 supplicant + internal-flash 96 KiB RPU firmware partition, AND
   net-core HCI controller + app BLE GATT transport with stock
   `BLEMessageFromPendantToNative` envelope framing and
   `StorageBufferMsg`/`RealTimeAudioData` audio protobufs are implemented and
   hardware-verified. The final required transport evidence is also done:
   `wlansta` associated to a real WPA2 AP, obtained `192.168.1.36` via DHCPv4,
   and `wlanudp` completed a bidirectional host echo over IPv4/UDP
   (`docs/evidence/device-wifi-sta-udp-2026-12-18.md`). Remaining optional
   hardening (not required for win state 3): Wi-Fi credential persistence,
   BLE SMP bonding/encryption, recipient-key enrollment UX, and HPKE→stock
   `EncryptedBytes` mapping.

The software-only pre-lock bridge was **zcbor recursion → idle exception-frame
hijack → SRAM shellcode → NVMC loader rewrite**, proven in Renode/Unicorn and then
executed on the device over serial recovery. See
`docs/evidence/device-owned-2026-12-18.md` and
`docs/zcbor-idle-hijack-exploit.md`.

## Definition of done (evidence only; no hand-waving)

- [x] **Primitive proven offline** against the real stock loader
      (`dumps/flash/app_00000000-00100000.bin` bytes `0x0–0x13FFF`, sha256
      `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`) in
      Renode/Unicorn/host harness: exact crafted input, PC, address, write/control
      result recorded (`docs/zcbor-idle-hijack-exploit.md`,
      `docs/adversarial-verify-idle-frame-exploit-2026-12-18.md`).
- [x] **Pre-lock reachability** traced: primitive runs before
      `fprotect_area(0, 0x14000)` (serial recovery never reaches the lock).
- [x] **Payload staging** defined: composite blob in app slot 5 (signed app +
      staged loader), pre-lock SRAM shellcode verifies CRCs, copies loader to SRAM,
      erases/programs `0x0–0x13FFF` via NVMC, verifies readback, resets
      (`docs/prelock-exploit-payload-plan.md`, `build/exploit-payload/`).
- [x] **Hardware confirmation** by the main session only, stepwise and logged over
      USB: after reset the pendant boots our loader / our signed app
      (`docs/evidence/device-owned-2026-12-18.md`; USB `2FE3:0111`, product
      `Pendant Own App`, `PENDANT_OWN_APP` banner + `uart:~$` shell).
- [x] Every dead end recorded with files/addresses/lines so it is not re-tested.

## Hard constraints

- **No hardware**: no SWD probe, no flashing hardware, no glitcher, no PCB/voltage
  mods. Pure software over USB shell, USB serial recovery, app/network behaviour.
- **Local only**: all RE, builds, emulators, fuzzers, web/API fetches run on this
  laptop. No cloud/remote agents.
- **One device client at a time**: `PendantShell` holds
  `/tmp/pendant-shell-<port>.lock`; device currently enumerates at
  `/dev/cu.usbmodem1101` (pass `--port /dev/cu.usbmodem1101`). Subagents never
  touch the device; only the main session does.
- **Device safety**: read-only safe commands by default. Destructive shell commands
  (`flash erase*`, `ftl clear/write*`, `storage clear/erase/full`, `mcuboot
  erase/request_upgrade`, `mcuboot_info erase_*`, `crypto gen_keys`, `config reset`,
  `settings write/delete`, `dev unpair/shipping_mode/reset`, `devmem` writes) need
  explicit owner go and backup first. No loader-writing hardware test until offline
  proof exists.
- **Never publish vendor binaries/dumps**; `refs/` and `dumps/` are gitignored.
- **Model rule**: every new subagent MUST use `opencode-go/deepseek-v4.1-flash`.

## Current position (what is actually true now)

### Proven / already built
- **Pre-lock window exists**: `main` checks recovery → `boot_go()` →
  `fprotect_area(0, 0x14000)` (`0x692–0x698`, impl `0x7864`, error string `0x10E63`)
  → jump to app. Serial recovery enters earlier and never returns. Reset SPU
  `FLASHREGION` PERM is `0x17` (writable); after lock loader regions are `0x115`
  (WRITE=0, LOCK=1 until reset). Image validation, USB serial recovery and overwrite
  copy all run **pre-lock**.
- **Stock loader config pinned**: MCUboot `v2.0.99-ncs1` era,
  `MCUBOOT_OVERWRITE_ONLY` + `OVERWRITE_ONLY_FAST` (not swap), `VALIDATE_PRIMARY_SLOT`,
  `DOWNGRADE_PREVENTION`, direct serial upload, ECDSA-P256/TinyCrypt (`uECC_verify
  0xc184` at `0xa24`), SHA-256, no encryption, `BOOT_MAX_IMG_SECTORS=256`. Loader
  code ends `0x11E54`; vendor SPKI at `0x1125F`.
- **Flash map decoded** (16 B records at `0x109A8`): loader ID1 internal
  `0/0x14000`; app primary ID5 `0x14000/0xEC000`; app secondary ID3 NAND
  `0x10000/0xEC000`; net primary ID2 RAM `0/0x40000`; net secondary ID9 NAND
  `0xFC000/0x40000`; direct upload map `{5,5,3,2,9}` (bounded 0..4).
- **App-side primitives proven** (tethered): arbitrary RAM code via USB shell
  `devmem`, resident Zephyr thread, RPC mailbox. App is secure-privileged but
  cannot write loader while running (SPU locked); can write its own slot/trailers,
  NAND/FTL, reset.
- **Own firmware built offline** (`build/custom-fw`): overwrite-only/single-slot
  MCUboot loader **53,672 B** (fits `0x0–0x13FFF`, 28,248 B headroom), our signed app
  **28,662 B** at `0x14000`, fresh EC-P256 key (`keys/custom-app-ec256.pem`),
  `imgtool verify` passes. Exact stock partition geometry.
- **Offline proof harness and targets**:
  - `sim/pendant-prelock-harness.resc` — real stock loader in Renode, NVMC + SPU
    logging, 0x0–0x13FFF write watchpoint; direct-call `fprotect_area` PASS.
  - `sim/pendant-h1-fakemap.resc` — fake `flash_map` + fake device API → SRAM
    payload indirect calls (`api+12` etc.) PASS with zero lock events.
  - `sim/pendant-h2-page4-fakemap.resc` — fake map redirects real flash ops to
    loader page 4 `0x10000–0x14000` PASS.
  - `sim/pendant-prelock-ramtarget-timer.resc` — timer `expiry_fn 0x20002338`
    → payload `0x20060000` (`blx r3` at `0xAEEE`) PASS.
  - `sim/pendant-prelock-ramtarget-bootuf.resc` — `boot_uf 0x20005810` → call at
    `0x3AEA` → payload PASS.
  - `sim/pendant-prelock-ramtarget-flashmap.resc` — fake area `fa_off=0` →
    NVMC erase/write at `addr=0x0` PASS.
  - `build/b0n-harness/` — Unicorn B0N emulator/fuzzer, 369 cases PASS.
  - `build/re-venv` — Unicorn 2.1.4, Capstone, pyelftools, z3; plus Ghidra 12.1.3,
    rizin 0.9.1, AFL++ 5.03c, qemu-system-arm, NCS v3.4 toolchain/imgtool.
- **Device read-only baselines captured**:
  `docs/evidence/device-baseline-2026-12-17.md` and
  `docs/evidence/device-register-snapshot-2026-12-18.md` — fw `1.1.5 0e21a768aec0`,
  Zephyr `3.5.99`, VTOR `0x14200`, `EXTDOMAIN[0]=0x12`, `FLASHREGION[0..4]=0x115`,
  `RAMREGION[0]=0x104`, `FORCEOFF=0`; resident `rpc`/`ours` threads present.

### PRE-LOCK CHAIN — zcbor recursion → idle context hijack → NVMC loader rewrite (PROVEN + EXECUTED)

- **Offline proof:** `docs/zcbor-idle-hijack-exploit.md` (Renode full stock boot,
  real serial framing, real `boot_serial_input`/`bs_upload`/`zcbor_any_skip`,
  real `bs_reset` → `k_sleep` → `PendSV` idle restore → shellcode) and
  `docs/adversarial-verify-idle-frame-exploit-2026-12-18.md` (independent check;
  falsified the earlier idle-initial-frame premise: stock boot runs a pre-main
  `k_sleep`, so idle has already run).
- **Stock `CONFIG_BOOT_SERIAL_MAX_RECEIVE_SIZE` = `0x1000` (4096)** confirmed from
  binary (`boot_serial_start 0x447A` `4097-off`, `off==0x1001`;
  `boot_serial_in_dec` `dlen=4097-off`), correcting older `0x400` docs.
- **Primitive:** crafted image-upload CBOR (`bs_upload 0x3BCC` →
  `zcbor_map_decode_bulk 0xD1BA` → recursive `zcbor_any_skip 0xE594`, 0x50 B/level,
  depth-122 frame at `0x2004D040`) overwrites the idle thread's live saved
  exception context; a reset frame reaches `bs_reset` → `k_sleep` and scheduler
  restore; a crafted `value` local overwrites the idle scheduler slots
  (`0x2004D048/D04C`) with attacker-controlled PC/xPSR or saved return values.
- **Hardware-discovered layout:** real idle in serial recovery is suspended from
  idle-loop `SP=0x2004D050` (hardware frame base `0x2004D030`, PC slot
  `0x2004D048`, xPSR slot `0x2004D04C`), not `0x2004D040` (initial) or
  `0x2004D028` (WFI-return). Diagnostic payload ran ~11 s on hardware before its
  deliberate `AIRCR` reset, confirming pre-lock SRAM shellcode execution.
- **Payload/staging:** `docs/prelock-exploit-payload-plan.md` +
  `build/exploit-payload/`; composite blob in app slot 5 (signed app at `0x14000`,
  staged loader at area-5 offset `0x17000`/flash `0x2B000`), uploaded as recovery
  image 0 in 3,081 chunks. Shellcode verifies both CRCs, copies loader to SRAM,
  erases 20 × 4 KiB NVMC pages, programs 13,418 words, verifies readback, resets;
  Unicorn negative tests cover corrupt/incomplete staging and readback mismatch.
- **Hardware execution (2026-12-18):** stock MCUboot `0x0–0x13FFF` replaced over
  USB; device re-enumerated as `Pendant Own App` (`2FE3:0111`), booted our signed
  app at `0x14000`, printed `PENDANT_OWN_APP boot: usb_enable=0` /
  `alive at 1 ms`, and exposes a Zephyr USB CDC shell. Evidence:
  `docs/evidence/device-owned-2026-12-18.md`.

### Dead ends / ruled out (evidence kept in docs)
- Swap-resume CVEs `CVE-2026-16666/16665` — stock has no swap code.
- Direct serial parser/CBOR memory corruption; image/TLV/ECDSA memory bugs.
- `OVERWRITE_ONLY_FAST` copy math/bounds; dependency-TLV unvalidated-copy gap is
  DoS only; NSIB redirect/old PCD block not compiled (`PM_S1_ADDRESS` absent).
- Serial tail overflow `96110a06` — no stock flash area has align >8 (all 1 or 4).
- Net-core angle: app soft reset force-OFFs net core; during image-3 PCD COPY only
  stock **B0N** runs Secure pre-lock, not attacker net code; attacker net app only
  starts post-lock after loader lock, and its `.data`/`.bss` writes are wiped on
  reset. B0N static+dynamic audit: COPY is bounds-safe for writes/PC; findings are
  SRAM OOB read into net flash (info leak), latent `pcd_find_fw_version` memcpy
  (needs PCD tamper), and a NULL-deref DoS. Tidy-race net app runs NonSecure.
- Non-MCUboot routes (UICR/NVMC, SRAM retention without uninit, DMA/Wi-Fi, errata,
  vendor older app) — no loader write/unlock.
- Public CVE/commit/advisory sweeps and full GitHub `gh` API mining — no new
  applicable loader-write or auth-bypass bug (report:
  `build/gh-search/REPORT-gh-mining-2026-12-18.md`).
- `.noinit` stack-spray composition — confirmed in Renode that attacker net-app
  heap spray at `0x2004f6b8/bc`/`0x2004f6a8/ac/9f` controls `bs_upload`
  `img_chunk_data` and `bs_set` `img_hash`/`confirm` across soft reset + recovery
  (`build/uninit-spray/`). Strongest effects remain bounded: write attacker SRAM
  into slot areas 5/3/2/9 (never loader area1), 32-byte `memcmp` read / pending-test
  bool, or fault/DoS; no loader write, control-flow hijack, or signature bypass.
  Also corrected: stock `pcd_version_cmp_net` initializes version=0 — no uninit
  version oracle.
- App-crafted raw NAND/Dhara metadata chain — app RAM code **can** call raw SPI-NAND
  program/erase directly (`spi@a000 0x76E90`, `nand_flash@0 0x76EA4`, raw prog
  `0x7408C`, erase `0x74172`; spare/OOB bytes 0x1000–0x10FF writable; shell
  `flash page write` only writes repeated byte, so custom thread required).
  Loader pre-lock Dhara resume/read/recovery is memory-safe against attacker
  metadata: all indices/pages bounded <0x20000, metadata offset ≤2000+132, trace
  depth 32, no metadata function pointers. Latent raw-copy dest bug `0xFB1A`
  unreachable (dst=`j->head` bounded); stale `*err` bug is logic/DoS only;
  overflow-prone `flash_area_*` check has no stock caller with huge off/len.
  Strongest concrete side effect: checkpoint `bb_current/bb_last` →
  `dhara_map_capacity` → NAND `pages_count` → truncated secondary sector count;
  post-copy secondary erase then reads OOB 8 B before sector buffer and performs
  a NAND-only erase/DoS (never loader/internal flash write, no PC control). No
  loader escalation found.
- PCD `READ_VERSION` unchecked-memcpy reachability — **blocked in stock** (high
  confidence). Only PCD field writer is loader `0x78f8` (all four fields at
  `0x7918–0x791e`), and the only READ_VERSION caller is `pcd_version_cmp_net`
  (`0x7b18`) with literal `len=4`, `data=&version` stack; FORCEOFF is held before
  writes and released after. B0N READ_VERSION/COPY paths never call `bl_boot`,
  only spin/return (net app starts only in a later post-lock default run). Stock
  app has no PCD writers/callers/magic constants; SPU `RAMREGION[0]=0x104`
  (WRITE=0, LOCK=1) blocks app/net-core writes post-lock. Stale/soft-reset/System
  OFF states never yield `{magic=READ_VERSION, len>4}`. Latent memcpy (saved LR at
  `sp+0x201c`) becomes pre-lock PC control only if an independent PCD-block writer
  or `len>4` caller exists; NCS test-only caller passes len=32778, production
  caller passes 4. Stock quirk: it reads secondary offset from `hdr+4`
  (`ih_load_addr`) not `ih_hdr_size+protect_tlv_size`, affecting only version scan.
- Web audit of untouched Limitless firmware artifacts
  (`build/web-firmware-research/REPORT-stock-artifact-web-audit-2026-12-18.md`):
  local archive has 1.0.1/1.1.0/1.1.5/1.1.9/1.1.20 release+dev OTA; release/dev
  payloads identical apart from ~96–101 B signature/keyhash/DER; only factory 1.1.0
  and factory 1.0.1 partial carry the full Wi-Fi/nRF700x stack (OTA images do not);
  loaders 1.0.1 release=`bd35f61d…`, 1.0.1 dev differs 64 B, 1.1.5/1.1.20 extent
  `0x11EB4` SPKI `0x112BF`; B0N and all six net-app payloads byte-identical across
  versions. Web: Internet Archive has only exact 1.1.20 mirror (no new content),
  Reddit "flashed Omi firmware" claim has no artifact/method and is app-side
  confusion, FCC exhibits no firmware/keys, no leaked keys/older/newer loader/debug/
  factory firmware found; `3758bcbfa5cd` = public NCS 2.6.1 build.
- Stock loader auth-logic audit (`docs/auth-validation-audit-2026-12-18.md`,
  `build/fuzz-mcuboot/validate_audit/`) — **no signature/keyhash/TLV bypass found**
  across 46 tested logical variants + instruction-level stock match. Missing
  sig/hash fail closed (`FIH_SUCCESS` exact checks); `bootutil_verify_sig` requires
  `uECC_verify == 1`; image1 primary hook-skip is unreachable (image0 area5 only);
  overwrite copy revalidates primary at `0x13fc`; dependency-TLV pre-validation
  gap remains DoS only. Non-escalating defects: KEYHASH accepts zero/true-prefix
  lengths (single key so no impact), DER parser ignores trailing/short seq
  (ECDSA math still enforced), TLV payload may extend past `tlv_end` (still
  cryptographically checked), wrapped header arithmetic returns validator success
  but `boot_is_header_valid` rejects. FIH is profile-off (no fault hardening), not a
  software bypass.
- Web research adjacent nRF5340 pendant/MCU work
  (`build/web-firmware-research/REPORT-web-firmware-research-2026-12-18.md`) — no
  new public loader-unlock, own-signed-app, APPROTECT or SPU bypass for Limitless
  1.1.5; no new firmware/factory dump/key/vendor secret. Only notable lead is
  NDSS 2026 multi-CPU paper (`scy-phy/multicpu-pitfalls`): compromised net core can
  overwrite app-core function pointer in Zephyr sample — not loader unlock (post-lock;
  SPU lock + per-boot ECDSA); stock already allows arbitrary net firmware via image3.
  Nordic DevZone user `responsible_duck` has early NCS 2.6.1 Limitless Pendant V1
  DTS/config snippets (no keys/binaries; early config not final retail). FI leads
  (WICCON nRF52810 APPROTECT bypass, TCHES erase-suppression) have no nRF5340 PoC;
  SF Standard/Omi “firmware flashed” claim has no technical artifact (app pairing
  confusion). No device interaction.

- Full backup-dump deep RE (`docs/backup-dump-re-full.md`) — exact carving: loader
  `0x0–0x11E53`, app `0x14000–0x93D42` (`fw_info 0x14400`, TLV `0x93CAC`), stale
  `0x94000–0xF23D2`, erased `0xF23D3–0xFFFEF`, trailer `0xFFFF0–0xFFFFF`; no
  hidden partitions/secrets/NVS/PEM/keys (only public SPKI at `0x1125F`; UICR key
  slots all `0xDEADDEAD`). **BLE SMP is statically unauthenticated** (plain-write
  attr `0x9298C`, callback `0x37654` no security check) and mcumgr img/os groups
  are linked: untethered BLE path can stage image 0/1 in NAND areas 3/9 and reach
  the known image3→PCD/hash-only-B0N net-core path (reset still needed; own
  app/loader still blocked by ECDSA/SPU). **Stale tail is a signed factory full-Wi-Fi
  1.0.1 build** (910,291 B, nRF7002/wpa_supplicant/HTTP/WS/wifi_cred), and a full
  signed factory 1.1.0 Wi-Fi image already exists in `refs/.../recovery/` — usable
  via recovery downgrade (contradicts docs' “Wi-Fi requires rebuild”; refs report
  Wi-Fi association still failed on tested units). `mcuboot erase <area_id>` shell
  wrapper `0x4166C→0x708D8` can erase whole areas incl. loader area1 (SPU-blocked),
  app primary 5, trailer area10, RAM2, NAND; `confirm/request_upgrade` set next-boot
  state; no loader write. Tag 1 `SetManufacturingMode` only RAM byte `0x20014FAB`;
  tag 4 `AddWifiCredentials` is log-only stub; hidden `pendant_settings` no-op.
- Web research OTA/cloud/firmware infrastructure
  (`build/web-firmware-research/REPORT-ota-infra-web-2026-12-18.md`) — no new
  firmware artifacts/manifests/keys/endpoints/auth weakness. New public version
  attestation: `nbramia/pendant/docs/protocol.md` says verified on fw **1.1.4**
  and **1.1.11**; 1.1.4 was an unarchived older-than-1.1.5 gap and 1.1.11 was
  previously unknown (no hashes/images). If a release-signed 1.1.4 image is ever
  recovered from an owner device, it's an older vendor-signed downgrade candidate
  (Wi-Fi stack presence unknown). CT logs show no firmware/ota/update host
  (`download.limitless.ai` desktop only); consumer update is mobile-app BLE only,
  turns pendant off, <5 min, low-battery warning; solid red = recovery mode.
  TechCrunch notes Leviathan Security third-party audit; no public report/scope/
  bug bounty found. Internet Archive 1.1.20 mirror matches local prod/dev MD5.

- Vendor NAND/FTL dynamic audit (Unicorn harness `build/nand-audit/uc_nand.py`,
  targeted 91 cases + 800 structure-aware fuzz + host ASAN/libFuzzer 1M+ execs):
  **no pre-lock OOB write, arbitrary write, or control-flow hijack**; zero writes to
  loader/internal flash across runs, no NAND-derived pointers/function pointers.
  New DoS findings: `dhara_nand_read` wrapper `0x965C` on raw error `-7` writes
  `2` to address `0x0` via NULL `err` from `find_checkblock` during journal resume
  (`0xE8FA`/`0xEC9E`) — plain CPU store, NVMC read-only, pre-lock fault/DoS only;
  malformed checkpoint header `tail=24/head=16` causes full-chip sync sweep
  (124,942 page reads + 16 programs for one write) → hang/watchdog DoS; stale
  `*err`/`my_err` can corrupt metadata or disclose stale stack bytes to NAND;
  crafted `bb_*` drives `pages_count` to 0/garbage → sector-count anomalies/DoS.
  Latent raw copy destination, flash_area overflow, Dhara bounds all unreachable.
  Host ASAN/libFuzzer found no Dhara memory bug.
- Pre-lock interrupt/fault race audit (`docs/prelock-async-exception-audit.md`) —
  no validation/lock-order bypass via faults/NMI/IRQ/timer/stack-spray. Faults
  route to fatal reset (`SYSRESETREQ`), never resume/hijack; SysTick disabled;
  only 6 external IRQs active; `.noinit` retains only stacks/USB slabs/CDC rings,
  async object pointers live in `.data`/`.bss` (reloaded/zeroed), no stale async
  pointer reads found. All `fprotect_area` errors/faults/WDT reset revalidate and
  reapply lock. Only narrow PCD EXTDOMAIN timer race → net-core DoS; conditional
  retained POWER/USBREG early null-call is DoS only. No app-core unlock.
- App firmware privileged/update-path audit (`docs/app-priv-paths-audit-2026-12-18.md`)
  — no hidden factory/test/unlock command or loader write. App has unauthenticated
  BLE mcumgr `img_mgmt state write` → trailer writes on slots {5,3,2,9} (area9
  `0x13BFF0/13BFE8/13BFD8`), `img_mgmt upload` unsigned app-side with advisory SHA,
  and OS group for reset → untethered BLE staging/downgrade path, but loader ECDSA
  still blocks own app/loader and net app only starts post-lock. App sets
  EXTDOMAIN[0] Secure (`0x50003440`, `0x36148`/`0x442D0`) but never touches
  FLASHREGION/RAMREGION/fprotect/UICC. `mcuboot erase` app table IDs lack 2/8; ID1
  loader SPU-blocked. Trailer offsets exact. No secrets/signing keys. No new
  loader-unlock primitive.

## Hardware state (2026-12-18) — APPCORE OWNED

- **Loader:** our 53,672 B custom MCUboot at `0x0–0x13FFF` (sha256
  `fee2b4dc…d010`, our fresh local EC-P256 key). Stock loader replaced on-device.
- **App:** our 822,607 B signed app at `0x14000` (sha256
  `b385251b…ae6`; raw 822,456 B sha256 `019eaae2…c8cb`), USB CDC shell, VID:PID `2FE3:0111`,
  product `Pendant Own App`, manufacturer `Pendant Local`. On
  `/dev/cu.usbmodem1101` (serial `CEEC651DF709FDA6`), boot banner
  `PENDANT_OWN_APP boot: usb_enable=0`, `uart:~$` shell answers (`help`:
  kernel/recovery/netstatus/netupdate/micaudio/micaudio_opus/micsegment/micstream/micsync/wlanscan/wlansta/wlanstatus/wlanudp/wlanpatch/blestatus/blesend/bleadv/...).
  Shell `recovery` command enters our loader recovery `2FE3:0110`
  (`docs/evidence/device-recovery-trigger-2026-12-18.md`); app startup reserves
  SRAM `0x20000000..0x20001FFF` for PCD, configures SPU EXTDOMAIN Secure / PCD
  RAM RWX, releases net-core FORCEOFF, waits for `NET1` heartbeat and reflashes the
  embedded net image via PCD if missing. Local PDM microphone capture (CLK P0.04,
  DIN P0.05, power enable P1.01, PCLK32M_HFXO 1.280 MHz, 16 kHz/16-bit mono) is
  available via shell `micaudio [ms]` with safe rail/clock stop+scrub; hardware
  output nonzero samples/RMS verified (`docs/evidence/device-local-audio-2026-12-18.md`).
  Live PDM → Opus 1.6.1 fixed-point encoding is available via shell
  `micaudio_opus [ms] [celt|voip] [dump]` (default CELT low-delay, 16 kHz mono,
  24 kbit/s CBR, 60-byte packets, ~13.8 ms/frame); host libopus decoded all 10
  packets of a 200 ms capture to 3200 samples with matching packet hash
  (`docs/evidence/device-audio-opus-2026-12-18.md`). `micsegment [ms] | list |
  read <seq> [dump]` builds OPNDOP1 v1 segments (80-byte header + 60-byte packet
  records + lookahead flush packet) and stores them durably in the app-only
  internal-flash `pendant_storage` partition — originally `0x90000..0xFFFFF`
  (56 × 8 KiB slots), now relocated to `0xDE000..0xE8000` (5 × 8 KiB slots)
  for the BLE+system/STA app layout (CRC-protected commit header + readback
  verification); `seq=1` (828 B) and
  `seq=2` (6,948 B) survived `kernel reboot`, host libopus decoded the stored
  segment to exactly 3,200 trimmed samples with matching CRC
  (`docs/evidence/device-audio-segment-store-2026-12-18.md`). `micsegment seal
  <seq> <pubkey_hex>` builds an `OPNDES1` binding header + 161-byte HPKE info and
  seals a stored segment with the vendored RFC 9180 P-256/HKDF-SHA256/AES-256-GCM
  PSA sender; encrypted `kind=2` records persisted across reboot, and host HPKE
  open recovered the exact original 828-byte `OPNDOP1` payload (host libopus
  decoded 3,200 trimmed samples, ciphertext did not contain `OPNDOP1`)
  (`docs/evidence/device-audio-hpke-encryption-2026-12-18.md`). `micstream
  [ms]` streams live Opus packets over USB as stock-schema `PendantAllMsg`
  field 9 `RealTimeAudioData` protobuf frames (stream_id=1, indices/ts_ms/
  opus_packet/frame_sizes=[320]) using a bounded worker-to-shell queue; a 1000 ms
  capture sent 50/50 frames with ~20.1 ms receive spacing and host generated
  protobuf + libopus decoded 16,000 samples
  (`docs/evidence/device-audio-stream-protobuf-2026-12-18.md`). `micsync [seq]`
  serializes stored plaintext `OPNDOP1` segments as stock-schema
  `PendantAllMsg.storage_buffer` wrapping `FlashPage`/`Chunk`/`PendantAudioData`
  with storage-session start/stop markers and one audio chunk per stored packet;
  all 3 plaintext pages (123 packets) parsed with the generated bindings,
  seq1 packets matched the stored OPNDOP1 byte-for-byte, and host libopus decoded
  39,360 samples (`docs/evidence/device-audio-flashpage-sync-2026-12-18.md`).
  App-only WLAN overlay defines the nRF7002 DK-standard QSPI/control pins
  (SCK P0.17, IO0-3 P0.13-16, CSN P0.18, BUCKEN P0.12, IOVDD P0.31, HOST_IRQ
  P0.23) and `wlanprobe` runs NCS `NRF70_BUSLIB` power→QSPI→RPU wake→register
  probe→power-off: `init=0 qspi=0 enable=0`, `rdsr0=0x42`, all six sysbus
  registers match nRF7002 defaults, `powered_off=1`
  (`docs/evidence/device-wifi-nrf7002-probe-2026-12-18.md`). Scan-only
  `nrf_wifi` driver + `scan_only/nrf70.bin` RPU patch + `wlan0` offloaded
  interface were previously verified via `wlanscan` returning 10-15 real
  2.4/5 GHz BSSes per run (`docs/evidence/device-wifi-nrf7002-scan-2026-12-18.md`).
  Now upgraded to **full system/STA mode**: `SB_CONFIG_WIFI_NRF70_SYSTEM_MODE=y`
  + `SB_CONFIG_WIFI_PATCHES_EXT_FLASH_STORE=y`, WPA2-Personal supplicant
  (hostap/PSA, WPA3/legacy-crypto/debug stripped), native IPv4/UDP/DHCP/sockets,
  and `nrf70_fw_ext` reading the 87,522 B system-mode `default/nrf70.bin` patch
  from a dedicated 96 KiB internal-flash partition `0xE8000..0x100000` in 4 KiB
  chunks (local NCS `Kconfig.mcuboot` fix keeps `MCUBOOT_MODE_SINGLE_APP` with
  updateable images=1; loader unchanged `fee2b4dc…d010`). Host
  `upload_wlan_patch.py` wrote the vendor patch over USB shell (`wlanpatch`)
  with on-device CRC32 `0x18a75d64`, header `sig=0xdead1eaf images=4 len=87470
  version=0x01020e09`, persisted across `kernel reboot cold`. After reboot the
  system-mode driver loaded the patch and `wlanscan` returned 12 real BSSes with
  `scan_status=0 scan_done=1 wait_rc=0 rc=0`; `wlanstatus` returned
  `probe_rc=0 state=0` (`docs/evidence/device-wifi-nrf7002-sta-2026-12-18.md`).
  Implemented commands: `wlanpatch info|erase|write|crc`, `wlansta <ssid> [psk]`,
  `wlanstatus`, `wlanudp <ip> <port> <payload>`. **Final STA/DHCP/UDP hardware
  verification (2026-12-18):** with the owner-provided test AP, `wlansta` after
  the polling fix reported `WLANSTA_CONNECT_RESULT wait_rc=0 done=1 status=9
  connected=1`, `WLANSTA_DHCP wait_rc=0 bound=1 ip=192.168.1.36`,
  `WLANSTA_DONE ok=1 stage=dhcp ssid=Airtel_kush_8093 ip=192.168.1.36`
  (`wlanstatus` state=9, chan=40, rssi=-54, sec=1). Host UDP responder at
  `192.168.1.15:39000` received `pendant-wifi-udp-echo-2` from
  `192.168.1.36:60815` and `wlanudp` returned `sent=23 poll_rc=1 recv=28
  reply=ECHO:pendant-wifi-udp-echo-2 rc=0`
  (`docs/evidence/device-wifi-sta-udp-2026-12-18.md`; logs
  `wifi-sta-udp-final-2026-12-18.log`,
  `wifi-udp-reboot-regression-2026-12-18.log`). Note: the NCS hostap
  connect-result event was not received by the app callback, so `wlansta` now
  polls real `WIFI_IFACE_STATUS` + preferred IPv4 instead; credentials are not
  persisted across reboot.
- **BLE GATT transport + stock audio envelope — DONE + hardware-verified
  (2026-12-18):** own 126,244 B B0N-signed net-core HCI controller
  (`build/custom-ble-net`, built from NCS `hci_ipc`, own net key; offline B0N
  PCD-copy emulator `spin_copy_success/DONE`) is embedded in the app and
  auto-flashed via PCD (`NET1` heartbeat at shared SRAM `0x2007EFF0`,
  `pcd=0xf103ce5d`). App host (`CONFIG_BT=y`, peripheral, stock Limitless
  service UUIDs `632de001`/`632de002`/`632de003`, advertised name `Pendant`,
  fixed random static address `F6:CE:36:12:34:56`, open write/notify GATT,
  `blestatus`/`blesend`/`bleadv`) coexists with Wi-Fi system/STA. Stock BLE
  framing is implemented in `build/custom-fw/src/src/ble.c`: incoming
  `BLEMessageFromNativeToPendant` fragments are reassembled into
  `ServerCommandMsg` (request_id/SetCurrentTime/DownloadFlashPages/
  DeleteFlashPage parsed), and outgoing messages are fragmented
  `BLEMessageFromPendantToNative` envelopes wrapping stock `PendantAllMsg`
  protobufs. `DownloadFlashPages{batch=1,realtime=0}` streams stored plaintext
  segments as `StorageBufferMsg`/flash_page pages; `{realtime=1}` streams live
  Opus frames as `RealTimeAudioData`; `{0,0}` stops. Host `bleak` hardware
  evidence (`docs/evidence/device-ble-proto-audio-2026-12-18.md`): connected
  `Pendant` (UUID `6145FE8C-D5D1-A51B-A2B1-A68ED7961235`), MTU **247**,
  2-fragment command reassembly (`SetDeviceName` 300 B, `rx_frags=8
  rx_cmds=7 rx_errors=0`), one stored page delivered in 6 envelope fragments
  (`raw_len=1164`, `ingest=2 session=1 run=1 seq=1 index=1`, 18 chunks /
  16 valid 60-byte CELT `0xb8` Opus packets, `num_frames=1`), and live
  `RealTimeAudioData` (`stream_id=1`, `first_frame_index=0..12`, `ts_ms`
  ~20 ms spacing, `opus_len=60`, TOC `0xb8`, `frame_sizes=[320]`) with no
  frames after stop. All of this still passed after `kernel reboot cold`,
  alongside `wlanpatch info`, `wlanstatus probe_rc=0`, `wlanscan` real BSSes,
  and `micsync 1`. Final layout: app slot `0x14000..0xDE000` (0xCA000 =
  827,392 B max incl. embedded controller), audio `0xDE000..0xE8000` (0xA000 =
  5 slots), nRF70 patch `0xE8000..0x100000`. Final footprint: **FLASH 824,436 /
  827,226 B (99.66%, 2,790 B free)**, **RAM 448,544 / 450,560 B (99.55%,
  2,016 B free)**; raw app CRC32 `0x69395116` sha256 `c5fe16a5…f981`; signed
  app 824,588 B CRC32 `0xbdb1c870` sha256 `26245304…617a`, `imgtool verify` OK
  (digest `b81f5a5c…1105`), uploaded via loader recovery in 69.8 s
  (`update-app-wifi-udp-2026-12-18.log`), loader unchanged `fee2b4dc…d010`;
  generic `device`/`date`/`devmem`/thread shell commands were disabled to fit
  BLE. Final-app post-reboot BLE envelope test
  (`ble-proto-bleak-test-final-2026-12-18.log`) still passed `BATCH_OK=True`,
  `RT_OK=True`, `RT_AFTER_STOP_MSGS=0`, `FINAL_RC=0`.
- **Net core:** currently our B0N-signed **126,244 B HCI IPC controller** at
  `0x01008800` (`build/custom-ble-net/signed_by_b0_ble.bin`, raw 126,068 B,
  sha256 `c32917dc…c9` / signed `cf380f23…802`) with `NET1` heartbeat at
  `0x2007EFF0` and app startup PCD recovery (`net_flash_embedded`, 128 KiB
  `net_stage`, 20 s wait). The earlier 21,020 B minimal heartbeat net app
  (`build/custom-net`, evidence `docs/evidence/device-net-core-owned-2026-12-18.md`)
  is superseded on-device. Both cores are ours; loader unchanged
  (`fee2b4dc…d010`).
- **Persistence proof:** reset immediately after loader install re-enumerated as
  `Pendant Own App` with no host-side staging; stock `2FE3:0100` recovery is gone.
- **Stage artifacts:** `build/exploit-payload/composite.bin` 172,456 B (sha256
  `32e83e1c…bb4e`), staged loader at area-5 offset `0x1d000` (flash `0x00031000`).
  Full transcript/evidence: `docs/evidence/device-owned-2026-12-18.md`,
  `docs/evidence/device-recovery-trigger-2026-12-18.md`,
  `docs/evidence/device-net-core-owned-2026-12-18.md`,
  `docs/evidence/device-local-audio-2026-12-18.md`.

## Completed offline/deep tasks (evidence kept in docs)

1. **zcbor end-to-end verification** — `docs/zcbor-idle-hijack-exploit.md`,
   `build/zcbor-exploit/` (real stock framing/parser/scheduler; Case A + Case B
   models; universal 291 B tag-free payload).
2. **Independent adversarial verification** — `docs/adversarial-verify-idle-frame-exploit-2026-12-18.md`
   + `docs/evidence/adversarial-idle-frame-verify-2026-12-18/` (found pre-main
   `k_sleep`/idle-already-ran; drove the tag-free payload and hardware layout fix).
3. **Exploit payload/staging design** — `docs/prelock-exploit-payload-plan.md`,
   `build/exploit-payload/` (composite, PIC shellcode, host framing, Unicorn
   NVMC sim, negative tests, failure/recovery analysis).
4. **Vendor app source recovery (codex exec gpt-6.3-astra medium)** —
   `docs/vendor-app-source-recovery.md` (storage/capture page lifecycle,
   state/checkpoint/trim/worker protocol reconstruction; source-level map for the
   next phase).
5. All earlier audits kept: `docs/prelock-async-exception-audit.md`,
   `docs/app-priv-paths-audit-2026-12-18.md`, `docs/auth-validation-audit-2026-12-18.md`,
   `docs/b0n-prelock-audit.md`, `docs/b0n-dynamic-harness.md`,
   `docs/backup-dump-re-full.md`.

## Highest-value next moves (phase 2 — own the rest)

- **Net core / recovery policy — DONE (2026-12-18):** built our own net-core app
  with `fw_info` + own-key validation block, validated with stock B0N emulator,
  added app PCD updater (`netupdate`) + IPC `netstatus` + startup recovery
  (`net_core_init`), flashed over USB via stock B0N PCD, and verified `NET1`
  heartbeat/count across app `kernel reboot`. Evidence:
  `docs/evidence/device-net-core-owned-2026-12-18.md`,
  `docs/evidence/device-local-audio-2026-12-18.md`.
- **App feature surface:** extend our USB-shell app toward local storage/audio/
  config/transport; use the reconstructed vendor source map
  (`docs/vendor-app-source-recovery.md`, `docs/ble-protocol.md`,
  `docs/firmware-re-static.md`) for protocol-compatible pieces where needed.
- **Wi-Fi (nRF7002) — full system/STA driver + internal RPU patch + WPA2
  association + DHCP + local UDP transport DONE (2026-12-18):** `wlanpatch`
  uploads/crcs the 87,522 B system-mode `default/nrf70.bin` patch into internal
  `0xE8000..0x100000`; app auto-loads it in 4 KiB chunks with SHA-256 check.
  `wlanscan` returns real 2.4/5 GHz APs (`scan_status=0 scan_done=1 rc=0`),
  `wlanstatus` returns `probe_rc=0`, and `wlanpatch info` persists across
  reboot. With the owner-provided test AP, `wlansta` now reports
  `WLANSTA_DONE ok=1 ... ip=192.168.1.36` and `wlanudp` completes a
  bidirectional host echo (`sent=23 poll_rc=1 recv=28
  reply=ECHO:pendant-wifi-udp-echo-2 rc=0`)
  (`docs/evidence/device-wifi-sta-udp-2026-12-18.md`,
  `docs/evidence/device-wifi-nrf7002-sta-2026-12-18.md`,
  `docs/evidence/device-wifi-nrf7002-scan-2026-12-18.md`). Wi-Fi credentials
  and association are not persisted across reboot.
- **Local audio — capture + Opus + durable storage + HPKE + live protobuf stream DONE (2026-12-18):**
  PDM capture (`micaudio`), live Opus 1.6.1 fixed-point encoding (`micaudio_opus`,
  CELT low-delay, ~13.8 ms/frame), `OPNDOP1` v1 segment framing, durable
  internal-flash storage (`micsegment`, 56 × 8 KiB slots at `0x90000..0xFFFFF`),
  RFC 9180 HPKE sealing (`micsegment seal`, P-256/HKDF-SHA256/AES-256-GCM via
  PSA, `OPNDES1` `kind=2` encrypted containers), and live USB protobuf streaming
  (`micstream`, stock `PendantAllMsg.real_time_audio_data` schema) are
  hardware-verified, including reboot persistence, host HPKE open, generated
  protobuf parsing, and libopus decode
  (`docs/evidence/device-local-audio-2026-12-18.md`,
  `docs/evidence/device-audio-opus-2026-12-18.md`,
  `docs/evidence/device-audio-segment-store-2026-12-18.md`,
  `docs/evidence/device-audio-hpke-encryption-2026-12-18.md`,
  `docs/evidence/device-audio-stream-protobuf-2026-12-18.md`,
  `docs/evidence/device-audio-flashpage-sync-2026-12-18.md`). BLE GATT
  transport with stock envelope framing and `StorageBufferMsg`/
  `RealTimeAudioData` audio protobufs is implemented and hardware-verified
  (see above); optional future hardening: recipient-key enrollment UX, mapping
  HPKE kind=2 containers to stock AES-GCM `EncryptedBytes`, and encrypted
  BLE SMP bonding (currently the local GATT transport is open).
- **Recovery safety — DONE (2026-12-18):** app shell `recovery` command sets nRF
  GPREGRET1 retention boot-mode and resets; our loader clears it and enters CDC
  recovery `2FE3:0110`. Verified hardware update cycle: old-app devmem+reboot →
  loader recovery → upload new signed app (93,847 B, image 0, 7.9 s) → reset →
  app back as `2FE3:0111`; `recovery` command tested → loader; reset back → app.
  Evidence: `docs/evidence/device-recovery-trigger-2026-12-18.md`; uploader:
  `build/custom-fw/upload_app.py`.
- **Power / heat diagnostics — clean BLE-only power-monitor build (2026-12-18):**
  new gitignored clean build `build/power-fw/src` (C/Zephyr/NCS, no Wi-Fi/RPU
  auto-start, no audio/Opus/HPKE, 1 s BLE advertising) implements read-only
  BQ27427 sampling on I2C1 (SDA P1.06/SCL P1.14), Zephyr CPU_LOAD permille,
  net-core heartbeat, standard Battery Service `0x180F/0x2A19` + custom
  telemetry characteristic `632de010/632de011` (32-byte packet), and USB shell
  (`battery`, `telemetry`, `blestatus`, `recovery`, `reboot`). Initial build:
  signed 261,047 B raw 260,896 B (31.54% flash, 38.55% RAM). Hardware-verified
  (`2FE3:0112` Pendant Power Monitor). USB charging: +88–89 mA, 4181–4188 mV,
  33.4–33.8 °C, CPU 0.0%. Battery-only 3 min: 4101→4093 mV, 29.75→26.95 °C,
  CPU 0–0.1% (avg ~0.034%), net heartbeat steady 10 Hz, no errors. Follow-up
  build added RGB PWM LED (`led.c`, shell `led`, board red P0.26/green P0.27/
  blue P0.25) + BLE control characteristic `632de012`, fixed BLE
  `F6:CE:36:12:34:58`, signed 264,943 B raw 264,792 B (32.01% flash, 38.57%
  RAM), `imgtool verify` OK digest `2df82f10…779b`. Controlled battery A/B
  (off → green 255 → off): off -6.8 mV/min, green -4.3 mV/min, off 0 mV/min;
  temp 27.65→26.75→26.15 °C cooling; CPU 0–0.1%; no measurable LED battery
  cost beyond noise (earlier -30 mV was post-charge relaxation). Evidence:
  `docs/evidence/device-power-telemetry-2026-12-18.md`.
- **Design roadmap + swarm synthesis:** `docs/architecture-and-roadmap-2026-12-18.md`
  and `docs/swarm-synthesis-2026-12-18.md` cover product thesis (open local-first
  memory pendant, Private Moment Loop MVP, opt-in Ambient, NAND P0 gate,
  seal-before-commit), apps/integrations/PLP/1 host bridge, feature control,
  OTA boot-shim design (64 KiB boot region + dual 332 KiB app slots + 32 KiB
  NVS + 16 KiB boot metadata, K_load/K_app/K_owner/K_dev), clean modular
  C/Zephyr profiles, power fixes, pin corrections (haptic blocked/blue LED
  P0.25; loader button-wake conflict), and hardware unlocks; refreshed visual
  `README.md`.
- **Host quick wins — DONE (2026-12-18):** `tools/host/pendantctl.py` (USB
  status/JSON/watch/JSON-RPC tested), `tools/host/mqtt_bridge.py` + loopback
  `mqtt_test_broker.py` (BLE telemetry → MQTT/HA discovery, 45 publishes
  verified), `tools/host/power_baseline.py` (PASS on both battery baseline
  CSVs), `tools/audio/pendant_mic.py` (live USB `micstream` → Opus decode →
  WAV/UDP/CoreAudio sinks verified), `tools/audio/memo_export.py` (`micsync`
  reassembly → Ogg/WAV + local `whisper-cli` Markdown verified; low-SNR monitor
  speaker test transcript imperfect, clean source WAV transcribes exactly).
  `vendor/limitful` converted from copied snapshot to git submodule of
  `umgbhalla/limitful` fork. Evidence:
  `docs/evidence/host-quickwins-2026-12-18.md`; runbook:
  `tools/host/README.md`, `tools/audio/README.md`.

## Working files

- Tracker: `GOAL.md` (this file)
- Overview: `README.md`, `docs/project-summary-2026-12-18.md`,
  `docs/architecture-and-roadmap-2026-12-18.md`, `docs/swarm-synthesis-2026-12-18.md`
  (merged 6-agent product/UX/host/OTA/power/idea synthesis),
  `docs/evidence/README.md` (evidence index), `docs/evidence/host-quickwins-2026-12-18.md`
  (pendantctl/MQTT/mic/memo/baseline tests + fork submodule), `REPRODUCE.md`
  (build/flash/test/recovery runbook), `tools/host/README.md`,
  `tools/audio/README.md`
- Closeout: all child research/subagent sessions are finished/idle with outputs
  integrated into `docs/`; no active subagent or hardware operation remains.
  Final app idle after cold-reboot regression: BLE disconnected/advertising,
  Wi-Fi STA idle, no active audio stream or flash write; safe to unplug USB.
- Ownership evidence: `docs/evidence/device-owned-2026-12-18.md`,
  `docs/evidence/device-recovery-trigger-2026-12-18.md`,
  `docs/evidence/device-net-core-owned-2026-12-18.md`,
  `docs/evidence/device-ble-gatt-nrf5340-2026-12-18.md`,
  `docs/evidence/device-ble-proto-audio-2026-12-18.md`,
  `docs/evidence/device-local-audio-2026-12-18.md`,
  `docs/evidence/device-audio-opus-2026-12-18.md`,
  `docs/evidence/device-audio-segment-store-2026-12-18.md`,
  `docs/evidence/device-audio-hpke-encryption-2026-12-18.md`,
  `docs/evidence/device-audio-stream-protobuf-2026-12-18.md`,
  `docs/evidence/device-audio-flashpage-sync-2026-12-18.md`,
  `docs/evidence/device-wifi-nrf7002-probe-2026-12-18.md`,
  `docs/evidence/device-wifi-nrf7002-scan-2026-12-18.md`,
  `docs/evidence/device-wifi-sta-udp-2026-12-18.md`
- Exploit: `docs/zcbor-idle-hijack-exploit.md`, `docs/prelock-exploit-payload-plan.md`,
  `build/exploit-final-sim/`, `build/zcbor-exploit/`, `build/exploit-payload/`
- Adversarial verification: `docs/adversarial-verify-idle-frame-exploit-2026-12-18.md`
- Source recovery: `docs/vendor-app-source-recovery.md`
- Attack tree: `docs/multistage-attack-tree.md`
- RAM code-exec targets: `docs/prelock-ram-targets.md`
- Fake-map proofs: `docs/prelock-h1-h2-fakemap-sim.md`
- Loader fingerprint: `docs/mcuboot-stock-fingerprint.md`
- B0N audits: `docs/b0n-prelock-audit.md`, `docs/b0n-dynamic-harness.md`
- Renode harness: `sim/*.resc`, `docs/prelock-sim-harness.md`, `docs/simulation.md`
- Payload firmware: `build/custom-fw/`, `docs/custom-firmware-build-plan.md`
- Device evidence: `docs/evidence/device-*.md`
- GitHub mining: `build/gh-search/REPORT-gh-mining-2026-12-18.md`
