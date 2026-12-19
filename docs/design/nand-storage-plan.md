# NAND scratch gate — design + hardware test plan (P0, proposed)

> **Status (2026-12-19): partially executed.** Read-only NAND ID/unique-ID probe and selected-page private backups are done; bounded single-block driver/sim tests pass; **single-block scratch erase/program is compile-checked only — not flashed or executed on hardware.** Ring integration is next. See [evidence/nand-readonly-probe-2026-12-18.md](../evidence/nand-readonly-probe-2026-12-18.md), [evidence/nand-readonly-backup-2026-12-18.md](../evidence/nand-readonly-backup-2026-12-18.md), [evidence/nand-ring-sim-2026-12-18.md](../evidence/nand-ring-sim-2026-12-18.md), [evidence/nand-bounded-driver-sim-2026-12-18.md](../evidence/nand-bounded-driver-sim-2026-12-18.md).

Goal: prove a power-cut-safe, sealed, owner-only external-NAND ring for **≥8 h**
of ambient memory at 24 kbit/s before claiming Ambient/multi-day storage. This is
a plan; **no NAND probe/write/erase has been performed**.

## 1. Facts vs unverified

- **Known (stock shell/baseline, unit fw 1.1.5):** external SPI NAND on
  `spi@a000` / `nand_flash@0`; 4 chip responses, **chips 02+04 good, 01+03
  `Err -3` at boot**. Vendor Dhara-style FTL: 4 KiB page, 64 pages/block
  (256 KiB), 2048 blocks; logical areas include capture
  `[0x300000,0x17700000)` (~373 MiB), app/net secondary and settings/NVS. Our
  firmware has **no NAND driver/FTL**; app/loader live only in internal flash;
  `firmware/moment/src/hwprobe.c` touches no NAND pins.
- **Unverified:** exact part (prior art claims Micron 512 MiB, not owner-verified);
  raw page/OOB/ECC layout; NAND pin map (sources conflict; guessed IMU pins
  overlap NAND CS — do not drive guessed pins); which CS maps to good dies; true
  usable blocks on degraded unit; bad-block map; timing/power behavior; 01/03
  permanence. No readable-NAND backup exists yet.

## 2. Scratch range + guarded bring-up order

1. Confirm NAND pin map from authoritative board DTS/RePendant + stock DTS;
   only then compile a **read-only ID probe** (JEDEC/ONFI/status/ECC per CS; no
   erase/program commands in that binary).
2. Owner-approved read-only raw backup of readable dies to gitignored `dumps/`,
   with hashes and unreadable-range record.
3. Scratch-write build with compile-time + runtime **range guard**: every
   program/erase address must be inside `[SCRATCH_BASE, SCRATCH_BASE+LEN)` on
   raw SPI NAND only; never call internal `flash0`/NVMC/flash_area erase; no
   scratch code in loader; no destructive shell commands exposed.
4. Single-block test (erase → verify 0xFF → program → readback CRC → erase),
   then multi-block ring, then 8 h run, then power-cut drills.

**No-brick guardrails:** loader is single-slot internal MCUboot with no NAND
dependency; NAND cannot brick boot. Keep `recovery` (`2FE3:0110`), loader hash
`fee2b4dc…d010` checked before/after, full-app recovery image; refuse writes on
unverified pins/CS; owner approval required for first erase/program.

Recommended scratch: own raw range on verified good die(s), never vendor blocks
used by stock apps/settings. Post-scan target **720 blocks × 256 KiB = 180 MiB**
+ ~5% spare (~756 blocks) for 12 h ring; minimum **≥525 usable blocks** (480 for
8 h + GC/bad-block reserve). If only one good 128 MiB die (512 blocks) exists,
8 h fails and scope must shrink.

## 3. Layout + retention math (8 h at 24 kbit/s)

- 24 kbit/s = 3,000 B/s → 8 h = 86.4 MB (82.4 MiB) raw Opus; 12.25 MB/h.
- OPNDOP1 framing: 80 B header + `(frames+1) × 68 B` records = **×1.1333** →
  ~97.9 MB (93.4 MiB) for 8 h; segment headers negligible.
- Seal overhead: per-session 256-bit AES-GCM key wrapped to owner key in one
  key block committed first; per segment ~+92 B (nonce/tag/header, <0.05%).
- Segment 60 s = ~204 KB sealed payload; fits one 256 KiB erase block (64 ×
  4 KiB pages) with ~50 KiB slack for page CRC/ECC/commit metadata.
- Ring: 480 blocks = 8 h worst-case allocation (120 MiB; ~94 MiB written); 720
  blocks = 12 h target (180 MiB; 756 with spare). Degraded 256 MiB dies fit 12 h
  at ~70%; full 512 MiB fits ~34 h.
- **Seal-before-commit ordering:** write session key-wrap + commit; capture/encode
  in RAM → seal in RAM → pick next erased block (verify 0xFF) → write block
  header → write sealed payload pages (page CRC32+seq+len) → readback verify →
  write **commit record last** (magic, seq, payload hash, CRC) → readback verify.
  Committed blocks never rewritten; recycle only after synced/trimmed; boot scan
  ignores/re-erases tail block without valid commit. Plaintext never leaves RAM.

## 4. Fault test matrix / pass criteria

**Host (pure-C ring/FTL + simulated NAND image):** fault injection at every
program/erase boundary and before/after commit/key-block writes; torn page/TORN
commit, erase/program verify failure, new bad block, GC wrap-around, reboot scan;
decrypt/decode sealed segments + capacity accounting. **Pass:** zero
acknowledged-but-lost segments; ≥1 in-flight uncommitted may drop; no invalid
segment accepted; no plaintext in image; repeated cut/recover converges.

**Device (after owner approval):** ID/ECC/bad-block read-only map; backup hash;
single/multi-block write/erase/readback; accelerated ring wrap then ≥8 h sealed
capture; resets/reboots mid-program/mid-commit/mid-erase/mid-GC (≥20 cuts/phase;
watchdog reset approximates power loss; true battery-off needs owner-approved
method); boot scan + host sync/decrypt. **Pass:** loader hash unchanged and device
always boots app; 0 lost committed segments; ≤1 in-flight lost per cut; 0
plaintext committed; no bad page accepted; ring self-heals; ≥8 h sealed capacity
and ≥12 h ring on measured good capacity.

## 5. Immediate safe next actions / owner approvals

- **Host-only done (2026-12-18):** seal-only log-structured ring/FTL implemented
  in `firmware/common/storage/nand_ring.{h,c}`; simulated-NAND power-cut
  fault-injection harness in `firmware/tests/test_nand_ring.c` passes every
  erase/page/header/commit boundary, torn commit, corruption rejection, bad
  blocks and wrap eviction (`docs/evidence/nand-ring-sim-2026-12-18.md`).
- **60 s record capacity done:** host harness verified 204,360 B sealed payload
  = 51 pages (max 251,472 B/block), 8 h = 480 blocks/120 MiB, 12 h = 720
  blocks/180 MiB + spare.
- **Read-only identity/backup done (2026-12-18):** `nandprobe` ID + unique-ID
  shows distinct 512 MiB Micron 2C35 dies on CS1 P1.15 and CS3 P1.12 (CS0/2
  zeros); `nandread` + host `nand_read_backup.py` double-read selected raw pages
  privately (`dumps/nand-readonly/`, CRC/sha256 manifest verified). Bounded
  single-block raw driver `firmware/common/storage/nand_bounded.{h,c}` + mock
  tests pass (`docs/evidence/nand-bounded-driver-sim-2026-12-18.md`): hard
  scratch-block guard, no feature writes/forbidden opcodes, erase/program/
  readback/erase + fail/ECC/timeout validated in mock. Still no device
  erase/program; next = targeted single-block private backup then owner-approved
  device single-block scratch test (erase→verify FF→program page→readback→erase),
  then full-die binary bulk dump design (higher SPIM4 clock + binary USB CDC
  CRC/ACK stream).
- **Compile-time-gated device scratch command integrated (not yet flashed/run):**
  `firmware/moment/src/nand_scratch.{h,c}` + CMake gate `PENDANT_NAND_SCRATCH_BLOCK`
  (default `-1` disabled) and `PENDANT_NAND_SCRATCH_CS` (1/3, default 3).
  `nandscratch info` performs no bus access; `nandscratch run
  CONFIRM-ERASE-CS<cs>-BLOCK<block>` requires the exact token, refuses active
  audio/concurrent scratch, initializes the bounded driver (READ ID 2C35,
  B0=0x10, no feature writes), then performs single-block erase → all-64-page
  FF verify → deterministic 4352-B pattern program over 64 pages → full
  readback compare/CRC → best-effort final erase → final all-FF verify → safe
  SPIM4 bus release. Host `tools/usb/nand_scratch_run.py` refuses `--execute`
  unless a complete 64-page double-read private backup manifest from
  `nand_read_backup.py --block <block> --cs <cs>` validates (CS/block, clean,
  config=0x10, CRC/sha256/files) and requires the exact `--token`; default
  invocation is a no-device dry-run. Offline scratch-enabled compile check with
  block 0 / CS3 succeeds (signed 517,083 B / raw 516,932 B, RAM 414,452 B =
  91.99 %, `imgtool verify` OK; evidence
  `docs/evidence/gapfree-continuous-capture-2026-12-18.md`). **No device
  erase/program test has been executed yet**, and no scratch image has been
  flashed.
- **Owner approvals needed before hardware NAND work:** (1) read-only NAND ID
  probe + raw backup on unit; (2) confirm NAND pin map (DTS/RePendant) before any
  probe; (3) accept own raw ring (vs vendor FTL) and first write/erase window;
  (4) accept degraded-capacity result (if <525 usable blocks, no 8 h claim);
  (5) approve physical power-cut method (battery disconnect vs watchdog-reset
  approximation).
