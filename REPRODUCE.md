# REPRODUCE — probe-free control of the Limitless Pendant (nRF5340), start to finish

Owner's own device. Everything here runs on nemesis over the USB shell at `/dev/cu.usbmodem101` (115200), **no SWD probe**. Proven on stock fw **1.1.5 (0e21a768aec0)** on 2026-12-17. Nothing persistent is written to the app core; every step is reboot-safe unless marked otherwise.

> Safety: destructive shell commands (flash/ftl/storage erase, mcuboot erase/request_upgrade, settings write/delete, dev unpair/reset/shipping_mode, config reset, crypto gen_keys, devmem writes to flash/UICR) need explicit owner go. See CLAUDE.md. Dump before you change anything.

## 0. Prereqs
- Python venv: `vendor/limitful` installed in `.venv` (BLE client). `pyserial` for the USB shell tools.
- `arm-zephyr-eabi-as`/`objdump` (NCS toolchain) for the payload build.
- Device plugged in, USB shell answering (`uart:~$`). Free the port from any BLE pairing that holds it.

## 1. Read everything (safe, read-only)
```sh
.venv/bin/python tools/usb/pendant.py config list        # 17 config fields
.venv/bin/python tools/usb/pendant.py devmem 0xE000ED08  # VTOR, etc.
```
Full control surface + ranked value/risk: **docs/probe-free-control.md**. All 31 BLE command tags (decoded from the binary): **docs/firmware-re-static.md**.

## 2. Full software backup (brick insurance, ~75 min, resumable)
```sh
.venv/bin/python tools/usb/dump_flash.py
```
Produces `dumps/flash/{app_00000000-00100000.bin, app-1.1.5-slot.bin, ficr_*, uicr_*}` + `manifest.json` + `SHA256SUMS`. ~250 B/s over devmem (the probe-free ceiling). Gitignored (never publish vendor binaries).

## 3. Prove arbitrary code execution from RAM (reboot-safe)
```sh
.venv/bin/python tools/usb/ram_exec_proof.py
```
Writes a stub to free SRAM (0x20068200), clears the MPU XN bit, repoints VTOR + IRQ32, triggers it, reads back marker 0xC0DE1234. Evidence: **docs/ram-exec-proof.md**. Why it works: SPU RAMREGION[1..]=0x17 (RWX, unlocked); only gate is Zephyr's MPU XN, which secure-privileged devmem can clear.

## 4. Spawn a resident thread we control (reboot-safe, persists until power-cycle)
```sh
tools/usb/payload/build.sh                                   # assemble spawn_thread.S -> 140 B
.venv/bin/python tools/usb/payload/loader.py spawn --plan    # dry run, prints every shell line
.venv/bin/python tools/usb/payload/loader.py spawn --execute --i-mean-it
```
Uses the firmware's own kernel (k_thread_create 0x4F0BC|1, k_work_submit 0x50288|1, k_thread_name_set 0x4EB84|1). Verify with `kernel threads` (shows `ours`, prio 14) and read HEARTBEAT at 0x20068410 twice. Evidence: **docs/resident-thread-proof.md**. Loader allowlists writes to 0x20068000-0x20069FFF + vector/MPU regs; NVMC/UICR/NAND refused.

## 5. The persistence verdict (why app-core own firmware needs a probe)
Read the SPU flash locks (read-only): **docs/spu-flash-lock-findings.md**. Loader 0x0-0x13FFF = FLASHREGION[0..4]=0x115 (WRITE=0, LOCK=1) → app code can't write the loader or the vendor key (baked into MCUboot at 0x1125F, inside locked region 4). App slot writable but MCUboot re-verifies the vendor P-256 sig every boot. **Persistent own app-core firmware = SWD probe required.** APPROTECT is OPEN (0x50FA50FA) so the day a probe appears it's a ~10-min flash (own-key MCUboot already built: docs/firmware-build.md; procedure: docs/flashing-runbook.md; tools/swd/).

## What you own WITHOUT a probe, today
- Read all memory; configure everything the vendor exposes; pull all recordings (decode: tools/audio/).
- **Run arbitrary app-core code, tethered** (steps 3-4). Reboot = clean slate.
- Not without a probe: persistence across reboot (app core), net-core flash (high brick risk), Wi-Fi (nRF7002 unbound, tags 19/23 are stubs — needs a firmware rebuild).

## Next (scaffolded, not yet run): RPC mailbox
Replace the heartbeat loop with a mailbox: host writes a request word via devmem, the resident thread calls firmware functions (mic/PDM, NAND via FTL, BLE host) and writes results back = a general tethered RPC into the vendor firmware. Plan: **docs/payload-loader-plan.md**.
