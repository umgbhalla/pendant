# Device ownership achieved (2026-12-18)

Persistent custom firmware installed on the owner's Limitless Pendant purely over
USB serial recovery, no probe/SWD/PCB modification.

## Result

- **Stock MCUboot at `0x0–0x13FFF` replaced** by our 53,672-byte loader
  (`build/custom-fw/build/mcuboot/zephyr/zephyr.bin`, sha256
  `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`), signed
  with our fresh local EC-P256 key.
- **Our signed app booted at `0x14000`** (92,915 B, sha256
  `d3e701fecfe59dc33c437ec1f0adad8a4c2cc0bd41bde29c69fbcd9c0d77bda3`), USB CDC
  shell, VID:PID `2FE3:0111`, product `Pendant Own App`, manufacturer
  `Pendant Local`.
- USB re-enumeration after the loader rewrite appeared as `Pendant Own App`
  (`idProduct=273`) on `/dev/cu.usbmodem1101`, serial `CEEC651DF709FDA6` at ~3.1 s
  after final reset.

## Hardware exploit sequence (main session)

1. `mcuboot erase 5` on stock app shell forced no-app serial recovery (stock
   loader intact); macOS Accessory Security "Allow" bound `/dev/cu.usbmodem1101`.
2. Offline proof:
   - `docs/archive/exploit/zcbor-idle-hijack-exploit.md` (end-to-end Renode stock serial path +
     real `bs_reset`/`PendSV` idle restore),
   - `docs/archive/exploit/adversarial-verify-idle-frame-exploit-2026-12-18.md` (falsified old
     idle-initial-frame premise: pre-main `k_sleep` means idle already ran),
   - `docs/archive/exploit/prelock-exploit-payload-plan.md` + `build/exploit-payload/`.
3. Built observable custom app with USB CDC shell; rebuilt signed app (92,915 B,
   CRC32 `0xf3cd94f9`) and regenerated composite staging blob:
   - `build/exploit-payload/composite.bin`: 147,880 B (`0x241a8`), sha256
     `cbe210afa98914774404d25abd335d5c34567d7828a26b5299bc2ba5bfe9fce4`;
     app at area-5 offset 0, staged loader at offset `0x17000` (flash `0x2B000`).
   - Uploaded as serial-recovery image 0 in 3,081 × 48 B chunks (final 40 B);
     all offsets acknowledged to `0x241a8` in 13.4 s.
4. Hardware model discovery: the real stock idle context in serial recovery is
   suspended from idle-loop `SP=0x2004D050` (hardware exception frame base
   `0x2004D030`, saved PC slot `0x2004D048`, xPSR slot `0x2004D04C`), not the
   initial frame (`0x2004D040`) or WFI-return frame (`0x2004D028`). A first
   tag-payload attempt faulted back to stock recovery; a retargeted diagnostic
   payload (`PC=0x20006B00`, `xPSR=0x01000000`, pure register delay loop) ran
   ~11 s before its deliberate `AIRCR` reset, confirming hardware code exec in
   `dec_buf`.
5. Final exploit frame (`build/exploit-final-sim/frame1.bin`, 751 B packet,
   9 NLIP lines; CBOR 739 B; sha256
   `4360b863785b6e230b9c17b459cdb0ae42050c50d2d8554f904a824dbe369993`) + reset
   frame (`frame2.bin`, 12 B). Shellcode at `0x20006B00` verified staged app and
   loader CRCs, copied loader to SRAM `0x20060000`, erased 20 × 4 KiB NVMC pages
   `0x0–0x13000`, programmed 13,418 words with `READYNEXT`/`DMB`, restored Ren,
   verified full readback CRC, and issued `AIRCR=0x05FA0004`.
6. Device re-enumerated as `Pendant Own App` and answered on the USB CDC shell.

## Captured boot/shell output

```text
\r\nPENDANT_OWN_APP boot: usb_enable=0\r\n
PENDANT_OWN_APP alive at 1 ms\r\n
\x1b[1;32muart:~$ \x1b[m
```

`help` response includes Zephyr shell commands (`date`, `device`, `devmem`,
`kernel`, `shell`, `clear`, `history`, ...).

## Current state / next phase

App core (loader + app trust root) is owned persistently. Remaining top-line goal
items: net-core image/recovery policy, nRF7002 Wi-Fi plumbing, and local audio —
see `docs/reference/vendor-app-source-recovery.md`, `docs/reference/backup-dump-re-full.md`, and
`docs/archive/exploit/app-priv-paths-audit-2026-12-18.md` for the vendor subsystem map.
