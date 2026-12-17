# Pre-lock loader replacement: feasibility and safe validation plan

Status: **design only**. No device interaction, flash writes, recovery upload,
build, or install was performed for this document. The pre-lock primitive is
not yet known or demonstrated.

This records the verified memory map and constraints, evaluates the three
candidate primitive classes, and defines offline validation gates. It is not
an executable payload, exploit recipe, or MCUboot trailer specification.

## 1. Facts and confidence

### Confirmed map

| App-core address / area | Size | Meaning |
|---|---:|---|
| `0x00000000–0x00013FFF` | `0x14000` / 80 KiB | Stock MCUboot loader. Readback SHA-256: `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`. |
| `0x00014000–0x000FFFFF` | `0xEC000` / 944 KiB | Internal app primary. Single internal primary slot; reaches the end of the 1 MiB app-core flash. |
| `0x20000000–0x2007FFFF` | `0x80000` / 512 KiB | App-core SRAM. |
| `0x01000000…` | 256 KiB net-core flash | Separate network core; not a staging extension of app-core flash. |
| NAND FTL areas | Logical areas | App secondary and scratch are external SPI NAND/FTL-backed areas. These are flash-area IDs/logical storage, **not** app-core addresses. Their logical mapping is not a raw physical address map. |

Stock MCUboot executes from its image at address zero. Its initial vector
contains SP `0x2004F860` and reset PC `0x000047D5` (Thumb); Renode has confirmed
that the reset handler executes from the loader image. The SP is evidence of a
RAM stack, **not** evidence that MCUboot copies or executes loader code from RAM.
No evidence found here establishes any MCUboot RAM-execution facility.

The app's vector table is at `0x14200` (the signed-image header occupies
`0x14000–0x141FF`). App-side RAM execution has been demonstrated, but that
demonstration depends on a running app and does not transfer across reset into
MCUboot.

### Protection and boot ordering

- The stock loader calls `fprotect_area(0x0, 0x14000)` immediately before
  handing off to the app. In the running app, SPU FLASHREGION[0..4] cover
  `0x00000–0x13FFF`; measured permissions are `0x115` (read/execute, secure,
  locked; no write). App-side writes cannot unlock or write these regions until
  reset.
- The stock loader region is consequently writable only during its own
  pre-lock boot execution, subject to the actual reset-time SPU/NVMC state.
  The exact reset defaults have not been independently measured in this work.
- SPU protection is not the only constraint: NVMC flash operations, flash-area
  bounds, execution from the same flash bank, vectors/interrupts, and reset
  recovery all matter.

Sources: [firmware-re.md](firmware-re.md) §§1, 2, 3;
[spu-flash-lock-findings.md](spu-flash-lock-findings.md);
[mcuboot-stock-fingerprint.md](mcuboot-stock-fingerprint.md);
[simulation.md](simulation.md); [ram-exec-proof.md](ram-exec-proof.md).

## 2. Payload/staging feasibility by primitive class

The desired end state is a loader image no larger than `0x14000`, with a
correct vector table and a tested own-key verification chain. A new loader
does not need a vendor signature, but it does need to be complete and valid:
MCUboot is the trust root, and a partial or mis-sized write can leave no
bootable recovery path.

### A — arbitrary pre-lock flash write/erase

This primitive would need to establish both **destination control** over
`0x00000000–0x00013FFF` and a safe source for the replacement bytes. Merely
finding an out-of-bounds write in a flash-area client is insufficient: normal
area APIs may still reject or translate offsets, and code executing from a
region being erased cannot be assumed to continue safely.

At the architectural level, viable routes would require one of:

1. A proven mechanism to stage and run a complete flash-operation routine from
   SRAM while the loader is being changed; or
2. A proven loader-controlled operation that copies the staged image into the
   loader range without executing code or reading required constants/vectors
   from the range being modified.

Neither route is established. SRAM staging would have to survive long enough
to finish the transaction and verify it; the routine's dependencies,
interrupt behavior, stack, and error path would all need independent review.
Do not assume app-shell RAM code, app linker symbols, or a RAM buffer accepted
by serial recovery is available in MCUboot.

**Assessment:** potentially addressable only after the primitive's exact
source, destination, bounds, and control-flow effects are proven in an offline
model. No payload, flash-operation sequence, or memory-write recipe is defined
here.

### B — code execution in MCUboot before `fprotect_area`

Code execution in the pre-lock window is a stronger primitive, but it does not
by itself solve byte delivery, RAM placement, flash erase/program semantics,
or safe reset. A design would still need a separately verified loader-sized
image, a reliable source of those bytes, a RAM execution environment independent
of the loader pages, and a way to detect incomplete writes before reset.

Potential byte sources to investigate statically are:

- Data already staged in an app/NAND flash area and readable through a
  bootloader-supported flash-area interface.
- Data accepted by the serial-recovery parser into its existing receive
  buffers.

Neither source is known to provide a safe arbitrary destination or an
MCUboot-to-SRAM handoff. Recovery's documented image targets are app/net
targets, not the loader. Its receive-size/buffer constraints are not a loader
delivery protocol.

The NVMC block is at `0x50039000`; the repository's register notes identify
CONFIG at `0x50039504` and READY at `0x50039400`. These addresses are included
for reference only, not as an operation sequence. Renode currently tags NVMC
and SPU as unmodeled, so its current platform cannot validate real erase,
program, permission, or power-failure behavior.

**Assessment:** code execution is not equivalent to a safe persistent update.
The required RAM routine, register-level payload, and delivery frames are
intentionally unspecified until an authorized, non-exploit update path or a
safe sacrificial test setup is available.

### C — stock update-copy writes (hypothetical; stock is overwrite-only)

**Corrected:** the stock backend is `MCUBOOT_OVERWRITE_ONLY` (`BOOT_UPGRADE_ONLY`),
not `MCUBOOT_SWAP_USING_SCRATCH` — see the corrected
[mcuboot-stock-fingerprint.md](mcuboot-stock-fingerprint.md). The "scratch-swap
resume" path below is therefore not compiled into stock and is not a stock attack
surface. In overwrite-only, `boot_copy_image()` copies a *validated* secondary image
from NAND to the primary slot; the copy target is still confined to the primary
flash area (`fa_off = 0x14000`), so it cannot place bytes at `0x0–0x13FFF`.

The original notes below are retained only as design context if a custom loader
later enables swap. The configured
operation is an image swap between flash areas: app primary in internal flash
and app secondary/scratch in NAND through the vendor FTL. The app primary
begins at `0x14000`.

The stock map contains **no loader flash area beginning at `0x0`**. Therefore,
ordinary scratch-swap resume cannot place bytes at `0x0–0x13FFF`; a trailer
cannot change the configured start of a flash area. A path to the loader would
require separate proof that a defect defeats the area/bounds checks and that
the copy primitive's actual destination reaches the loader. Neither is known.

No exact trailer/image layout is specified: constructing one before proving
the write destination would be unsafe and would confuse ordinary app swap
behavior with a loader-write primitive.

**Assessment:** normal scratch swap is not a loader-update mechanism. Treat
any claim otherwise as unproven until a bounds-checked offline model identifies
the actual source and destination.

## 3. Staging and rollback constraints

### Known staging limits

- The running app has a proven SRAM execution path, but it is volatile and
  disappears at reboot. The shell's RAM loader is not available in the
  bootloader unless a separate pre-lock delivery path is proven.
- The app can address configured NAND FTL areas, including the app secondary.
  This does not imply a way to address internal flash offset zero through the
  stock flash-area abstraction.
- USB serial recovery is a bootloader mode, but its supported image targets
  do not include the loader. Uploading an app image is not equivalent to
  staging bytes at loader address zero.
- Holding the side button during plug-in selects the serial-recovery USB
  personality (`2fe3:0100`); normal app USB is `2fe3:0110`. This is a mode
  distinction, not a loader-write capability.

Accordingly there is no safe, verified set of shell messages, trailer bytes,
USB frames, or reboot steps that stages and commits a replacement loader.
Do not write a trailer, enter an upload workflow, or reboot with a candidate
payload on the physical unit as part of this design task.

### Recovery reality

Keep the complete same-unit loader and app readbacks, their hashes, and the
known-good stock NAND state as private local recovery material. Serial recovery
can restore an app only while a functioning loader remains; it cannot repair a
destroyed loader. A failed loader write therefore has no demonstrated
probe-free rollback. The established recovery route for loader damage is
hardware/debug access; do not count a signed stock app upload as a loader
rollback.

## 4. Verification gates (offline first)

No gate below authorizes a device write. Stop at any mismatch.

1. **Artifact identity:** locally verify the stock loader is exactly
   `0x14000` bytes and matches the recorded SHA-256. Verify the proposed loader
   is at most `0x14000` bytes, has a valid initial stack/reset vector, and has
   no overlapping sections. Keep all binaries/dumps private and gitignored.
2. **Map proof:** from the exact stock build configuration and vendor flash
   backend, document every flash-area ID, start, size, erase geometry, and
   translation layer. Confirm the loader range is absent from ordinary primary,
   secondary, and scratch descriptors.
3. **Primitive proof:** state the precise bug class and show, in source-level
   reasoning or a constrained mock, which validated input can reach which
   bounded API. A parser anomaly or malformed trailer alone is not proof of
   loader-range writes.
4. **Safe model:** use only synthetic flash in a host-side/MCUboot test or a
   Renode stub. Assert that normal swap and serial-upload cases reject
   destinations below `0x14000`; log attempted ranges and fail closed. Do not
   make the mock emulate a vulnerable positive write.
5. **Boot-chain review:** independently validate image structure, own-key
   signature verification for the app, bootloader size/vector bounds, and
   recovery behavior. Have a complete, tested rollback method before any
   physical experiment is considered.
6. **Separate authorization:** any future physical write/reset test requires
   explicit owner approval, an independent recovery path, and a fresh review
   of the exact artifacts and procedure. It is outside this offline task.

## 5. Exact first Renode experiment

Run the existing, non-mutating boot sanity check with the stock loader and
reference app:

```sh
sim/renode --disable-xwt -P -1 sim/pendant-boot-sanity.resc
```

Expected checks are already encoded in
[`sim/pendant-boot-sanity.resc`](../sim/pendant-boot-sanity.resc):

- vector SP is `0x2004F860` (within SRAM);
- reset PC is `0x000047D5` (Thumb address inside the loader);
- the app header at `0x14000` is `0x96F3B83D`, with header size `0x200`;
- 30,000 bounded instructions execute without an immediate HardFault.

This confirms the baseline map and execution assumptions only; it does not
model NVMC, SPU locking, NAND/FTL, signature verification, full chain-load, or
any pre-lock write. The next offline experiment, after a primitive is
independently identified, should be a synthetic flash-area bounds test with
loader bytes marked read-only and all attempted destinations logged. It must
first demonstrate that ordinary scratch-swap and serial-recovery flows cannot
touch `0x00000000–0x00013FFF`; do not turn that harness into a positive
loader-write emulator.

## 6. Open questions

- What is the exact stock flash-area table for the vendor NAND-backed
  secondary and scratch areas, including their logical-to-physical FTL
  translation?
- What are the app-core SPU permissions at reset, before `fprotect_area`?
- Does any pre-lock code path copy attacker-controlled bytes to SRAM and then
  branch to them? No such MCUboot behavior is currently evidenced.
- Can the serial parser or vendor NAND backend address memory outside its
  configured flash areas? No such behavior is currently proven.
- Can a complete custom loader be recovered if power is lost during a
  hypothetical in-place update? No probe-free rollback is currently proven.

Until these are answered, loader replacement remains a research hypothesis,
not a ready-to-stage update plan.
