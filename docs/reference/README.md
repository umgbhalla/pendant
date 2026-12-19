# Reference — stock 1.1.5 reverse engineering and hardware research

Status: **reference material, not current firmware state**. These documents were
produced from the owner's stock 1.1.5 unit/dumps and community clients during
2026-12-17/18. The device's stock loader has since been replaced with our own
loader and the clean `moment` firmware is current; use [../GOAL.md](../../GOAL.md)
and [../hardware-capabilities.md](../hardware-capabilities.md) for live state.
Do not execute destructive stock-shell/NAND/SWD commands from these notes
against the owned device.

## Reading order

1. [our-unit-state.md](our-unit-state.md) — 2026-12-17 stock unit baseline
   snapshot (identity, stock flash/partition/SPU/config values).
2. [shell-dump-2026-12-17.txt](shell-dump-2026-12-17.txt) — stock shell command
   help dump (`battery button config crypto dev flash ftl imu mcuboot ...`).
3. [ble-protocol.md](ble-protocol.md) — stock BLE GATT service/UUIDs, protobuf
   command tags, audio/encryption behavior and client findings. Caveat: desk
   synthesis largely from fw 1.1.20/community clients, not all re-verified on
   our 1.1.5 unit.
4. [config-fields.md](config-fields.md) — stock config fields, defaults,
   handlers and BLE/protobuf mapping; [firmware-mods.md](firmware-mods.md) has
   probe-free recipe notes.
5. [firmware-re.md](firmware-re.md), [firmware-re-static.md](firmware-re-static.md),
   [firmware-re-deep.md](firmware-re-deep.md) — stock app/net-core structure,
   storage/crypto paths, static tag map and deeper dispatch notes.
   `firmware-re-static.md` is the canonical static tag/crypto reference; the
   other two add overview/deep handler detail.
6. [vendor-app-source-recovery.md](vendor-app-source-recovery.md) — stock
   storage/capture/FTL page behavior; [backup-dump-re-full.md](backup-dump-re-full.md)
   — full 1 MiB app dump analysis.
7. [mcuboot-stock-fingerprint.md](mcuboot-stock-fingerprint.md) and
   [mcuboot-rea-mining.md](mcuboot-rea-mining.md) — stock MCUboot fingerprint
   and RE ecosystem notes. `mcuboot-stock-fingerprint.md` supersedes
   `mcuboot-rea-mining.md` where they differ.
8. [software-mechanism.md](software-mechanism.md), [simulation.md](simulation.md),
   [rea-tooling.md](rea-tooling.md) — stock/software mechanism notes, Renode
   setup and RE tooling. Simulation/RE tooling is historical local context;
   current build/flash/test is [../../REPRODUCE.md](../../REPRODUCE.md).
9. [research/](research/) — public-doc research notes (secure-boot keychain,
   SPU flash write, watchdog), general reference only.

## Status caveats

- Stock numbers/digests describe the as-received device or supplied dumps;
  current owned artifacts are in `../GOAL.md`, `../evidence/README.md` and
  [../hardware-capabilities.md](../hardware-capabilities.md).
- `ble-protocol.md` may mix 1.1.5 and 1.1.20 evidence; treat field semantics as
  reconstructed and hardware quirks as firmware-version-specific until verified.
- `hardware-research-2026-12-18.md` (now in
  [../archive/history/](../archive/history/)) predates IMU/NAND verification;
  the verified hardware truth table is
  [../hardware-capabilities.md](../hardware-capabilities.md).
- Historical unlock/exploit/pre-lock work is in [../archive/](../archive/) and
  is not required or pending.
