# SPU flash-lock findings: can app code write the loader? (our unit, 2026-12-17)

**Answer: NO.** On our unit, secure-privileged app-core code (the shell, or our RAM thread) **cannot** write the loader region `0x00000–0x13FFF`. The SPU marks all five 16 KiB loader regions READ+EXECUTE only (**WRITE = 0**) with **LOCK = 1**, so the permission can't be changed until the next reset. The app slot and everything above it (`0x14000–0xFFFFF`) is WRITE = 1, unlocked.

Evidence: read-only `devmem` over the USB shell on fw 1.1.5, uptime 71,958,604 ms (no reboot; the `ours` thread from [resident-thread-proof.md](resident-thread-proof.md) was still running). Raw output: `dumps/unit-state/spu-flashregion-probe-2026-12-17.txt` (gitignored). No flash, NVMC or UICR writes.

## SPU FLASHREGION[n].PERM (`0x50003600 + 4n`, 64 × 16 KiB)
Offset per the nRF5340 SPU map, the same block layout as RAMREGION at `0x700`. PERM bits: 0 EXECUTE, 1 WRITE, 2 READ, 4 SECATTR, 8 LOCK.

| region | range | PERM | EXEC | WRITE | READ | SECURE | LOCK |
|---|---|---|---|---|---|---|---|
| 0 | `0x00000–0x03FFF` | `0x115` | 1 | **0** | 1 | 1 | **1** |
| 1 | `0x04000–0x07FFF` | `0x115` | 1 | **0** | 1 | 1 | **1** |
| 2 | `0x08000–0x0BFFF` | `0x115` | 1 | **0** | 1 | 1 | **1** |
| 3 | `0x0C000–0x0FFFF` | `0x115` | 1 | **0** | 1 | 1 | **1** |
| 4 | `0x10000–0x13FFF` | `0x115` | 1 | **0** | 1 | 1 | **1** |
| 5–63 | `0x14000–0xFFFFF` | `0x017` | 1 | 1 | 1 | 1 | 0 |

Other SPU state:
- FLASHNSC[0..1] (`0x500–0x50C`) = 0 and RAMNSC = 0: no non-secure-callable regions. Everything runs secure (SAU off, see [probe-free-control.md §4](probe-free-control.md)).
- EVENTS_FLASHACCERR (`0x50003104`) = 0, RAMACCERR = 0, PERIPHACCERR = 0, INTEN = 0: no access violation has been recorded this boot.
- CAP = 1 (TrustZone), EXTDOMAIN[0].PERM = `0x12`.
- NVMC CONFIG (`0x50039504`) = 0: read-only mode, untouched.

What this means in practice:
- An NVMC write or erase aimed at `0x0–0x13FFF` from app-core code is blocked by the SPU, and FLASHACCERR fires. With LOCK = 1, the SPU PERM register itself ignores writes until reset, so app code can't unlock it first. This is the "Bootloader region is SPU write-locked before jumping to the app" claim, now confirmed by bits on our unit.
- The lock is applied by the stock MCUboot before it jumps to the app (`0x115` is the axAilotl-documented "stock lockdown"). **The window where the loader is writable is the bootloader's own runtime** (serial recovery / swap path, before the lock). That is outside anything app-side code can reach, and it remains the only software route to the loader (firmware-re.md §2d, axAilotl gist).
- The app slot is writable (WRITE = 1, unlocked), but MCUboot re-verifies the vendor ECDSA-P256 signature every boot, so a modified app won't boot. That's a self-brick risk, not a persistence route.

## Where the app-core verification key lives
- The app core has **no b0/NSIB stage**. UICR OTP `0x100–0x3FF` is entirely `0xFF` (no `BL_STORAGE` provisioning), and stock MCUboot sits directly at `0x0`.
- The trust anchor is the **SPKI embedded in the MCUboot image at `0x1125F`** (91-byte DER P-256 public key). It's the only SPKI in `0x0–0x14000`, and it sits inside **locked region 4**. Live read and dump agree: `sha256(SPKI) = 95126e317331ae1921dbcb4338a4821d92e2d0bf9a1503c5dd524e2c222b4634` = the vendor **production** key (firmware-re.md §2a). The loader is `bd35f61d…` (non-FF up to `0x11E54`).
- UICR (dump): APPROTECT = SECUREAPPROTECT = `0x50FA50FA` (debug open), ERASEPROTECT = `0xFFFFFFFF` (off). Other populated UICR words are `0x410–0x42F` and `0x800–0xFFF` (the KMU key-slot area; contents not reproduced here, likely the hardware-unique-key material used by the audio crypto).
- The net core (B0N, hash-only) has its own provision at `0x010085A8` and was **not** read, because it bus-faults from the app core.

## Persistence gate: conclusion
| route to persistent own code | status on our unit |
|---|---|
| App code (shell/RAM thread) writes the loader | **Blocked**: SPU WRITE = 0, LOCK = 1 on regions 0–4 |
| App code writes the app slot | Possible, but it won't boot (vendor signature check), so useless |
| App code rewrites the trust key | Blocked: the key is inside locked region 4; no OTP/BL_STORAGE copy exists |
| Pre-lock bootloader bug (serial recovery / swap path) | Unproven research route (axAilotl gist) |
| Net core via `image 3` (hash-only B0N) | Works without a probe, but it's the high brick-risk path (probe-free-control.md §3) |
| SWD (APPROTECT open on our unit) | Works; needs a probe |

So without a probe, our own code persists only on the net core. On the app core it stays tethered and RAM-resident, re-injected after each boot.
