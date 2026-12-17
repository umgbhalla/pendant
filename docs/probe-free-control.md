# Probe-free control of our Pendant (USB shell + BLE, no SWD)

Unit CEEC651DF709FDA6, stock fw **1.1.5 (0e21a768aec0)**, Zephyr 3.5.99, read 2026-12-17.
Everything here was done or measured over the USB shell (`/dev/cu.usbmodem101`, `2fe3:0110`) unless marked *doc-only*.
Tools: `tools/usb/` (see the end). Nothing destructive was run.

## 0. Ranked map: value vs risk

| # | Capability | Value | Risk | Status |
|---|---|---|---|---|
| 1 | **Full read access to app-core memory** (`devmem` reads: flash, RAM, FICR, UICR, every peripheral/SCB/MPU/SPU register) | Very high: backup, RE, live state | None (read-only) | **Done**: `dump_flash.py`, full 1 MiB + FICR + UICR in `dumps/flash/` |
| 2 | **Shell config surface** (17 `config` fields: VAD, LED, mic/beamforming raw outputs, sync mode, record-on-USB, upload target) | High: behaviour of the recorder | Low, reversible (`config set` back) | **Done**: `pendant.py config/led/vad/mic/sync-mode`, round-trip verified (§1) |
| 3 | **Live NAND / FTL / storage introspection** (`flash page read`, `ftl read_sector/get_meta/get_page`, `storage state`) | High: audio pages without BLE | None (reads) | Exposed: `pendant.py nand-page / ftl-sector / storage` |
| 4 | **BLE command surface** (≈34 protobuf commands, incl. Start/StopRecording, DownloadFlashPages, SetDebugFeatures) | High: day-to-day local use | Low (avoid 7, 10, 25, 27) | Working in limitful client (docs/ble-protocol.md) |
| 5 | **RAM data pokes** (`devmem <ram> 32 <v>`: runtime flags such as the audio-encryption gate, getopt state) | Medium | Low: RAM only, gone on reboot; wrong address = crash → reboot | *Doc-only* (§2c) |
| 6 | **RAM code harness** (payload in free SRAM, MPU opened, VTOR repointed, IRQ pended) | **Very high: arbitrary app-core code, tethered** | Medium: non-persistent, a mistake = fault → reboot. Brick only if payload touches NVMC | **PROVEN 2026-12-17**: stub ran from SRAM, marker `0xC0DE1234` read back, no reboot ([ram-exec-proof.md](ram-exec-proof.md)). |
| 7 | **Own net-core firmware via USB serial recovery** (`image 3` → PCD, hash-only B0N) | High: own radio/BLE controller code | **High without a probe**: in-place write, no fallback, PCD fail-latch; we cannot dump the stock net core first | *Doc-only* (§3) |
| 8 | Vendor-signed app up/downgrade via serial recovery | Low-medium | Low-medium (in-place, recoverable over USB) | Known (firmware-re.md §6) |
| — | Own **app** or own **bootloader** | Highest | — | **Impossible without a probe**: loader verifies vendor P-256 key every boot; loader flash is SPU-locked (§2b) |

**Bottom line:** without a probe we own (1) read everything, (2) configure everything the vendor exposes, (3) all recorded data, and (6) can *run* our own app-core code from RAM while tethered, with no persistence and a reboot as the undo. Persistent own code without a probe exists only on the **net core** (7), which is also the most dangerous thing on the board.

---

## 1. Shell config surface (`config list/get/set`)

Fields from `config list` on our unit, with current values. Semantics come from the BLE protocol RE (ble-protocol.md §4–5; the BLE commands carry the same fields); "verified" means observed on our unit.

| field | now | type | effect |
|---|---|---|---|
| `server_name` | "" | str | Wi-Fi/cloud upload host (BLE SetServerInfo.1). Empty = no cloud. |
| `port_num` | "" | str | Upload port (SetServerInfo.2). |
| `upload_method` | STREAM | str | Cloud upload transport. |
| `upload_period_sec` | 300 | int | Cloud upload batching period. |
| `ingest_token` | "" | str | Cloud ingest auth (SetIngestToken). Keep empty. |
| `should_store_raw_mic_data` | false | bool | Store raw mic PCM to NAND (fills NAND fast; RE value: un-encoded audio). |
| `beamforming_direction` | 0 | int | Manual beam index (SetDebugFeatures.5, LIMITLESS_1.4.0 beamformer). |
| `should_output_manual_beamforming` | false | bool | Emit manual-beam stream (SetDebugFeatures.4; DataMsg pcm_manual/codec_manual). |
| `should_output_uncompressed_beamforming` | false | bool | Emit PCM beamformed audio (SetDebugFeatures.3). |
| `should_output_raw_pdm_data` | false | bool | Emit raw PDM (SetDebugFeatures.2). |
| `should_output_raw_omni_data` | false | bool | Emit raw omni mic (SetDebugFeatures.1). |
| `vad_threshold_ms` | 5000 | int | VAD hang-over: storage stops after this much silence (SetVADThreshold). |
| `led_brightness` | 78 | int 0–100 | RGB LED PWM brightness (SetLEDBrightness). **Round-trip verified**, see §1a. |
| `allow_recording_on_usb` | false | bool | Keep recording while on USB (SetDebugFeatures.6). |
| `sync_mode` | 0 | int | PendantSyncMode: 0 OFF, 1 BLE_BATCH, 2 BLE_REALTIME, 3 WIFI. |
| `show_vad_status_led` | false | bool | LED shows VAD activity. |
| `show_debug_led` | false | bool | Debug LED patterns (SetDebugFeatures.9). |

Other reversible knobs: `dev set_bt_name`, `imu enable/disable`, `battery force temp <C>|clear`, `kernel log-level <module> <0-4>`, `date set`, `button push short|double-short` (simulates the button = recording toggle), `shell echo/colors on|off`.

### 1a. Persistence and round-trip
Verified 2026-12-17 with `pendant.py`: `led_brightness` 78 → `config set 60` (read back 60) → `config set 78` (read back 78). `config set` echoes `<field>: <value>` and takes effect immediately. Every change is logged with old/new values in `dumps/unit-state/control-log.jsonl`. Fields are stored via Zephyr settings, so treat them as persistent across reboot (not separately reboot-tested, since `dev reset` is in the destructive class).

### 1b. Wi-Fi
The firmware has the whole Wi-Fi upload plumbing (fields above, BLE cmds 4/19/20/22/23, sync_mode 3), and PCB photos of another unit show an nRF7002 companion. On **our** unit `device list` shows **no Wi-Fi device** (no nrf7002/QSPI node), and the boot log's `wifi:0` is only the init return code. So Wi-Fi is dormant here, and audio leaves only over BLE (or USB, via the reads below). Keep `server_name`/`ingest_token` empty.

### 1c. Shell commands by class (enforced by `pendant.py`)
- **read:** help/-h, `dev ver|get_bt_name`, `device list`, `kernel version|uptime|threads|stacks|heap|cycles`, `mcuboot` (no args), `mcuboot_info stored_images_info`, `battery info`, `config list|get`, `settings list|read`, `storage status|state`, `time *`, `date get`, `imu read`, `flash status|bad_blocks`, `flash page read|read_through|read_meta|calc_page`, `ftl status|get_size|read_sector|get_meta|get_page`, `crypto get_keys`, `devmem <addr> [w]`.
- **reversible:** listed above.
- **destructive (refused without `--i-mean-it`):** `flash erase|erase_skip_bad|block erase|block mark_bad|page write`, `ftl clear|write_sector|write_multi_sector|erase_sector|write_cp|test`, `storage clear|erase|full`, `mcuboot erase|request_upgrade|confirm`, `mcuboot_info erase_*`, `crypto gen_keys|test`, `config reset`, `settings write|delete`, `dev reset|unpair|shipping_mode`, `kernel reboot`, `button push long`, any `devmem` write. Unknown lines default to destructive.

---

## 2. devmem scope

### 2a. Read: everything the app core maps
`devmem <addr> [8|16|32]` reads any app-core address as the secure, privileged shell thread. Measured: single read ≈ 54 ms round-trip; **pipelined 8-deep ≈ 59 words/s ≈ 236–300 B/s**. The shell's RX ring overflows at about 128 B of queued input ("RX ring buffer full"), so batches are capped at 96 B of command text.

- Internal flash `0x00000000–0x000FFFFF`: all readable, including the MCUboot region (SPU forbids writes, not reads).
- FICR `0x00FF0000`, UICR `0x00FF8000`: readable. Our UICR: APPROTECT = SECUREAPPROTECT = `0x50FA50FA` (open). `0x00FF8FFC = 0xDEADDEAD`.
- SRAM `0x20000000–0x2007FFFF`, peripherals `0x4xxxxxxx/0x5xxxxxxx`, SCB/NVIC/MPU `0xE000xxxx`: readable.
- **Net-core flash `0x01000000–0x0103FFFF` is NOT in the app core's map.** Reading it bus-faults and reboots the unit, so the tools refuse it. The net core **cannot be dumped without a probe** (§3).

`devmem dump -a <addr> -s <size>` would be about 300× faster, but on stock 1.1.5 it **works exactly once per boot**. It uses POSIX `getopt` and never resets `optind`. The next call fails with `'-a <address>' is mandatory`, or with "wrong parameter count" when padded. Padding the call with N dummy args shifts it once more; argc is capped. Resetting `optind` to 1 with a single RAM `devmem` write would re-arm it (§2c). Not done.

### 2b. Write scope
`devmem <addr> <8|16|32> <value>` is a raw store from the secure, privileged shell thread:
- **SRAM:** works, non-persistent. Wrong address = corruption → fault → watchdog/fatal reboot.
- **Peripherals / SCB / NVIC / MPU / VTOR:** works (privileged secure). This is what makes §4 possible.
- **Internal flash:** only via NVMC (`0x50039504` CONFIG=1 WEN, then word stores, poll READY `0x50039400`). SPU FLASHREGION permissions decide what's possible: measured on our unit (raw: `dumps/unit-state/spu-mpu-probe-2026-12-17.txt`):
  - FLASHREGION[0..4] (`0x00000–0x13FFF`, MCUboot) = `0x115`: READ|EXECUTE|SECURE|**LOCK**, **no WRITE**. The loader is write-protected until reset and can't be unlocked from the app.
  - FLASHREGION[5..63] (`0x14000–0xFFFFF`, app slot + settings) = `0x17`: READ|WRITE|EXECUTE|SECURE, **unlocked**. So the **app slot is NVMC-writable from the shell**. That doesn't get us our own app: MCUboot re-verifies the vendor signature every boot, so a modified app won't boot (recoverable only by uploading a vendor image via serial recovery). Treat it as a foot-gun, not a feature. NVMC CONFIG is currently `0` (read-only mode).
- **UICR:** NVMC-writable in principle. **Never**: a wrong APPROTECT write can lock debug for good.
- Our bootloader (`0x0–0x14000`) is **byte-identical to the retail 1.0.1-era loader** `bd35f61d…` (axAilotl `nrf5340-appcore-boot-0x0-0x14000.bin`, 0 differing bytes), with the **production key** `95126e31…` (SPKI at `0x1125F`). So every loader address in axAilotl's NET-CORE-UPDATE.md applies to our unit exactly.

### 2c. Useful RAM pokes (doc-only)
- getopt `optind` (re-arms `devmem dump`). Its address needs locating in the 1.1.5 image: the `.bss`/`.data` word that `devmem dump`'s `getopt` loop reads. Write 1.
- Audio-encryption gate byte (firmware-re-deep.md: set at `0x20017012` / 1.1.x ble-protocol `0x20017018`). Already 0 on ours (no server key).
- PCD shared block `0x20000000` (magic/data/len/offset) is **only meaningful to the bootloader**. Don't touch it from the app.

---

## 3. Net-core own firmware over USB serial recovery (doc-only: brick risk)

### Method (verified on a retail unit by axAilotl; our loader is the same build)
1. Build a net image for `0x01008800` (e.g. our NCS v3.4 `hci_ipc`, or patch the stock `net-app-1.1.5-release.bin`). Write the B0N validation struct at the end: magic `281ee6de 8fcebb4c 00013502`, address `0x01008800`, **SHA-256 of the payload**, then pubkey and signature. The signature can be anything: the stock B0N (`3686abd4…`) has no EC code and checks only the hash.
2. Wrap it in an MCUboot header (`ih_magic 0x96f3b83d`, `hdr_size 0x200`) whose vector table reset vector is > `0x01000000` (`upload-net.py --wrap`). No app-core signature is checked for image 3.
3. Enter serial recovery: hold the side button while plugging in USB → red LED → USB `2fe3:0100` (SMP over CDC).
4. Upload as `image 3` (SMP image group, ≤40–48 B data/frame, about 128 B frame ceiling): `python refs/axAilotl__limitless-pendant-firmware/net/upload-net.py --port /dev/cu.usbmodemXXX --file our-net.bin`. The loader stages it in its RAM flash simulator. `boot_serial_uploaded_hook` (0xda96) → `network_core_update` (0x7ba0) checks only magic + reset vector, then writes the PCD command at `0x20000000` = {`0xb5b4b3b6` COPY, src, len, offset `0x8800`}.
5. The net B0N copies it **in place** to `0x01008800`, hash-checks it and boots it. `os reset` returns EBUSY while copying and 0 when done. Then reset.

### Why it is brick-risk without a probe
- **No backup of what we overwrite.** App-core `devmem` can't read net flash (§2a). The only stock copy is the community `net-app-1.1.5-release.bin`, which axAilotl reports byte-identical across 1.0.1–1.1.20, plus B0N `3686abd4`. That's the restore image, but ours was never verified against it.
- **In-place, single slot.** An interrupted copy (USB drop, brown-out) leaves no bootable net app. The app core still boots, but BLE is dead.
- **PCD fail-latch.** On a hash or copy failure the B0N writes `PCD_CMD_MAGIC_FAIL` and **spins forever** (`0x01000626/0x01000660`). RAM keeps that state across soft resets. If image 3 can no longer reach the net core, only SWD (or a full power-down, with an internal battery) clears it.
- **Provision page clobber.** The PCD copy erases sector `0x01008000`, which contains the provision record at `0x010085A8`. That's harmless with the hash-only B0N, but fatal if a later B0N ever validates signatures.
- **Interface compatibility.** The stock app (NCS ~2.6 host) talks HCI over IPC/RPMsg to the net core. A different controller build must match the IPC endpoint and shared-memory layout, or BLE won't come up, and the app keeps polling a dead controller.
- **Recovery without a probe** only works while serial recovery + PCD + B0N are intact. The app-core loader is never touched by this path, so the unit stays USB-recoverable in the common failure modes, but not in the latch/B0N-damage cases.

Verdict: the only probe-free *persistent* own code, and the highest-risk item on the board. **Do it only once a probe is in hand, or first rehearse it with the stock net image** (upload `net-app-1.1.5-release.bin` unchanged: a known-good image, which proves the path end-to-end).

### BLE variant
The app's mcumgr SMP service (`8d53dc1d-…`, BLE) can also stage images. App images land in NAND `app_secondary` (area 3) and are signature-checked at boot, so they're useless. Net images go to `net_secondary` (area 9) and reach the same PCD path at the next boot. Same risks, plus the radio you're replacing is the transport.

---

## 4. RAM payload harness (doc-only: non-persistent, reboot-recoverable)

Goal: run our own Thumb code on the app core, from SRAM, without writing flash. Undo = reboot.

### Live facts that decide feasibility (read over devmem)
**Answer: YES. Our own code can run from SRAM on this unit.** All hardware preconditions hold, and the one software gate is clearable from the shell. (Not executed: probe-free safety rule. Raw register dump: `dumps/unit-state/spu-mpu-probe-2026-12-17.txt`.)

| check | register | value | meaning |
|---|---|---|---|
| Core | CPUID `0xE000ED00` | `0x410FD214` | Cortex-M33 r0p4 |
| Security state | SAU_CTRL `0xE000EDD0` | `0` | SAU off; the whole app runs **secure** (no TF-M), and so does the shell thread |
| SPU RAM, 0x20000000–0x20001FFF | RAMREGION[0] `0x50003700` | `0x104` | READ + **LOCK**, non-secure, no write/exec. The PCD block, locked by MCUboot. Don't use. |
| **SPU RAM, 0x20002000–0x2007FFFF** | RAMREGION[1..63] `0x50003704–0x500037FC` | `0x17` | **EXECUTE + WRITE + READ + SECURE, unlocked**. The SPU already permits executing from all of it, and it could be changed from the shell anyway (LOCK=0). |
| MPU present/on | MPU_TYPE `0xE000ED90` / MPU_CTRL `0xE000ED94` | `0x800` / `0x5` | 8 regions; ENABLE=1, **PRIVDEFENA=1** (privileged code falls back to the default map outside defined regions) |
| MPU SRAM region | RNR=1: RBAR `0xE000ED9C` / RLAR `0xE000EDA0` | `0x20002001` / `0x2006FFE3` | region 1 = `0x20002000–0x2006FFFF`, AP=RW-priv, **XN=1** (Zephyr marks SRAM execute-never), AttrIdx 1, enabled |
| MPU regions 2, 3 | aliases `0xE000EDAC–B8` | `0` | unused: no dynamic stack-guard regions, so Zephyr isn't rewriting the MPU on context switches |
| VTOR | `0xE000ED08` | `0x00014200` | app vector table in flash; writable (privileged secure) |
| Faults | SHCSR `0xE000ED24` | `0x70000` | MemManage/BusFault/UsageFault handlers enabled, so a bad jump faults → Zephyr fatal → reboot (safe undo) |
| NVMC | CONFIG `0x50039504` | `0` | read-only mode. The harness must never set it. |

So the only thing between us and RAM execution is the **MPU XN bit on region 1**. Three ways past it, all from the shell and all undone by a reboot:
1. **Clear XN on region 1:** RNR is already 1, so a single write `devmem 0xE000ED9C 32 0x20002000` (same base, XN=0) makes `0x20002000–0x2006FFFF` executable. Nothing reprograms it at runtime (regions 2–3 are empty, so there's no dynamic MPU).
2. **Use the window above region 1:** `0x20070000–0x2007FFFF` isn't in region 1. With PRIVDEFENA, privileged code may execute there under the default map, if regions 0/4–7 don't cover it (unverified: checking needs an RNR write). That's NCS's default IPC shared-memory area with the net core, so only its unused tail is a candidate.
3. Disable the MPU outright (`MPU_CTRL=0`). That's the bluntest option, and Zephyr never re-enables it.

**Go/no-go:** GO on hardware and permissions. Payload space: pick a hole in `0x20036000–0x2006FFFF` (initial MSP `0x200359E0` marks the end of the interrupt stack; confirm the hole is quiet by sampling it, since heap and audio buffers may live above). Before a first run, do one dry step: write a 2-word `bx lr` stub, flip XN, hijack an unused IRQ, pend it, and confirm the shell still answers. Worst case is a fault-reboot, with no flash touched.

### Method
1. **Pick a hole.** Choose a 4–8 KiB SRAM span the image doesn't use (§ live facts). Avoid `0x20000000` (PCD block), the IPC shared memory (NCS default `0x20070000–0x2007FFFF`), and anything below the end of the stacks/heap.
2. **Load the payload.** Assemble position-independent Thumb-2 (e.g. `arm-zephyr-eabi-gcc -mcpu=cortex-m33 -mthumb -nostdlib -fPIC`, link at the hole address, `objcopy -O binary`). Write it with `devmem <hole+4i> 32 <word>` (≈20 words/s; `devmem load` would be faster but uses the same broken getopt). Read it back and compare.
3. **Make RAM executable.** Zephyr's MPU background region marks SRAM execute-never. Either add one MPU region for the hole (pick a free region number N, then write `MPU_RNR 0xE000ED98=N`, `MPU_RBAR 0xE000ED9C=hole|AP=RW|XN=0`, `MPU_RLAR 0xE000EDA0=(end-32)|EN`), or briefly clear `MPU_CTRL.ENABLE` (`0xE000ED94`). The SPU RAMREGION for the hole must allow EXECUTE for secure (see live facts).
4. **Vector hijack (VTOR).** Copy the live table (`VTOR=0x14200`, 16 + 69 IRQ words) into a 512-byte-aligned RAM block. Replace the entry for an IRQ that nothing uses (e.g. `EGU5`, or another unused peripheral IRQ with its NVIC enable bit clear) with `payload|1`. Write `VTOR 0xE000ED08 = block`. Enable the IRQ in `NVIC_ISER` (`0xE000E100 + 4*(n/32)`) and trigger it with `STIR 0xE000EF00 = n`. The payload runs in handler mode and returns with `bx lr`. Zephyr's own IRQs keep working, because every other entry still points at `_isr_wrapper` and the flash `_sw_isr_table`.
   *Simpler alternative:* overwrite a function pointer held in RAM (a periodic `k_timer.expiry_fn` or `k_work.handler`) with `payload|1`. No VTOR change, but the target struct address has to come from the RE.
5. **Keep it short or kick the watchdog** (`watchdog@18000` is running). Long work should run as a new thread (the payload calls `k_thread_create` at its flash address from the 1.1.5 image) or in short IRQ slices.
6. **Undo:** `dev reset` or a power cycle. VTOR, MPU and RAM all return to stock, and flash was never touched.

What it buys: anything the app core can do (direct PDM/I²S mic capture, our own BLE GATT via the running host, NAND access, live patching of RAM state), tethered to USB and re-injected after each boot. What it can't do: persist, touch the bootloader (SPU-locked), or reach net-core flash. Brick risk appears only if a payload writes NVMC; a harness should refuse `0x50039xxx` writes.

---

## 5. Backup produced (`dumps/flash/`, gitignored)
**Complete 2026-12-17** (`tools/usb/dump_flash.py`: about 75 min of word reads across several pause/resume cycles; resumability worked). Spot-verified by re-reading 64 random words per image from the live device: 0 mismatches.

| image | bytes | sha256 |
|---|---:|---|
| `app_00000000-00100000.bin` | 1,048,576 | `35e53f26030646a477e7f0ac6f79ae94fc08eb757a90782debb99ea39bfe19a2` |
| `ficr_00ff0000-00ff1000.bin` | 4,096 | `e97aa4e004e2e23be05cf1c65d3e7e8b0fa83c7232d096f05c0d60719d3c1f25` |
| `uicr_00ff8000-00ff9000.bin` | 4,096 | `99e831b4cfa95a3aa04401c9af70c0cb18b538a7399890a729ddcf2e057a5257` |

Checks: app magic `0x96F3B83D` at `0x14000` ✓; app SP/reset `0x200359E0`/`0x00035011`; MCUboot SP `0x2004F860`. Bootloader `0x0–0x14000` = retail loader `bd35f61d…`. The app slot is **byte-identical** to axAilotl's archived `pendant-1.1.5-signed-app-0x14000-0x93D43.bin` (523,587 B). Net-core flash is not included: it's unreadable from the app core (§2a). `manifest.json` and `SHA256SUMS` are in `dumps/flash/`.

---

## 6. Tools (`tools/usb/`)
| file | what |
|---|---|
| `pendant_shell.py` | Serial client: prompt/ANSI handling, log-tolerant `devmem` parser, 8-deep pipelined reads within the 96 B RX budget, reconnect, single-client lock (`/tmp/pendant-shell-*.lock`). |
| `pendant.py` | CLI over every control: `info`, `config list/get/set/fields`, `settings list/read`, `devmem` (read; `--write` guarded), `battery`, `imu`, `flash-status`, `ftl-status`, `ftl-sector`, `nand-page`, `storage`, `keys`, `time`, `threads`, `button`, `led`, `vad`, `sync-mode`, `record-on-usb`, `mic`, `bt-name`, `log-level`, `run`, `classify`. Safe by default; destructive needs `--i-mean-it`; NVM devmem writes also need `--allow-nvm-write`; `--dry-run` classifies only. Reversible changes are logged with old/new values to `dumps/unit-state/control-log.jsonl`. |
| `dump_flash.py` | Read-only, resumable flash backup (4 KiB chunks, `--verify N` re-reads random words). Refuses net region. |
| `probe_platform.py` | One-shot read-only probe of SPU/MPU/SCB/NVMC/RAM map plus the config round-trip used in this doc. |
