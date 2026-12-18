# pendant — Limitless Pendant reverse engineering + own firmware

Owner's device. Goal: understand the stock firmware end to end, then run our own firmware (local-only, no cloud).

## Current owned state (2026-12-18) — supersedes stock-only notes below for the running device
- **All win states achieved:** our loader/trust root, signed app, B0N-signed net-core HCI controller, local audio pipeline, BLE GATT + stock audio protobufs, nRF7002 full system/STA + WPA2 association + DHCPv4 + UDP echo all hardware-verified. See `README.md`, `GOAL.md`, `docs/project-summary-2026-12-18.md`, `docs/evidence/README.md`, and `REPRODUCE.md`.
- Running device: final signed app `824,588 B` (raw `824,436 B`, `imgtool verify` OK) at `/dev/cu.usbmodem1101` (serial `CEEC651DF709FDA6`), USB `2FE3:0111` “Pendant Own App”; loader unchanged `53,672 B` sha256 `fee2b4dc…d010`; loader recovery USB `2FE3:0110` via shell `recovery`.
- Current app shell commands are custom (`recovery`, `netstatus`, `netupdate`, `blestatus`, `bleadv`, `blesend`, `wlanpatch`, `wlanscan`, `wlansta`, `wlanstatus`, `wlanudp`, `micaudio`, `micaudio_opus`, `micsegment`, `micstream`, `micsync`, `kernel reboot cold`); generic `device`/`date`/`devmem`/thread shell commands were disabled to fit BLE. The stock shell/baseline notes below are historical RE context, not the live app.
- Local source/build/key trees are gitignored under `build/custom-fw` and `build/custom-ble-net`; keys stay local. Final app is ~99.66% flash / ~99.55% RAM, so new features/variants need trimming or layout changes. No active subagent or hardware operation remains; all child research sessions are idle/finished.

## Stance (owner + Claude agree)
- Owner bought it; reversing, dumping, re-keying and reflashing it is legitimate (right to repair, interoperability).
- Vendor is winding down (Meta bought Limitless Dec 2025; sales ended, support only through 2026). Without RE the device is e-waste.
- It is a body-worn mic: knowing exactly what firmware does with audio is the point. Replacement firmware stays local-first.
- Lines: never publish Limitless binaries/dumps from this repo (keep repo private; `dumps/`, `refs/` gitignored). Don't touch vendor servers beyond the owner's own account. Recording others = local consent law.

## Device (desk unit, read 2026-12-17)
- nRF5340 (app + net core), Zephyr 3.5.99 / nRF Connect SDK 3758bcbfa5cd, MCUboot.
- Stock fw 1.1.5 (0e21a768aec0), app image 522924 B, primary slot area 5, secondary area 3 (header read -5).
- Device ID / USB serial CEEC651DF709FDA6. USB 2fe3:0110 "ZEPHYR Pendant", CDC-ACM shell at /dev/cu.usbmodem101 (115200, `uart:~$`).
- Peripherals: SPI NAND x4 (chips 01+03 Err -3 at boot, 02+04 good), bq27427 @0x55, lsm6dsm @0x6a, opus codec, LIMITLESS_1.4.0 beamformer, BLE HCI 5.4, mcumgr SMP thread present.
- Full shell help: docs/shell-dump-2026-12-17.txt.

## Shell safety
Safe (read-only): help, -h, kernel *, device list, dev ver, dev get_bt_name, mcuboot (no args), mcuboot_info stored_images_info, battery info, config list/get, settings list/read, storage status/state, time *, imu read, flash status, ftl status/get_size, date get, devmem <addr> (read).
DESTRUCTIVE — never without explicit owner go: flash erase*, ftl clear/write*/erase*, storage clear/erase/full, mcuboot erase/request_upgrade, mcuboot_info erase_*, crypto gen_keys, config reset, settings write/delete, dev unpair/shipping_mode/reset, devmem writes.
Dump before you change anything.

## Local client (works now, no firmware change)
limitful engine is our fork `umgbhalla/limitful` (forked from `andreibondarev/limitful`, MIT), checked out as git submodule at `vendor/limitful` and installed editable in `.venv`. All recording features + Lifelog UI, local-only. Runbook: client-runbook.md. Verified: BLE scan sees our unit at -41 dBm, GATT 632de001 matches. Pairing moves the single bond off the phone; erase-free path needs the USB serial port freed.

## Layout
- docs/ — findings (ble-protocol.md, firmware-re.md, rea-tooling.md, shell dumps). Source of truth.
- refs/ — shallow clones of community work (gitignored). Key: shade-familiar/limitless-libre (open fw), axAilotl/limitless-pendant-firmware (dumps, own-key MCUboot over SWD), andreibondarev/limitful + aldrinjenson/pendant-sync (BLE clients), BasedHardware/omi firmware (sparse).
- dumps/ — our own device dumps (gitignored binaries).

## Work split
- **nemesis only. Local. No orbit / remote / cloud agents for this project** (owner, 2026-12-17: orbit plan agent got flagged, killed). All RE, analysis, Ghidra, builds and the client run on this laptop.
