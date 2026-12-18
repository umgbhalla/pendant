# Bounded single-block raw NAND driver + host mock tests (2026-12-18)

Host-only implementation and verification of the bounded raw driver / hard
single-block scratch guard. **No device erase/program/load/write was performed**;
driver is not yet wired to a device shell write path.

## Driver (`firmware/common/storage/nand_bounded.{h,c}`)

- Pure C, command-backend `xfer(io, cs, tx, rx, len)` callback; requires
  `cs` in `{1 (P1.15), 3 (P1.12)}`, `scratch_block` 0..2047, caller-provided
  `tx_work`/`rx_work` ≥ 4356 B (no heap).
- `nand_bounded_init` checks optional bad-block callback, READ ID `0x9F`
  (must be Micron `2C35`), GET FEATURE B0 config must be `0x10` (refuses rather
  than changing any feature), marks driver ready.
- Hard guard on every operation: block must be `< 2048` AND exactly equal to
  `scratch_block`; page must be `< 64`; data length 1..4352. Out-of-range calls
  return `-EPERM`/`-EINVAL` **before any SPI transfer**.
- Only commands emitted: READ ID `0x9F`, GET FEATURE `0x0F`, WREN `0x06`,
  BLOCK ERASE `0xD8`, PROGRAM LOAD `0x02`, PROGRAM EXECUTE `0x10`, PAGE READ
  `0x13`, READ FROM CACHE `0x03`. No SET FEATURE/RESET/WRDI/generic command.
- Erase sequence WREN→ERASE(row=block*64)→poll C0 ready/error; program sequence
  WREN→PROGRAM LOAD (column 0 + up to 4352 raw bytes)→PROGRAM EXECUTE(row)→poll
  ready/error; read sequence PAGE READ(row)→poll ready (reject ECC codes
  2/4/6/7)→READ FROM CACHE column0 4352 B. Poll timeout 1000 iterations with
  backend delay callback.

## Host mock tests (`firmware/tests/test_nand_bounded.c`, `run_nand_bounded_tests.sh`)

Mock emulates SPI NAND command state machine (ID `2C35`, B0 `0x10`, WREN state,
erase/program/page cache, status/E_FAIL/ECC/timeout injection, forbidden opcode
tracking, 4352-byte raw pages).

```text
$ firmware/tests/run_nand_bounded_tests.sh
NAND_BOUNDED_SIM scratch_block=123 pages=64 raw=4352
  init/identity/config/buffer guards + bad block: ok
  range guards + erase/program/readback/erase + fail/ecc/timeout: ok
NAND_BOUNDED_SIM_OK hard_single_block_guard=1 no_feature_write=1 no_forbidden_opcodes=1 erase_program_readback=1 fail_ecc_timeout=1
```

Verified:
- Rejects invalid die cs (0/2), bad scratch block, short buffers, bad block,
  wrong ID, changed config `0x11` (without any flash mutation).
- Out-of-range block/page/length/NULL calls return errors with **zero** SPI
  transfers and zero out-of-range attempts reaching backend.
- Single-block erase → every raw page reads all `0xFF` → program full 4352 B
  page 7 and partial 100 B page 63 → readback exact (rest of page stays `0xFF`)
  → erase again → all `0xFF`; `erases=2`, `programs=2`.
- Status E_FAIL on erase/program returns `-EIO`; ECC uncorrectable read returns
  `-EIO`; stuck-busy poll returns `-ETIMEDOUT`; `forbidden=false` throughout
  (no SET FEATURE/RESET/unknown opcode ever sent).

## Single-block scratch device test plan (not yet run; owner gate)

1. Choose a target block on CS1 or CS3 only after read-only inspection of its
   64 pages via `nandread`/host backup into private `dumps/nand-readonly/`
   (64 × 4352 B ≈279 KiB; ~30–60 s at current read-only shell path).
2. Integrate bounded driver behind a narrowly scoped shell command that accepts
   no block argument (uses compile-time/configured `scratch_block`) and requires
   an explicit confirmation token; range guard remains hard-coded; keep loader
   recovery and full-app image untouched.
3. Host-simulated single-block test first (already green above); then device
   one-shot test: erase scratch block only → read all 64 raw pages verify all
   `0xFF` → program one known pattern page → readback verify → erase again +
   verify. Reject any command outside scratch block before SPI.
4. Power-cut/reboot drill after commit record later; only after single-block
   success proceed to 60 s sealed-record ring device integration with our
   `nand_ring` layout/range guard.
5. No device erase/program until owner approves this exact single-block test
   and its private backup manifest exists.
