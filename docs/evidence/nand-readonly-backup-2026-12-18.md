# Read-only NAND raw page backup/verifier — selected pages CS1/CS3 (2026-12-18)

Added repeatable read-only raw page dump `nandread <cs> <row> [dump]` to the
clean moment profile plus host verifier `tools/usb/nand_read_backup.py`.
**No array erase/program/load/write and no SET FEATURE/feature modification in
this path**; only READ ID, GET FEATURE config/status reads, PAGE READ 0x13 and
READ FROM CACHE 0x03. Raw contents are stored privately in gitignored
`dumps/nand-readonly/`; evidence below contains hashes/CRCs only.

## Build / flash
- Added static 4352-byte raw page plus 4356-byte full-duplex buffers; query
  repeatable across calls by re-entering SPIM4 from clean CS/aux-high state.
- Latest moment build: raw **507,356 B** / signed **507,507 B**, FLASH **61.33%**
  (507,356/827,226), RAM **331,476 B / 440 KiB (73.57%)**, `imgtool verify` OK
  digest `60abed9bbac228f8b5286cbb15cf991873578b8141a33fc8cc160c5a226fefbf`;
  artifact preserved `build/moment-fw/moment.signed.bin`.
- Flashed through unchanged loader recovery `2FE3:0110` in 43.1 s; device USB
  `2FE3:0113` Pendant Moment; loader unchanged `fee2b4dc…d010`.

## Smoke output
```text
$ nandread 1 0
NANDREAD_BEGIN cs=1 pin=P1.15 row=0 len=4352 status=0x00 ecc=0 config=0x10 crc=a0b6a01c clean=1 rc=0
$ nandread 3 0
NANDREAD_BEGIN cs=3 pin=P1.12 row=0 len=4352 status=0x00 ecc=0 config=0x10 crc=657ae3d1 clean=1 rc=0
$ nandread 1 131071
NANDREAD_BEGIN cs=1 pin=P1.15 row=131071 len=4352 status=0x00 ecc=0 config=0x10 crc=5f96bb22 clean=1 rc=0
$ state → capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF ...
```
All reads `status=0x00 ecc=0 config=0x10 clean=1 rc=0` (ECC enabled main-array
mode, no changes; clean teardown). `nandread` rejects non-2C35 CS, refuses
config != 0x10 without changing features, bounds row 0..131071, wipes raw page
and RX buffers after use.

## Host-verified selected-page backup
`tools/usb/nand_read_backup.py` reads each page **twice**, verifies contiguous
32-byte chunk layout/length=4352, recomputes IEEE CRC32 against device CRC,
checks `clean=1`, saves raw file to private `dumps/nand-readonly/cs<N>-row<ROW>.raw`
and writes `manifest.json` (gitignored). Selected rows `0, 63, 64, 65536, 131071`
on CS1 P1.15 and CS3 P1.12 (10 pages × 2 reads):

```text
NAND_BACKUP cs=1 row=0      bytes=4352 status=0x00 ecc=0 config=0x10 crc=a0b6a01c sha256=53c77e75f74c7f1a... all_ff=0 twice_match=1 clean=1
NAND_BACKUP cs=1 row=63     ... crc=2d103c91 sha256=d8843aba0afbf697... all_ff=0 twice_match=1 clean=1
NAND_BACKUP cs=1 row=64     ... crc=d1a86421 sha256=96db13cccfa4d69b... all_ff=0 twice_match=1 clean=1
NAND_BACKUP cs=1 row=65536  ... crc=117358db sha256=5a151af280c5aa35... all_ff=0 twice_match=1 clean=1
NAND_BACKUP cs=1 row=131071 ... crc=5f96bb22 sha256=fadbd611a18a33a5... all_ff=0 twice_match=1 clean=1
NAND_BACKUP cs=3 row=0..131071 all 5 pages: crc=657ae3d1 sha256=9fe54ab3ac503c24... all_ff=1 twice_match=1 clean=1
NAND_BACKUP_OK pages=10 dir=/Users/zeus/hub/pendant/dumps/nand-readonly
```

- CS1 sample pages all non-blank and distinct; CS3 sample pages all `0xFF`
  (selected rows blank) — distinct dies already proven by unique IDs; selected
  rows do not characterize entire die.
- No device errors, CRC mismatches, or read inconsistencies across double reads.
- Logs: `build/moment-fw/nandread-probe-smoke-2026-12-18.log`,
  `build/moment-fw/nand-readonly-backup-2026-12-18.log`; private dump dir
  `dumps/nand-readonly/` (10 × 4352 B + manifest, gitignored).

## Full-die backup design (not yet run) + bounded driver / single-block plan

Full 512 MiB/die = 131,072 pages × 4352 B ≈ 570 MB raw per die. Current shell-hex
path at 125 kHz SPI ≈280 ms/page SPI alone → ~10 h/die, plus hex serialization;
not practical synchronously. Planned faster path (design only, no writes):
1. Raise read-only SPIM4 clock after ID/ID sanity (e.g. 8–16 MHz, test pattern
   CRC first) → ~3–5 ms/page.
2. Binary USB CDC bulk stream bypassing shell hex: fixed 4352-B frames with
   row/CS header + CRC32, resume-offset handshake, flow-control ACK/NACK,
   timeout quarantine, host writes private dumps and verifies SHA256/manifest.
   Expected ~570 MB/die in ~10–20 min at ~0.5–1 MB/s; no writes/erase/feature
   changes; range checked against chip page geometry.
3. Until that exists, **single-block backup** is practical now: 64 pages ×
   ~0.3 s + dump ≈ 30–60 s over `nandread` + host tool; dump/verify the exact
   target scratch block before any device erase/program.

Bounded raw driver/scratch driver next (host-tested first, no device writes yet):
- Pure-C module with hard range guard `[scratch_block, scratch_block+1)`;
  program/erase APIs reject any block/row outside range, reject bad blocks,
  require WREN→op→wait ready→GET FEATURE checks, and expose no generic shell
  write/erase command.
- Host fake-NAND tests: out-of-range program/erase/load rejections before any
  SPI command; single-block erase→verify all 0xFF→program page→readback verify→
  erase; power-cut injection; only after host pass + owner-approved backup of
  that block, device single-block scratch test with loader untouched.
