# Software mechanism — probe-free control of the Limitless Pendant (nRF5340)

> **Stock 1.1.5 reference.** The stock loader has been replaced and clean `moment` firmware is current; bootloader-update notes here describe the original system only. See [reference README](README.md) and [GOAL.md](../../GOAL.md).

Unit CEEC651DF709FDA6, stock fw **1.1.5 (0e21a768aec0)**, Zephyr 3.5.99 / nRF Connect SDK, MCUboot.
nRF5340 dual Cortex-M33 (app 128 MHz + net 64 MHz).

Scope of this document: the **software** mechanisms only — what runs over the USB
CDC-ACM shell (`/dev/cu.usbmodem101`, `2fe3:0110`) and over BLE, with no debug
probe and no physical access beyond plugging in the cable. It is a mechanism
reference: how each primitive works and what gates it, stated as fact. It records
no hardware/SWD procedure and makes no recommendation about which path to take.
For the per-field config detail see [config-fields.md](config-fields.md); proofs
are in [ram-exec-proof.md](../archive/exploit/ram-exec-proof.md), [resident-thread-proof.md](../archive/exploit/resident-thread-proof.md),
[rpc-mailbox-proof.md](../archive/exploit/rpc-mailbox-proof.md); raw register captures in
`dumps/unit-state/spu-mpu-probe-2026-12-17.txt`.

---

## Layer 0 — the access primitive: `devmem` as a secure, privileged agent

The stock Zephyr shell exposes `devmem <addr> [8|16|32] [value]`. The shell thread
runs **secure** (SAU_CTRL `0xE000EDD0` = 0, no TF-M) and **privileged**, so a
`devmem` read or write is a raw load/store from the most trusted context on the
app core.

**Read** — every address the app core maps:
- internal flash `0x00000000–0x000FFFFF` (including the MCUboot/loader region — the
  SPU forbids *writes*, not reads), FICR `0x00FF0000`, UICR `0x00FF8000`, SRAM
  `0x20000000–0x2007FFFF`, all peripherals `0x4xxxxxxx/0x5xxxxxxx`, and the
  SCB/NVIC/MPU/SPU register banks at `0xE000xxxx` / `0x50003xxx`.
- Throughput: single read ≈ 54 ms RTT; 8-deep pipelined ≈ 59 words/s ≈ 236–300 B/s.
  The shell RX ring overflows past ~128 B of queued input, so command batches are
  capped near 96 B of text.
- `devmem dump` (≈300× faster) is present but **fires once per boot** on 1.1.5: its
  `getopt` loop never resets `optind`, so the second invocation fails. Re-arming it
  needs a single RAM write to the `optind` word.
- **Net-core flash `0x01000000–0x0103FFFF` is not in the app-core map.** Reading it
  bus-faults and reboots. The net core cannot be read by this primitive.

**Write** — a raw store from the same secure/privileged context:
- **SRAM:** works; volatile. A wrong address faults → watchdog/fatal reboot.
- **SCB / NVIC / MPU / VTOR (`0xE000xxxx`):** works. This is what makes Layer 1
  possible — the shell can reprogram the memory-protection and vector state.
- **Internal flash:** only through the NVMC (`0x50039504` CONFIG → WEN, word stores,
  poll READY `0x50039400`). What the NVMC can touch is decided by the SPU
  FLASHREGION permissions (Layer 3).

A single client lock (`/tmp/pendant-shell-*.lock`) serialises access; the
`pendant.py` wrapper classifies every line (read / reversible / destructive) and
logs reversible changes with old+new values to `dumps/unit-state/control-log.jsonl`.

---

## Layer 1 — running our own code on the app core, from RAM

Mechanism: load position-independent Thumb-2 into a free SRAM hole with `devmem`
writes, make that hole executable, and transfer control to it — entirely in
volatile state, so a reboot reloads stock from the untouched flash image.

**Preconditions, all measured live on this unit:**

| check | register | value | meaning |
|---|---|---|---|
| Core | CPUID `0xE000ED00` | `0x410FD214` | Cortex-M33 r0p4 (ARMv8-M MPU/SPU model) |
| Security | SAU_CTRL `0xE000EDD0` | `0` | whole app (and shell) runs secure |
| SPU RAM 0x20002000–0x2007FFFF | RAMREGION[1..63] `0x50003704–0x500037FC` | `0x17` | EXECUTE+WRITE+READ+SECURE, **unlocked** |
| SPU RAM 0x20000000–0x20001FFF | RAMREGION[0] `0x50003700` | `0x104` | READ+LOCK (the PCD block — unusable) |
| MPU | MPU_TYPE/CTRL `0xE000ED90`/`0xE000ED94` | `0x800`/`0x5` | 8 regions; ENABLE=1, PRIVDEFENA=1 |
| MPU SRAM region | RNR=1: RBAR/RLAR `0xE000ED9C`/`0xE000EDA0` | `0x20002001`/`0x2006FFE3` | `0x20002000–0x2006FFFF`, AP=RW-priv, **XN=1** |
| MPU regions 2,3 | aliases | `0` | unused — Zephyr does not rewrite the MPU per context switch |
| VTOR | `0xE000ED08` | `0x00014200` | vector table base; writable (secure-priv) |
| NVMC | CONFIG `0x50039504` | `0` | read-only mode (Layer 1 must never set it) |

**The single gate is the MPU XN bit on SRAM.** The SPU already permits secure
execute across all usable RAM, so the only thing marking SRAM non-executable is
Zephyr's MPU background region. It is clearable from the shell three ways, each
undone by reboot:
1. clear XN on region 1 — `devmem 0xE000ED9C 32 0x20002000` (same base, XN=0);
2. add a dedicated MPU region for the payload hole (set RNR, RBAR with XN=0, RLAR
   with EN);
3. clear `MPU_CTRL.ENABLE` outright (`0xE000ED94`). Zephyr never re-enables it.

**Transfer of control** — either:
- **Vector hijack:** copy the live table (VTOR=`0x14200`, 16 system + 69 IRQ words)
  into a 512-byte-aligned RAM block, replace one unused-IRQ entry with `payload|1`,
  point VTOR at the copy, enable that IRQ in `NVIC_ISER` and pend it with `STIR`
  (`0xE000EF00`). The payload runs in handler mode and returns with `bx lr`; every
  other vector still points at Zephyr's `_isr_wrapper`, so the OS keeps running.
- **Function-pointer overwrite:** replace a RAM-held `k_timer.expiry_fn` /
  `k_work.handler` with `payload|1` — no VTOR change; needs the struct address from RE.

**Reboot is a complete undo.** VTOR, MPU, NVIC, SPU-live state and all SRAM are
volatile; flash, NAND, UICR and bonds are never written. The only way this layer
can touch persistent state is if the payload itself drives the NVMC — so the
harness hard-refuses writes to `0x50039xxx` and UICR `0x00FF8000`.

**Proven 2026-12-17:** a stub ran from SRAM, marker `0xC0DE1234` read back, no
reboot ([ram-exec-proof.md](../archive/exploit/ram-exec-proof.md)).

---

## Layer 2 — resident thread + RPC mailbox (tethered runtime)

Mechanism: instead of a one-shot IRQ payload, the loaded code calls the
firmware's own `k_thread_create` (at its stock flash address) to spawn a resident
Zephyr thread `ours`. That thread polls a fixed RAM **mailbox**; the host writes
an opcode + args with `devmem`, the thread calls an allowlisted firmware function
and writes the result back for the host to read.

- Each new capability is one allowlist entry (battery/uptime proven; mic/PDM,
  NAND-via-FTL, BLE host are candidates).
- A heartbeat word advances so the host can tell the runtime is live.
- Still RAM-only: reboot = clean slate.
- **Proven:** RPC battery read matched `battery info` byte-for-byte; uptime/cycle
  counters advanced ([resident-thread-proof.md](../archive/exploit/resident-thread-proof.md),
  [rpc-mailbox-proof.md](../archive/exploit/rpc-mailbox-proof.md)).

**Host-side re-establishment.** A reboot or re-plug wipes the RAM runtime. A host
daemon (`tools/usb/reinject_daemon.py`) watches for the USB device to enumerate,
checks the heartbeat word, and re-runs the loader if the runtime is not already
live. It writes nothing to the device beyond what the loader does (RAM only). From
the operator's seat the device behaves as "ours whenever connected", while flash
stays bit-for-bit stock.

---

## Layer 3 — the config surface (vendor-exposed, reversible, survives reboot)

The vendor's own settings are fully controllable over the shell (`config
list/get/set`) and over the matching BLE commands — no code injection, no exploit.
These are stored via Zephyr settings, so they **persist across reboot** (they are
configuration, not a firmware image). Full per-field semantics, BLE tags,
protobuf field numbers and handler addresses are in
[config-fields.md](config-fields.md). The behaviour-level recipes are in
[firmware-mods.md](firmware-mods.md). Summary of what the surface reaches:

- **Capture / DSP:** raw omni PCM, raw PDM, uncompressed beamforming, manual
  beamforming + beam direction index (LIMITLESS_1.4.0 beamformer), store-raw-to-NAND
  — i.e. the full set of audio stream formats the recorder can emit
  (`SetDebugFeatures`, BLE tag 16; fields 1–9).
- **Recorder behaviour:** VAD hang-over (`vad_threshold_ms`), record-while-on-USB,
  sync mode (0 OFF / 1 BLE_BATCH / 2 BLE_REALTIME / 3 WIFI-stub).
- **Housekeeping:** LED brightness, VAD/debug LEDs, BT name, log levels, IMU
  enable, button-press simulation, clock.

Round-trip verified live 2026-12-17 (`led_brightness` 78→60→78;
`should_output_manual_beamforming` + `beamforming_direction` set and reverted).

---

## Layer 4 — image replacement over software transports: the verification mechanism

This section documents **how the stock firmware's image-acceptance works** — i.e.
why a self-built app or bootloader image does not boot when delivered over the
software transports. It is a description of the enforcement mechanism, not a
procedure to defeat it.

### App core — signature verified every boot
- The app-core MCUboot verifies the image's **ECDSA-P256** signature against an
  embedded SPKI trust root (production key, sha256 `95126e31…`, SPKI DER at
  `0x1125F`: `id-ecPublicKey` + `prime256v1`) **before every boot**.
- USB serial-recovery image 0/1 upload (`candidate_serial_image_upload` at
  `0x3BCC`, stock `img_mgmt_upload`, no validate-skip hook) is a raw byte copy with
  **no crypto at upload time** — but MCUboot **re-verifies at the next boot**, so an
  unsigned or own-signed app is rejected and does not run.
- The app slot (`0x14000+`) is itself NVMC-writable (FLASHREGION[5..63]=`0x17`,
  unlocked), so the shell *can* write that region — the boot-time signature check,
  not write-protection, is what rejects a non-vendor image.
- Any **vendor-signed** release is accepted (downgrade/upgrade between vendor
  versions works); only non-vendor images are refused.
- The BLE/USB mcumgr-SMP path lands own-signed app images in NAND `app_secondary`
  (area 3), which is signature-checked at boot — same enforcement.

### Bootloader — SPU-locked and not field-updatable
- FLASHREGION[0..4] (`0x00000–0x13FFF`, the loader + the trust key at `0x1125F`) =
  `0x115`: READ+EXECUTE+SECURE+**LOCK**, **WRITE=0**. LOCK freezes the permission
  until reset, so NVMC writes from app/RAM code cannot modify the loader region.
- No software update transport targets the loader region: serial-recovery/SMP
  image targets are app-primary (0/1), app-secondary (2/area 3), net (3), net
  secondary (area 9) — the loader is not an addressable target.

### Net core — hash-only validation (mechanism + failure modes)
The net-core bootloader B0N (`0x01000000`, build `3686abd4…`) is built with
`SB_VALIDATE_FW_HASH` (NCS default for `SOC_NRF5340_CPUNET`): it validates a
**SHA-256 hash carried inside the image**, with **no P-256 code present** (SHA-256
IV present, curve constants absent; single crypto routine `0x010040AE→0x01004052`).
Mechanism of the serial-recovery update path:
1. image built for `0x01008800` with the B0N validation struct at the tail (magic
   `281ee6de 8fcebb4c 00013502`, target addr, SHA-256 of payload, pubkey+sig — sig
   unchecked), wrapped in an MCUboot header (`ih_magic 0x96f3b83d`, `hdr_size 0x200`);
2. serial recovery entered (side button held at plug-in → red LED → re-enumerates
   `2fe3:0100`, SMP/mcumgr over CDC);
3. uploaded as **image 3** (≤40–48 data bytes/frame); the loader stages it, then
   `boot_serial_uploaded_hook (0xDA96) → network_core_update (0x7BA0)` checks magic +
   reset vector and writes the PCD command at `0x20000000`
   {`0xB5B4B3B6` COPY, src, len, offset `0x8800`};
4. the net B0N copies it in place, hash-checks it, boots it.

Failure modes that make this path destructive in software alone (facts, not advice):
- **Single slot, in-place, no A/B fallback** on the net core; an interrupted copy
  leaves no bootable net app (app core still boots; BLE dead).
- **PCD fail-latch:** on hash/copy failure the B0N writes `PCD_CMD_MAGIC_FAIL
  (0x25BAFC15)` and spins; the state survives soft reset.
- **Provision clobber:** the PCD copy erases sector `0x01008000` (provision record
  `0x010085A8`) — harmless under the hash-only B0N, consequential only if a B0N
  that validates signatures is ever in place.
- **No software backup exists:** the app core cannot read net-core flash (bus-fault),
  so the stock net image on *this* unit was never captured.

---

## One-line mechanism map

| Layer | Mechanism | Persists reboot? | Gate |
|---|---|:--:|---|
| 0 | `devmem` read/write (secure-priv shell) | n/a | none for read; NVMC+SPU for flash write |
| 1 | RAM Thumb-2 payload via MPU/VTOR | no | MPU XN bit (clearable from shell) |
| 2 | resident thread + RPC mailbox; host reinjection | no (host re-establishes) | same as Layer 1 |
| 3 | vendor config surface | **yes** (settings) | none — vendor-exposed |
| 4a | app image replacement | — | ECDSA-P256 verified every boot |
| 4b | bootloader replacement | — | SPU FLASHREGION LOCK + no update target |
| 4c | net image replacement | yes, in-place | hash-only (brick failure modes above) |
