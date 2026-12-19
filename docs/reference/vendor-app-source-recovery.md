# Pendant 1.1.5 vendor storage and capture pages

The firmware tracks **three different measures of progress**. The producer counts attempts, the worker assigns page indexes, and the checkpoint records a snapshot of both. A full ring drops new pages. An I/O failure can leave a gap inside the readable range. A cumulative delete can move the lower bound even when a trim fails. These distinctions matter when interpreting missing audio or a sync after restart.

## Evidence and scope

**Observed** means decoded instructions, literal bytes or a stated host calculation. **Inferred** means a reconstructed name, purpose or consequence. **Unknown** marks limits of this analysis. All names in pseudocode are local. Addresses are hexadecimal file offsets and Thumb PCs with bit zero clear, except explicit RAM addresses. Ranges of instructions include the last listed instruction. Structure offsets are hexadecimal, numbers in pseudocode are decimal unless prefixed.

Offline only. Input `dumps/flash/app_00000000-00100000.bin`, SHA-256 `35e53f26030646a477e7f0ac6f79ae94fc08eb757a90782debb99ea39bfe19a2`. Independently hashed bytes [0x14000,0x93D43) as `94d38ea4f7cc8a273081ec6f5b76c87ab8b12bb11af08dd50c7c0016cd146eeb`, matching [backup map, line 26](backup-dump-re-full.md#L26). No older tail code, external NAND contents, device access or firmware execution. Used GNU Arm objdump with the full dump at VMA 0. Example for the central switch and its table, from the repository root:

```sh
arm-none-eabi-objdump -D -b binary -marm -Mforce-thumb --start-address=0x1f216 --stop-address=0x1f244 dumps/flash/app_00000000-00100000.bin
python3 -B - <<'PY'
import struct
with open("dumps/flash/app_00000000-00100000.bin", "rb") as f:
    f.seek(0x1f244)
    print([hex(0x1f244 + 2*h) for h in struct.unpack("<8H", f.read(16))])
PY
```

Prior map [firmware-re-deep lines 32–53](firmware-re-deep.md#L32) identifies the FTL entry points. [Static map lines 66–82](firmware-re-static.md#L66) summarizes the ring. [BLE lines 123–132](ble-protocol.md#L123) supply schema names. The following analysis separates the protobuf, sector and state record. Embedded assertion line numbers come from immediate operands paired with `WEST_TOPDIR/pendant/src/storage.c` at 0x84087. They identify checks, not recovered source files.

## Ranked recovery and call graph

**Observed** direct branches and indirect data flow. Labels are **inferred**. Queue arrows cross thread boundaries.

1. **Capture lifetime** — 0x1F80C append or 0x1FB98 flush → 0x1EC08 submit → pointer queue → 0x1F0A0 worker → 0x1F054 → 0x66EE6 free count → 0x4D880 write. Readback 0x226FC → 0x1ED40 → 0x1E930 → worker op 0 → 0x4D6F8. Encoder callback 0x676B2.
2. **Persistence** — 0x1EA9C startup → 0x1E5EC defaults → 0x1E72C info read → validation → 0x1E868 checkpoint → optionally 0x1E818 replace → 0x1E798 info write → 0x4D880. Final sync 0x4DCE8. State printer 0x1E4D4 independently names the fields.
3. **Reclamation** — 0x202B2 command case → 0x1EDA4 cumulative delete → 0x1E930 → worker op 1 → 0x4DC30. State reset 0x1F61C follows a separate path.
4. **Metadata operations** — worker ops 2–7 handle slices, replacement, patches, protobuf and sync. These are internal opcodes, independent of BLE tags.

Function extents from prologues, returns, tail branches and literal pools include 0x1E5EC–1E70C, 0x1E72C–1E782, 0x1E798–1E802, 0x1E818–1E862, 0x1E868–1E8C6, 0x1E930–1E9A8, 0x1E9DC–1EA74, 0x1EA9C–1EBC8, 0x1EC08–1ED0A, 0x1ED40–1ED8C and 0x1EDA4–1EE3A. Worker 0x1F0A0–1F5F4 includes data at 0x1F244–1F253 and 0x1F374–1F3D3. Do not disassemble those bytes as cases.

## State and geometry

**Observed.** Let S = 0x20003C38 and A(i) = S + 0x30 + 0x20*i. The printer at 0x1E4D4–1E59C pairs loads with strings at 0x83E7D–83F44. The constructor clears 148 bytes at S+4 and writes 0x04315650 at S (0x1E5F0–1E602). The saved object spans 152 bytes.

| S offset | Width in bytes | Meaning and evidence |
|---|---:|---|
| 00, 03 | 3, 1 | ASCII PV1, version 4 in little-endian order. Printer 0x1E4E8 |
| 08 | 8 | instance, filled via 0x37AA8 at 0x1E60A, printed at 0x1E4F0 |
| 10 | 4 | run, zero initially, increment at 0x1EB6E–1EB72 |
| 18 | 8 | timestamp from 0x6720A at 0x1E8A0–1E8A4 |
| 20, 24 | 4 each | sync_count, session at 0x1E524 and 0x1E530 |
| 28 | 1 | area count 3 at 0x1E642 |
| 30, 50, 70 | 32 each | area records |
| 90 | 4 | CRC of S[0:0x90] at 0x1E872–1E87E |
| 94 | 4 | copied with state, outside CRC. Meaning unknown |

Within A, +00 is type (byte), +04 start_page and +08 num_page (u32), +10 seq (64 bits), +18 page_oldest and +1C page_newest (u32). See 0x1E54C–1E592. Other bytes may be padding. **Inferred** name `next` for page_newest because the read test excludes it and 0x1EF10–1EF18 returns it minus one. Indexes are per area. The app uses area 2 for capture. These numbers differ from the flash-map IDs in [app audit lines 74–79](../archive/exploit/app-priv-paths-audit-2026-12-18.md#L74).

| Area | Type | Start sector | Sector count | Exclusive byte end | Role |
|---:|---:|---:|---:|---:|---|
| 0 | 0 | 0 | 0x10 | 0x10000 | info, state in slot 0 |
| 1 | 2 | 0x200 | 0x100 | 0x300000 | same type as capture, use unknown |
| 2 | 2 | 0x300 | 0x17400 | 0x17700000 | capture, 95,232 sectors |

0x1E60E–1E646 installs byte pairs. 0x1E652–1E6A4 rejects low 12 bits in either value, shifts both by 12 and checks end against 0x4DD80's result. 0x1E6CE–1E6F6 requires ordered non-overlap and at least 16 info pages. Failure returns −22 at 0x1E68A. Gaps are allowed.

### Startup and checkpoint decisions

**Observed.** 0x1EAA0 checks device 0x76EA4, returning −19 if unavailable. After successful defaults, r0 is zero at 0x1EACA, so the read uses slot 0. P = 0x20015F8F is the shared info buffer and D = P+0x10. The following is a transcription of 0x1EAD2–1EB74.

```text
accept = read_ok and u32(P+12) == 152
      and (u32(S) & 0xffffff) == 0x315650
      and D[3] == 4 and crc32(D[0:144]) == u32(D+144)
      and D[40] == 3
for i in 0..2:
    accept &= stored_start[i] == A(i).start and stored_count[i] == A(i).count
if accept:
    copy(S, D, 152)
    S.run += 1
rc = checkpoint()
```

The register distinction matters. 0x1EAFC–1EB08 loads the low three magic bytes from **S**, the initialized RAM object. 0x1EB0A loads version from **P+19**. The log at 0x8412E groups magic, version and CRC together. The stored magic participates in CRC, but this block does not independently compare it to PV1. Geometry comparisons cover only start and count (0x1EB3A–1EB62). Failed load or mismatch leaves defaults in place. No sector scan occurs before checkpoint. On success 0x1EB84–1EBC2 starts a timer, selects area 2, starts payload handling, registers a watchdog and sets ready at 0x20015F8E.

**Observed checkpoint algorithm** at 0x1E868–1E8C6 and 0x1E818–1E862:

```text
if crc32(S[0:144]) != S.crc:
    stats[+0x2c] += 1
    S.sync_count += 1
    S.timestamp = time_6720a()
    S.crc = crc32(S[0:144])
    rc = replace_info(0, S, 152)
    if rc != 0: return rc
return ftl_sync()
```

The successful replace tail-branches back to checkpoint at 0x1E858. With unchanged RAM the second comparison takes the sync-only path. A clean state still calls sync. **Inferred** sync_count measures attempted dirty snapshots. RAM CRC changes before the write. If the write fails and RAM stays unchanged, the next comparison can skip rewriting the record. Actual persistence after a fault is **unknown**. The timer path at 0x1F216–1F222 ignores the checkpoint result, whereas op 7 returns it.

## From chunks to sectors

**Observed.** The builder at B = 0x20003CD8 has 4032 bytes of payload followed by a stream at B+0xFC0. 0x66EF2–66F54 initializes the stream with 0x47A1C and writes two varints. Field 1 uses B+0xFE0 from 0x67206, field 2 uses B+0xFD8 from 0x67202. 0x716F6 forms `(field << 3) | wire_type`. **Inferred** absolute and uptime milliseconds match the schema. 0x1FD90–1FDB8 computes a base plus elapsed time. 0x6720A divides the adjusted value by 1000 for the outer timestamp.

0x1F80C–1F88A locks the builder, saves bytes written at B+0xFCC and, for a positive signed time argument, writes the low-word difference from B+0xFD8 into the chunk. It emits field 3, wire type 2, then calls 0x47B7C with descriptor 0x78848. On failure it restores the old length, submits only that prefix, resets the builder and retries once. A second failure also submits the saved prefix and resets before returning false. The submit result is overwritten at 0x1F87A. Explicit flush 0x1FB98–1FBB8 first drains pending work via 0x1F970, submits, then reinitializes. The pending path 0x1F898 calls 0x21158 at 0x1F8D2 before append at 0x1F948. The sector CRC below covers the resulting bytes.

**Observed session transition.** 0x1E9DC checks area ≤2 (storage.c line 572). Under mutex 0x200032C8, a prior active area causes a marker with argument 1, flush and op 7. Even if op 7 returns an error, 0x1EA38–1EA48 increments S.session and installs A(i) at 0x2000873C. After unlock it emits marker 0 through 0x66F58. Startup and calls at 0x23586, 0x235F0 and 0x2365A all pass area 2. **Inferred** markers 1 and 0 mean stop and start.

### Packed capture sector, 4096 bytes

| Offset | Bytes | Observed producer and consumer |
|---|---:|---|
| 00, 01 | 1 each | constant 1, area = (active − A(0)) >> 5 at 0x1ECC2–1ECCA |
| 02, 06 | 4 each | session, run at 0x1ECDA–1ECE8 |
| 0A | 8 | current area seq before increment at 0x1ECCE–1ECD6 |
| 12 | 4 | worker assigns next at 0x1F174–1F178 |
| 16 | 8 | 0x6720A result at 0x1ECEC–1ECF4 |
| 1E–37 | 26 | initially zero. No other use established here |
| 38 | 4 | encoded byte count at 0x1EC80 |
| 3C–FFB | 4032 | encoded prefix copied at 0x1EC74–1EC7C, remaining bytes initially zero |
| FFC | 4 | CRC over first 4092 bytes at 0x1F180–1F18A |

The producer zeroes the sector at 0x1ECB0–1ECB8. The builder limit equals 4096 − 60 − 4. The BLE path independently reads +02, +06, +0A, +0E and +12 at 0x2287A–228B4. 0x228B6–228BC installs Thumb pointer 0x676B3 and the page pointer. Callback 0x676B2–676CE emits a field tag then passes page+60 and length at +56 to 0x71702, which writes length and data. **Inferred** the protobuf is nested directly from this slice. The sector header, unused space and CRC stay outside that field.

### Two counters, two drop points

**Observed** equivalent control flow. Statistics offsets are bytes from 0x20003BD0. The names describe the increments.

```text
submit(data, n):                              # 0x1EC08
    lock session, require active              # storage.c:316
    p = try_alloc(0x200031a0)
    if p: initialize_header(p, active.seq)
    else: stats[+0x0c] += 1
    active.seq += 1                           # 0x1EC58–1EC66 on both paths
    unlock session
    if no p: return -12
    copy payload, set length, enqueue pointer, signal
    return 0

consume(p):                                   # 0x1F138, 0x1F0F4
    require p.area <= 2                       # storage.c:943, helper line 930
    a = A(p.area)
    if u32(a.count + a.oldest - a.next) == 0:
        stats[+0x14] += 1
        release(p)
        return
    p.index = a.next
    p.crc = crc32(p[0:4092])
    if write(p, a.start + p.index % a.count, 1) != 0:
        stats[+0x18] += 1
    a.next += 1
    release(p)
```

Free count is literal arithmetic at 0x66EE6–66EF0. The worker tests zero, then uses UDIV and MLS at 0x1F19E–1F1A2. Success branches directly to 0x1F1FA. Error accounting at 0x1F1F2 falls through to the same increment at 0x1F1FC–1F206. **Inferred** a sequence gap can arise without a page-index gap. A failed write can consume an index without storing a new page. Enqueue success alone proves neither write nor checkpoint. No automatic eviction in this worker.

## Worker protocol and readback

**Observed.** 0x1E930–1E9A8 serializes callers with mutex 0x200032B4, puts a request on 0x20003484, signals 0x20003598, waits with all-ones timeout on 0x200034B8 and returns the word at request+4. Queue assertions reference lines 642 and 648. The worker checks shutdown and ready at 0x1F0BC–1F0F2, services pointer queue 0x200034EC first, then timer and one request when no pointer is available. The reply at 0x1F30A–1F33C asserts put success at line 1462.

The request is 24 bytes (zero fill 0x1ED6E–1ED74). Opcode byte +00, result +04, union words x/y/z/w at +08/+0C/+10/+14. The worker uses frame base r7+32. TBH at 0x1F240 uses halfwords at 0x1F244. Above 7 returns −22.

| Op | Target | Inferred name and observed behavior |
|---:|---|---|
| 0 | 0x1F254 | read(x index, y area pointer, z output). x ≥ next returns −11, x < oldest returns −34. Read one mapped sector. I/O −5, CRC mismatch −77, success 0 |
| 1 | 0x1F3D4 | trim(x index, y area pointer). Outside [oldest,next) returns −34. Same mapping, one sector. Failure increments stats+0x24 and returns −5 |
| 2 | 0x1F428 | info slice(x low byte, y destination, z length pointer, w offset). On successful read, length >4064 or offset past length yields zero bytes with success. Else copy min(requested, length−offset) |
| 3 | 0x1F482 | replace info(x low byte, y source, z length) via 0x1E818. Length >4064 returns −34 |
| 4 | 0x1F492 | patch info(x low byte, y source, z length, w offset). Check computed end ≤4064, else −34. Read, set length to max(old,end), copy at offset, write and checkpoint on success |
| 5 | 0x1F4F2 | decode info(x low byte, y descriptor, z destination). Length >4064 returns −2. 0x4811C → 0x71800, decode failure −22 |
| 6 | 0x1F56C | encode info(x low byte, y descriptor, z source). 0x47A1C → 0x47F24 with 4064 limit. Failure −12. Success stores length, zeroes unused payload, writes and checkpoints |
| 7 | 0x1F4E6 | checkpoint and return status |

Info slots use their own format. 0x1E72C and 0x1E798 require slot < A(0).count, else −22. They map to A(0).start + slot and convert I/O errors to −5. The writer clears P[0:12] and P[4080:4096]. P+12 is length and P+16 begins 4064 bytes. No capture-style trailing CRC is added here. Slot 0 carries its CRC inside S at page offset 0xA0.

**Observed read errors.** 0x1F2B0–1F308 compares the CRC. On mismatch 0x1F2CC calls the byte search at 0x7522A with r1 = r4 = 0 from the successful read. No zero byte selects the “all 0xff” message at 0x8440B. This test cannot establish that every byte is FF. Both messages give −77 and increment stats+0x20. Read I/O errors increment stats+0x1C. The upload function at 0x22690 takes a cursor pointer and mode. It selects Batch for 2 and Real-time otherwise at 0x226A2–226B0. A signed negative cursor is reset to zero with return −22 at 0x226E2–226F0. At 0x22704–22782, −11 exits without moving the cursor, −34 resets it to oldest for mode 2 or next−1 otherwise (0x1EEC8, 0x1EF10). For −5 or −77 the branches at 0x22784–22846 prepare a metadata-only result with null callback and status byte at 0x20005458+0x2C (store at 0x227C4). I/O selects 2 at 0x22818 and CRC selects 1 at 0x22796. The fallback takes session, run and sequence from 0x200057D0, increments the cached 64-bit sequence and uses the requested index (0x2279A–227C4). The logs at 0x86249 and 0x86298 describe skipping the page. **Unknown** whether a client received any particular result.

## Deletion, reset and persistence

**Observed.** Command 7 loads the cutoff at 0x202B4 and passes area 2 at 0x202CC–202D0. 0x1EDA4 checks area (line 691), locks 0x200032B4, and requires oldest ≤ cutoff < next. An old or future cutoff returns −34 without trimming. For a valid cutoff:

```text
first_error = 0
while oldest <= cutoff:
    rc = request(1, oldest, area)
    if first_error == 0: first_error = rc
    oldest += 1
return first_error
```

0x1EE18–1EE20 preserves the first nonzero result. 0x1EE22–1EE2E increments even on failure. No explicit checkpoint in this loop. **Inferred** a failed delete response can coexist with a changed logical range. For example, with [8,12) and cutoff 9, a failure on 8 followed by success on 9 leaves [10,12) and returns the first failure. This is a control-flow example, not a device test.

0x1F61C–1F666 locks, constructs defaults and checkpoints. Unlike 0x1F6B8, which calls 0x4DD9C, this reset path contains no bulk NAND clear or capture-sector trim loop. Interpret “wipes all audio” in [static map line 54](firmware-re-static.md#L54) as logical loss of the prior index range. Physical erasure, recoverability and power-loss ordering remain **unknown**.

## Independent CRC check and remaining work

**Observed.** 0x6B22E passes seed zero to 0x2BB28. The latter complements on entry and exit, processing low then high nibble with the 16 little-endian words at 0x7AA20. For each nibble n use `c = (c >> 4) ^ table[(c ^ n) & 15]`. Table[8] = 0xEDB88320. A host transcription using the extracted table matched Python zlib.crc32 for ASCII 123456789 (CBF43926), 4092 zero bytes (603B0489) and 4092 FF bytes (6E909C7C). These are synthetic checks, not recovered recordings.

**Unknown, in priority order**

1. Determine when a logical write or trim survives restart. Trace the dirty cache, map sync and resume below 0x4D880, 0x4DC30 and 0x4DCE8. No durability guarantee follows from the application counters.
2. Complete the pending audio path at 0x1F898 and callbacks 0x67490/0x674B6. Establish the relationship between codec frames, encryption batches and individual chunks. A sector alone does not define a fixed duration.
3. Identify all clients of area 1 and info slots 1–15, including the settings cache at 0x1E340. Resolve unused bytes and instance generation. Confirm the timer period from the kernel timebase before assigning a wall-clock checkpoint interval.
