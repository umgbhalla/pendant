# Host NAND ring/FTL + power-cut fault-injection harness (2026-12-18)

Host-only implementation of the P0 external-NAND scratch gate logic. **No
hardware NAND probe, write, or erase was performed; loader/device NAND untouched.**
The device bench in `star-markers-and-bench-2026-12-18.md` runs only internal
flash via the already-verified loader profile.

## Tracked module (`firmware/common/storage/nand_ring.{h,c}`)

Pure C11, no Zephyr/hardware dependencies; all NAND I/O goes through callbacks:

- Geometry: `page_size` (tested 4096 B), `pages_per_block` (64 = 256 KiB),
  `block_count` (8 in harness; device target ≥480 good blocks for 8 h).
- **Seal-only commit:** `nand_ring_append(..., flags)` accepts only
  `NAND_RING_FLAG_SEALED`; any plaintext/unsealed flag returns `-EPERM` before
  touching flash. Only sealed bytes are written.
- **Log-structured block layout:** page 0 = 64-byte metadata header
  (`PNRING01`: record_seq, ring_seq, session_id, payload_len, payload_crc,
  page_count, flags, CRC); pages 1..N = 40-byte page headers (`PNPAGE01`:
  record/page geometry, data_len, payload CRC, per-page CRC over header+data);
  last page = 64-byte commit record (`PNRCMT01`, CRC). Payload and header are
  program+readback-verified before the **commit page is written last**.
- **Boot scan / recovery:** accepts a block only when header+commit match and
  every payload page CRC plus total payload CRC verify; partial/torn blocks are
  ignored and reusable. Bad blocks are skipped via callback, never erased.
- **Ring behavior:** prefers uncommitted good block; otherwise evicts oldest
  committed `ring_seq`; monotonic `record_seq`/`ring_seq`; `nand_ring_read`
  validates and returns exact payload; caller supplies ≥2×page-size scratch,
  no heap in module.
- Device adapters still needed later (owner-approved): raw SPI-NAND page
  program/erase with ECC/OOB handling + range guard `[SCRATCH_BASE, +LEN)`.

## Harness (`firmware/tests/test_nand_ring.c`, `run_nand_tests.sh`)

Simulated NAND image (`malloc`-backed in harness only) with 4096 B pages,
64 pages/block, 8 blocks, bad-block map, and power-cut injection on every
mutating operation (erase/payload page/header/commit) in both partial-prefix
and full-page torn variants.

```text
$ firmware/tests/run_nand_tests.sh
NAND_RING_SIM geometry=4096x64 blocks=8 sealed-only power-cut harness
  basic + reject + corruption: ok
  torn commit rejected: ok
  power-cut injection (all erase/page/header/commit boundaries): ok
  wrap-around + 2 bad blocks + exact records: ok
  60s geometry: sealed=204360 B pages=51 max_payload=251472 B; 8h=480 blocks (120 MiB), 12h=720 blocks (180 MiB) + spare
NAND_RING_SIM_OK sealed_only=1 plaintext_never_committed=1 power_cut_all_boundaries=1 bad_blocks=1 wrap_eviction=1 record60s_51pages=1
```

Checks performed:
- Sealed records (100 B, 4057 B/2 pages, 1 B) append/readback exact after
  simulated reboot; plaintext/unsealed flag rejected with zero flash mutations;
  plaintext marker never present in image; corrupt payload byte causes the
  affected block to be rejected while other records remain readable.
- Torn commit page rejected (not accepted as valid).
- Power-cut at every mutating boundary (erase, payload pages, header, commit;
  partial and full-page prefixes): all previously acknowledged records survive
  and verify; an in-flight record is either absent or exact (never corrupt);
  reopened ring accepts a new record and preserves prior records.
- 20-record wrap-around across 6 usable blocks (blocks 1/5 marked bad): latest
  records 15..20 exact and readable, old evicted record gone, no writes ever
  attempted on bad blocks (`bad_ops=0`).

- 60 s record geometry verified: OPNDOP1 60 s = 204,148 B plaintext → OPNDES1
  sealed stored payload 204,360 B = 51 pages (4056 B data/page), fits one
  256 KiB block (max payload 251,472 B across 62 payload pages); 8 h = 480
  blocks / 120 MiB, 12 h = 720 blocks / 180 MiB + GC/bad-block spare.

This completes the **host-only ring/FTL + fault-injection harness** portion of
`docs/nand-scratch-gate-plan-2026-12-18.md` including 60 s record geometry and
capacity accounting. Owner approval is still required before read-only NAND ID
probe/raw backup/first erase-program, and before physical power-cut drills.
