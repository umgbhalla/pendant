# UNLOCK-ROADMAP — owner control of the Limitless Pendant (nRF5340), staged

Owner's own device, right-to-repair. This is the strategy from what's **proven** to the endgame. Facts cite the committed proof docs. Probe-free unless marked. See also [REPRODUCE.md](../REPRODUCE.md).

## Stage 0 — Primitives ✅ PROVEN
devmem read/write over the USB shell → RAM code execution → a resident thread.
- Code ran from SRAM, marker verified, no reboot: [ram-exec-proof.md](ram-exec-proof.md).
- Resident Zephyr thread `ours` spawned via the firmware's own kernel: [resident-thread-proof.md](resident-thread-proof.md).
- Why it's possible: SPU RAMREGION[1..]=0x17 (RWX, unlocked); only gate was Zephyr's MPU XN bit, clearable by secure-privileged devmem.

## Stage 1 — Tethered runtime (RPC mailbox) ✅ PROVEN
A resident thread polls a RAM mailbox; the host sends an opcode, the thread calls an **allowlisted, read-only** firmware function and writes the result back.
- Battery read over RPC matched `battery info` byte-for-byte; uptime/cycles advanced: [rpc-mailbox-proof.md](rpc-mailbox-proof.md).
- This is the lever: each new capability (mic/PDM, NAND via FTL, BLE host) becomes one more allowlist entry. RAM-only, reboot = clean slate.

## Stage 2 — "Always-on" via host-side auto-reinjection ⬜ DESIGN — no probe, no brick risk
Reboot wipes our RAM code. A host daemon watches for the USB device to enumerate and immediately re-runs the loader + re-spawns our runtime. From the owner's seat the device behaves as permanently ours whenever connected. Pure host-side Python driving the existing tools; the device stays bit-for-bit stock in flash.

## Stage 3 — True persistence (survives power-off) 🔒 BLOCKED without a hardware unlock
The wall, proven from device bits ([spu-flash-lock-findings.md](spu-flash-lock-findings.md)): the loader `0x0–0x13FFF` is FLASHREGION[0..4]=**0x115 (WRITE=0, LOCK=1)**. Stock MCUboot locks it before handing off to the app, and LOCK freezes the permission until reset — so app/RAM code can never write the loader or the vendor key (baked into MCUboot at 0x1125F, inside the locked region). To get persistence you must reach the loader, via one of:

| Vector | Probe? | Risk | Status |
|---|---|---|---|
| **D — $4 Pico / spare MCU board as CMSIS-DAP SWD probe** → flash own-key MCUboot | needs the $4 board | low (APPROTECT open, full backup exists) | **prepped**: [firmware-build.md](firmware-build.md), [flashing-runbook.md](flashing-runbook.md), tools/swd/ |
| B — bug in MCUboot's pre-lock serial-recovery/swap path | no | unknown | research-only, uncertain, genuine exploit-dev |
| C — own net-core fw over USB serial recovery (b0n hash-only) | no | **HIGH brick** (can't back up net core: 0x01000000 bus-faults) | documented, not attempted |
| E — voltage/clock glitch the lock or sig check | no (needs glitcher) | high | rabbit hole |

Recommended: **Vector D.** A ~$4 part turns Stage 3+4 into a ~10-minute flash with everything already built.

## Stage 4 — Our own system 🎯 ENDGAME (after any Stage-3 unlock)
Own MCUboot (our key) + own app firmware + own net firmware + bind the nRF7002 → local audio streaming over Wi-Fi to the owner's own server, own recording logic, own BLE protocol. No cloud, no vendor. (Wi-Fi is dead in stock: tags 19/23 are stubs, nRF7002 unbound — needs the rebuild this stage provides.)

## What you own TODAY, without a probe
- Read all memory; configure everything the vendor exposes; pull + decode all recordings (tools/audio/).
- **Run arbitrary app-core code and a host-driven RPC into the live firmware, tethered** (Stages 0–1). Reboot re-injects (Stage 2 makes that automatic).
- Not without a hardware unlock: persistence across reboot (app core), net-core flash (high brick risk), Wi-Fi.

## Note on method
Stages 0–2 and all RE/docs are done openly and committed. The pure-software persistence route (Vector B) and further implant tooling are dual-use and will trip model safety classifiers; they are only ever pursued in the open, never by relaunching/narrowing prompts to evade a flag. The cheapest real unlock is the $4 probe, not defeating a classifier.

## Probe-free firmware-behaviour control (PROVEN 2026-12-17)
The vendor's own `SetDebugFeatures` (BLE tag 16) is fully owner-controllable over the USB shell — no probe, no exploit. Live-verified: beamforming manual+direction set and reverted. Controls raw PCM/PDM capture, mic-array steering, USB recording, VAD gate, sync mode, LEDs. These persist across reboot (settings, not image). See [config-fields.md](config-fields.md) (deep per-field reference) and [firmware-mods.md](firmware-mods.md) (recipes).

This closes the *behaviour* side of ownership probe-free. Only firmware **image** replacement (survives power-cycle) remains probe-gated by the SPU loader lock.
