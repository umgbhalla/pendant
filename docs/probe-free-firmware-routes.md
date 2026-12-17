# Probe-free firmware routes + recovery analysis — OUR unit

Device **CEEC651DF709FDA6**, Limitless Pendant, nRF5340 (dual Cortex-M33: app
128 MHz + net 64 MHz), Zephyr 3.5.99 / nRF Connect SDK, MCUboot, stock fw
**1.1.5 (0e21a768aec0)**. Written 2026-12-17 on nemesis, **pure reading** of the
existing RE — no device, no network, no cloud was touched in producing this doc.

Scope: we have **no SWD debug probe and cannot get one**. This document is the
honest map of what the owner can do to run their own code *without a probe*, with
the exact recovery/backup path and failure modes for each route. It consolidates
[probe-free-control.md](probe-free-control.md), [firmware-re-static.md](firmware-re-static.md),
[firmware-re-deep.md](firmware-re-deep.md), [firmware-re.md](firmware-re.md),
[flashing-runbook.md](flashing-runbook.md), [firmware-build.md](firmware-build.md),
[ble-protocol.md](ble-protocol.md) and [hardware/swd-wiring.md](../hardware/swd-wiring.md).

> One-paragraph answer. Without a probe the owner can: read everything, configure
> everything the vendor exposes, pull all recorded audio, **run their own
> app-core code from RAM while tethered to USB with zero persistence (reboot =
> full stock restore)**, and — at real brick risk — **replace the net-core radio
> firmware over USB serial recovery**. The owner **cannot** replace the app or the
> bootloader without a probe. Enabling Wi-Fi needs a firmware rebuild, not config,
> and on this unit the Wi-Fi companion is not even wired up.

## Route summary (risk-ranked)

| Route | Own code? | Persists? | Reversible | Brick risk w/o probe | Verdict |
|---|---|---|---|:--:|---|
| 1. RAM payload harness | app core, from SRAM | **no** (reboot clears) | reboot = full stock | **none** unless payload writes NVMC | **Safe experimentation path — start here** |
| 2. Net-core fw via USB serial recovery | net/radio core | **yes**, in-place | only via SWD (which we lack) | **HIGH** — single slot, no fallback, PCD fail-latch, stock net image not backed up | Only after a probe is in hand, or after a stock-image rehearsal |
| 3. Own app / own bootloader | — | — | — | — | **Impossible without a probe** — do not attempt |
| 4. Wi-Fi enable | needs route 2/3 | — | — | — | Rebuild-only; hardware dormant here anyway |

---

## 1. Running owner code in RAM (tethered, non-persistent) — THE SAFE PATH

Goal: execute our own Thumb-2 code on the **app core**, loaded into free SRAM
over the USB shell's `devmem` write primitive, with **reboot as a complete undo**.
Nothing is ever written to flash, UICR or NAND.

### Is it feasible on this M33 + Zephyr/SPU/MPU build?

Yes, with the standard caveat below. The pieces that make it work are confirmed
against the live device; the one piece that is *not* yet measured on our unit is
flagged explicitly.

**Confirmed on our unit (live `devmem` reads, see dumps/unit-state):**
- `devmem` reads/writes run as the **secure, privileged** shell thread. Writes to
  SCB / NVIC / **MPU** / **VTOR** registers (`0xE000Exxx`) therefore succeed —
  this is exactly the privilege a RAM harness needs (probe-free-control.md §2b).
- **VTOR (`0xE000ED08`) reads `0x14200`** — the live vector table sits at the
  stock image base + 0x200, as expected. A harness copies this table (16 system +
  69 IRQ entries) into a 512-byte-aligned RAM block and repoints VTOR at the copy.
- **CPUID (`0xE000ED00`) = `0x410fd214`** = Cortex-M33 r0p4, so the M33 MPU/SPU
  model (ARMv8-M, execute-never background region) applies.
- APPROTECT = SECUREAPPROTECT = `0x50FA50FA` (debug open) — not needed for this
  route, but confirms nothing is locking the core down.
- A watchdog (`watchdog@18000`) is running; the live thread/stack map
  (dumps/unit-state/usb-survey) shows where Zephyr's own stacks and heap live.

**Not yet measured on our unit (gap to close before running a payload):**
- The doc's claim that feasibility was "checked from live registers" is **only
  partly backed by captured data**. `tools/usb/probe_platform.py` is written to
  read the SPU and MPU state, but **its output is not stored in the repo** (no
  control-log, no saved probe dump), and the `@@HARNESS@@` / `@@SPU@@` sections of
  probe-free-control.md were never filled in. So the **live SPU RAMREGION EXECUTE
  bits and MPU_CTRL value for this unit are currently unknown**. Before loading a
  payload, run `probe_platform.py` and record:
  - **MPU:** `MPU_TYPE 0xE000ED90`, `MPU_CTRL 0xE000ED94`, `MPU_RNR 0xE000ED98`,
    `MPU_RBAR 0xE000ED9C`, `MPU_RLAR 0xE000EDA0` (and the aliased pairs up to
    `0xE000EDC4`). Zephyr enables the MPU with a background region marking SRAM
    **execute-never (XN)**; the harness must override that for the payload's hole.
  - **SPU RAMREGION:** PERM registers `0x50003700–0x50003800` (64 regions of
    8 KiB). PERM bit layout on nRF5340: **bit0 EXECUTE, bit1 WRITE, bit2 READ,
    bit3 SECATTR, bit4 LOCK** (confirmed from `tools/swd/flash.py`, which tests the
    WRITE bit (`& 2`) on the FLASHREGION mirror at `0x50003600`). The payload's
    SRAM hole must sit in a RAMREGION whose **EXECUTE bit is set for the secure
    attribute**. If the SPU clears EXECUTE on that region and the bit is locked,
    that hole cannot run code — pick another region or fall back to the MPU-only
    approach (below). This is the single feasibility unknown.

### What it would take (method, from probe-free-control.md §4)

1. **Pick a free SRAM hole** (4–8 KiB the stock image never touches). SRAM is
   `0x20000000–0x2007FFFF` (512 KiB). Avoid `0x20000000` (the PCD handshake
   block), the IPC/RPMsg shared memory (NCS default `0x20070000–0x2007FFFF`,
   backing `mbox@2a000`/`ipc0`), and everything below the end of the live
   stacks/heap. The exact hole needs the RAM map from the ELF
   (`build/.../usb_firmware/zephyr/zephyr.elf` has symbols) or a live scan.
2. **Load the payload** — PIC Thumb-2 (`arm-zephyr-eabi-gcc -mcpu=cortex-m33
   -mthumb -nostdlib -fPIC`, linked at the hole, `objcopy -O binary`), written
   word-by-word with `devmem <hole+4i> 32 <word>` (~20 words/s), then read back
   and compared. (`devmem dump` / `devmem load` would be ~300x faster but are
   broken on 1.1.5: the getopt `optind` never resets, so each works once per
   boot — see probe-free-control.md §2a.)
3. **Make the hole executable.** Either add one MPU region for it
   (`MPU_RNR 0xE000ED98 = N`, `MPU_RBAR 0xE000ED9C = hole | AP=RW | XN=0`,
   `MPU_RLAR 0xE000EDA0 = (end-32) | EN`) or briefly clear `MPU_CTRL.ENABLE`
   (`0xE000ED94`). **The SPU RAMREGION EXECUTE permission is the hard gate** (step
   above) — the MPU cannot grant execute that the SPU denies to the secure world.
4. **Trigger it via VTOR.** Copy the live table (VTOR=`0x14200`) to the aligned
   RAM block, replace one unused-IRQ entry (e.g. an EGU with its NVIC enable
   clear) with `payload | 1`, write `VTOR 0xE000ED08 = block`, enable the IRQ in
   `NVIC_ISER (0xE000E100 + 4*(n/32))` and pend it with `STIR 0xE000EF00 = n`. The
   payload runs in handler mode and returns with `bx lr`; every other vector still
   points at Zephyr's `_isr_wrapper`, so the OS keeps running.
   *Simpler alternative:* overwrite a RAM-held function pointer (a periodic
   `k_timer.expiry_fn` or `k_work.handler`) with `payload | 1` — no VTOR change,
   but needs the struct address from the RE.
5. **Keep it short or spawn a thread** (kick the watchdog; long work via
   `k_thread_create` at its stock flash address).

### Does a reboot fully restore stock state? **Yes — zero persistence risk.**

This is the whole reason the route is safe. VTOR, MPU, NVIC, SPU-live state and
all of SRAM are **volatile** — a `dev reset` / `kernel reboot` or a power cycle
(internal battery; it comes back on next charge/USB) reloads them from the
unchanged flash image on the next boot. **Flash, NAND, UICR and the bonds are
never written by this route**, so there is nothing to undo. The *only* way this
route can touch persistent state is if the payload itself drives the **NVMC**
(`0x50039504` CONFIG, `0x50039400` READY) to program internal flash — so the
harness must hard-refuse any write to `0x50039xxx` and to UICR `0x00FF8000`. With
that guard, a mistake is at worst a bus fault → watchdog reboot → clean stock.

**Recovery for route 1:** power-cycle. There is nothing to back up first (though
the owner should still pull recorded audio off the NAND via the local client
before experimenting, in case a buggy payload writes NAND and corrupts the FTL;
the harness should also refuse the SPI-NAND write path unless that is the test).

---

## 2. Net-core own firmware via USB serial recovery (hash-only B0N)

This is the **only probe-free route to persistent own code**, and it is the
**single most dangerous thing on the board**.

### Why it is reachable without a probe

The net-core bootloader **B0N** (`0x01000000`, build `3686abd4…`) is built with
NCS's `SB_VALIDATE_FW_HASH` (the default for `SOC_NRF5340_CPUNET`): it validates
only a **SHA-256 hash stored inside the image it flashes** — there is **no P-256
code in the B0N at all** (confirmed: SHA-256 IV present, P-256 curve constants
absent; single crypto routine at `0x010040AE → 0x01004052`). So a net image we
build ourselves, with a recomputed hash and *any* (even stale) signature, boots.
This was proven by axAilotl on a sealed retail unit (BT HCI 5.4 banner came up),
and **our app-core loader is byte-identical to that unit's** (0 differing bytes
vs `bd35f61d…`, production SPKI `95126e31…` at `0x1125F`), so the path applies to
us exactly.

### Exact update flow (USB serial recovery, no probe)

1. **Build a net image for `0x01008800`** — either our NCS v3.4 `hci_ipc` build
   (firmware-build.md: `signed_by_b0_hci_ipc.hex` loads 0x01008800–0x010274c4),
   or patch the stock `net-app-1.1.5-release.bin`. Write the **B0N validation
   struct** at the tail: magic `281ee6de 8fcebb4c 00013502`, target address
   `0x01008800`, **SHA-256 of the payload**, then pubkey + signature (signature
   unchecked by the hash-only B0N). (Our own build's validation record starts at
   `0x01027414`, 176 bytes, first magic words `0x281EE6DE 0x86518483`.)
2. **Wrap in an MCUboot header** (`ih_magic 0x96f3b83d`, `hdr_size 0x200`) whose
   reset vector is `> 0x01000000` (`refs/axAilotl/.../net/upload-net.py --wrap`, or
   our `signed_by_mcuboot_and_b0_hci_ipc.bin`). No app-core signature is checked
   for image 3.
3. **Enter serial recovery:** hold the side button while plugging in USB → **red
   LED** → the device re-enumerates `2fe3:0110` → **`2fe3:0100`** (SMP/mcumgr over
   CDC; the normal app shell is *not* an SMP transport).
4. **Upload as `image 3`** (≤40–48 data bytes/frame, ~128 B frame ceiling; larger
   base64 frames are silently dropped):
   `upload-net.py --port /dev/cu.usbmodemXXX --file our-net.bin`, or `mcumgr image
   upload -n 3`. The loader stages it in its RAM flash simulator;
   `boot_serial_uploaded_hook (0xDA96) → network_core_update (0x7BA0)` checks only
   magic + reset vector, then writes the PCD command at `0x20000000` =
   {`0xB5B4B3B6` COPY, src, len, offset `0x8800`} (handoff
   `0x7BA0→0x79EC/0x7A34→0x78F8`).
5. **The net B0N copies it in place** to `0x01008800` (copy
   `0x010005CC→0x01002608`), hash-checks it (`0x010040AE→0x01004052`) and boots it.
   `os reset` returns EBUSY while copying, 0 when done; then reset.

A **BLE variant** exists (app's mcumgr SMP service `8d53dc1d-…`): net images go to
`net_secondary` (NAND area 9) and reach the same PCD path at next boot — same
risks, plus you are replacing the radio you are talking over.

### Precise FAILURE / BRICK modes — and WHY net core has no fallback

- **No fallback copy; single slot, in-place.** PCD writes directly at `0x01008800`
  with **no A/B staging** on the net core. An interrupted copy (USB drop,
  brown-out) leaves **no bootable net app**. The app core still boots, but **BLE
  is dead** and the app spins polling a dead controller over IPC.
- **PCD fail-latch.** On a hash or copy failure the B0N writes
  `PCD_CMD_MAGIC_FAIL (0x25BAFC15)` at `0x01002680` and its callers (`0x01000622`/
  `0x0100065C`) **spin forever** at `0x01000626`/`0x01000660`. That state survives
  **soft resets** (it lives in RAM the B0N re-reads). Once image 3 can no longer
  reach the net core, **only SWD clears it** (destructive on that part) — or a
  *full power-down*, which on a sealed unit with an internal battery is not
  reliably achievable. **This is the hard brick mode.**
- **Provision clobber.** The PCD copy erases sector `0x01008000`, which contains
  the net provision record at `0x010085A8` (version + `sha256(pubkey)`). Harmless
  with the stock hash-only B0N, but **fatal if a future/own B0N ever validates
  signatures** — then the provision must be restored by other means.
- **Interface mismatch.** The stock app (NCS ~2.6 host) talks HCI over IPC/RPMsg
  to the controller. A different controller build (ours is NCS v3.4 / Zephyr 4.4)
  **must match the IPC endpoint and shared-memory layout**, or BLE never comes up
  even though the net image "booted".

### THE KEY RISK: the stock net image cannot be backed up without a probe

The app core's `devmem` **cannot read net-core flash** — `0x01000000–0x0103FFFF`
is **not in the app core's address map**, so reading it **bus-faults and reboots
the unit** (probe-free-control.md §2a; the tools refuse this range). There is
**no probe-free way to dump our net core**. The only stock copy that exists
anywhere is the community `net-app-1.1.5-release.bin` (payload
`sha256 = 0d00cb8e…`, B0N `3686abd4…`), which axAilotl reports byte-identical
across 1.0.1–1.1.20 — but **ours was never verified against it**, because we
cannot read ours. So if a net write goes wrong, the restore image is an
*assumed-good community binary*, not a backup of this device, and flashing even
that back needs a working serial-recovery/PCD/B0N path (which the failure may
have broken). **Flag this as the gating risk: do not attempt route 2 until either
(a) a probe is in hand to dump+restore the net core, or (b) the path has been
rehearsed end-to-end by flashing the unmodified `net-app-1.1.5-release.bin`
(known-good, proves the pipe without changing behaviour).**

**Recovery for route 2:** none that is probe-free and guaranteed. Best case, the
device is still in serial recovery and you re-upload `image 3` with a hash-valid
image. Worst case (fail-latch or PCD damage), recovery needs SWD — which we do
not have. Treat every net write as potentially one-way.

---

## 3. Why the app core and bootloader CANNOT be replaced without a probe

Do not spend effort here without a probe — it is cryptographically closed.

- **App core: vendor P-256 verified every boot.** The app-core MCUboot verifies
  the image's **ECDSA-P256** signature against the embedded SPKI trust root
  (production `95126e31…` at `0x1125F`; the DER SPKI is `id-ecPublicKey` +
  `prime256v1`) **before every boot**. No private key exists on any device. USB
  serial recovery image 0/1 is a raw byte copy with **no crypto at upload time**,
  but MCUboot **re-verifies at next boot**, so an unsigned or own-signed app
  **will not boot**. (`candidate_serial_image_upload` at `0x3BCC` is stock
  `img_mgmt_upload` with direct-image-upload and no validate-skip hook.) You can
  freely move the app to **any vendor-signed release** (downgrade/upgrade,
  1.1.0↔1.1.20 proven) — but never to your own.
- **App secondary over BLE/USB is useless too:** own-signed images land in NAND
  `app_secondary` (area 3) and are signature-checked at boot — same wall.
- **Bootloader: SPU-locked and never field-updated.** The loader was flashed at
  manufacture and there is **no OTA/BLE/USB-recovery path that reaches the loader
  region** (recovery image targets are app primary 0/1, app secondary 2, net 3,
  net secondary 4 — the loader is unreachable). On a stock unit the loader flash
  is **SPU write-locked** (FLASHREGION PERM; probe-free-control.md §2b, prior-art
  §16–17), so even `devmem`-driven NVMC writes cannot rewrite it. Replacing the
  loader (to swap in our own P-256 key, as axAilotl's rev3 / RePendant do) is
  **SWD-only** — it is step 1 of every own-app install.

Conclusion: **own app and own bootloader require SWD at least once. Without a
probe, route 3 is impossible — attempting it over USB only risks the app slot**
(recoverable via vendor-signed serial recovery, so not a hard brick, but pointless).

---

## 4. Enabling Wi-Fi — requires a firmware rebuild, not config

**Confirmed: config cannot enable Wi-Fi on this firmware.** The stock 1.1.5 app
carries the Wi-Fi *plumbing* (config fields `server_name`/`port_num`/
`upload_method`, `sync_mode 3 = WIFI`, BLE cmds 4/19/20/22/23), but the two
commands that would actually bring the radio up are **dead stubs in this build**:

- **Tag 19 ConnectToWifi** (case `0x207A8`, descriptor `0x77DFC`): empty payload,
  **logs the request and falls through to the generic ack path — no Wi-Fi connect
  call exists in this build** (firmware-re-static.md, firmware-re-deep.md).
- **Tag 23 DisconnectWifi** (case `0x20856`, descriptor `0x77D6C`): same — logs and
  acks, **no radio action**.

So no config value, BLE command or shell setting can make Wi-Fi work: the code
that drives the nRF7002 is simply **not present/linked** in 1.1.5. Turning Wi-Fi
on means **building firmware that actually calls the Wi-Fi stack** — i.e. route 3
(own app), which needs a probe.

On top of that, **the Wi-Fi hardware is dormant on our specific unit**:
`device list` shows **no nRF7002 / QSPI node** (dumps/unit-state/usb-survey:
clock / gpio / entropy / crypto / watchdog / cdc_acm / mbox / ipc0 /
flash-controller / i2c / pwm / spi / nand_flash / bq27427 / lsm6dsm — no Wi-Fi
device). The boot log's `wifi:0` is just an init return code, not a device. (PCB
photos of *other* units do show an nRF7002 `N7002`, so the companion may be fitted
but is not enumerated here.) Net result: enabling Wi-Fi needs **both** a firmware
rebuild **and** a working Wi-Fi device node — and even then, audio currently
leaves this unit only over BLE (or USB via the reads). Keep `server_name`/
`ingest_token` empty regardless.

---

## 5. Recovery / backup checklist + risk-ranked recommendation

### Backup checklist (do these regardless of route)

- [ ] **Pull recorded audio off the NAND now**, via the local client
      (client-runbook.md, limitful). NAND is where your lifelog lives and two of
      four dies already fail at boot (chips 01+03 `Err -3`) — do not assume it is
      durable.
- [ ] **App-core backup is already done and probe-free:** `dumps/flash/` holds the
      full 1 MiB internal flash + FICR + UICR, read over `devmem` (`dump_flash.py`,
      `--verify`). Confirm it is present and hash-stable before experimenting. This
      covers routes 1 and the app side of everything.
- [ ] **Net-core backup is IMPOSSIBLE without a probe** — see §2. The only
      stand-in is the community `net-app-1.1.5-release.bin` (`0d00cb8e…`) + B0N
      `3686abd4…`, *unverified against our device*. Keep a copy, labelled
      "assumed-good, not a backup".
- [ ] **Back up our own signing keys off-laptop** (`dumps/keys/pendant-app-ec256.pem`,
      `pendant-net-ec256.pem`) — only relevant once a probe lets us install our
      loader, but losing them later means SWD again.

### Risk-ranked recommendation

**Safe to try now (no probe, no backup prerequisite beyond pulling audio):**
- All read/config/data operations (probe-free-control.md table rows 1–4): `devmem`
  reads, `config set` round-trips, NAND/FTL introspection, the full BLE command
  surface in the limitful client (avoid destructive tags 7, 10, 25, 27).
- **Route 1 (RAM harness)** — *after* capturing the SPU RAMREGION/MPU state with
  `probe_platform.py` (the one unmeasured gate, §1) and building the payload with
  the NVMC/UICR/NAND write-guards. Reboot is a complete undo; this is the correct
  place to prototype own app-core behaviour.

**Needs the net backup situation resolved first (effectively needs a probe, or a
stock-image rehearsal):**
- **Route 2 (net-core own firmware).** Do **not** flash a modified net image until
  either a probe can dump+restore the net core, or the path has been rehearsed by
  flashing the unmodified `net-app-1.1.5-release.bin`. Only ever flash net images
  whose in-image SHA-256 matches the payload. Battery > 50 %, do not interrupt.

**Never attempt without a probe:**
- **Route 3 (own app / own bootloader).** Cryptographically impossible over USB
  (P-256 verified every boot; loader SPU-locked and unreachable). Trying wastes
  effort and can leave the app slot needing a vendor-signed serial-recovery
  re-upload.
- Any `devmem` write to **NVMC `0x50039xxx`** or **UICR `0x00FF8000`** on the stock
  unit. A wrong APPROTECT write can lock debug for good; NVMC writes to SPU-locked
  regions do nothing useful and risk the loader/app.
- CTRL-AP **ERASEALL** (an SWD operation anyway) — our APPROTECT is already open;
  ERASEALL would wipe the data we are preserving.

### The one sentence to remember

Experiment freely in **RAM (route 1)** — reboot always gives you stock back; be
extremely conservative with the **net core (route 2)** — its original firmware
lives nowhere we can read without a probe, and a bad write there is the one
probe-free action that can truly brick BLE.
