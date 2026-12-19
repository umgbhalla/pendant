# Hardware evidence index (2026-12-18)

Every document here records a hardware-verified milestone or a captured
read-only baseline on the owner's Limitless Pendant. Raw binaries, dumps, and
build logs remain in gitignored `dumps/` / `build/` (never publish vendor
binaries). The live goal tracker is `../../GOAL.md`; complete closeout summary is
`../project-summary-2026-12-18.md`.

| # | Evidence document | Status | Hardware result / scope |
|---|---|---|---|
| 1 | `device-baseline-2026-12-17.md` | baseline | stock fw 1.1.5 read-only memory/config/shell baseline |
| 2 | `device-register-snapshot-2026-12-18.md` | baseline | VTOR/SPU/EXTDOMAIN/FLASHREGION/RAMREGION snapshot |
| 3 | `device-owned-2026-12-18.md` | **ACHIEVED** | pre-lock loader rewrite executed; own loader + signed app boot; `2FE3:0111` shell |
| 4 | `device-recovery-state-2026-12-18.md` | note | hardware recovery-state observations |
| 5 | `device-recovery-trigger-2026-12-18.md` | **DONE** | shell `recovery` → GPREGRET → loader CDC `2FE3:0110` → signed app upload/reset |
| 6 | `device-net-core-owned-2026-12-18.md` | **DONE** | own B0N-signed net-core app; PCD update + `NET1` heartbeat; earlier minimal heartbeat net image |
| 7 | `device-local-audio-2026-12-18.md` | **DONE** | local PDM capture (pins/clock/rail safe sequence); nonzero samples/RMS |
| 8 | `device-audio-opus-2026-12-18.md` | **DONE** | Opus 1.6.1 fixed-point CELT low-delay encode; host libopus decode/hash |
| 9 | `device-audio-segment-store-2026-12-18.md` | **DONE** | OPNDOP1 framing + durable internal-flash store + CRC/readback + reboot persistence (historical layout sizes noted there) |
| 10 | `device-audio-hpke-encryption-2026-12-18.md` | **DONE** | RFC 9180 P-256/HKDF-SHA256/AES-256-GCM sealing; `OPNDES1` kind=2; reboot persistence; host open exact payload |
| 11 | `device-audio-stream-protobuf-2026-12-18.md` | **DONE** | USB live `PendantAllMsg.real_time_audio_data`; 50/50 frames for 1000 ms; protobuf + libopus decode |
| 12 | `device-audio-flashpage-sync-2026-12-18.md` | **DONE** | USB `StorageBufferMsg`/`FlashPage` sync; generated bindings + packet match + libopus decode |
| 13 | `device-wifi-nrf7002-probe-2026-12-18.md` | **DONE** | nRF7002 power/QSPI/RPU wake + register probe matching defaults; clean power-off |
| 14 | `device-wifi-nrf7002-scan-2026-12-18.md` | **DONE** | scan-only `nrf_wifi` + `scan_only/nrf70.bin` patch; real 2.4/5 GHz BSSes |
| 15 | `device-wifi-nrf7002-sta-2026-12-18.md` | **DONE** | full system/STA + WPA2 supplicant + 96 KiB internal RPU patch partition; system-mode scan/patch persistence (early STA blocker doc, superseded by #16) |
| 16 | `device-wifi-sta-udp-2026-12-18.md` | **DONE** | final required transport: WPA2 STA association + DHCPv4 `192.168.1.36` + bidirectional IPv4/UDP echo + final cold-reboot & BLE regression |
| 17 | `device-ble-gatt-nrf5340-2026-12-18.md` | **DONE** | own net-core HCI controller built/signed/embedded/PCD-recovered; GATT stock UUIDs/name/address/MTU 247; bleak write/notify/reconnect/reboot (initial echo transport superseded by #18) |
| 18 | `device-ble-proto-audio-2026-12-18.md` | **DONE** | stock `BLEMessageFromNative/PendantToNative` envelope; batch `StorageBufferMsg` + live `RealTimeAudioData`; 2-fragment command reassembly; stop + reboot verified |
| 19 | `adversarial-idle-frame-verify-2026-12-18/` | offline proof | independent zcbor idle-frame exploit verification artifacts |
| 20 | `device-power-telemetry-2026-12-18.md` | **DONE (diagnostic)** | clean BLE-only power-monitor firmware: BQ27427 read-only gauge + CPU load + net heartbeat telemetry over BLE; RGB LED + BLE control (`632de012`); USB charging vs battery-only heat/current; controlled off→green→off LED A/B |
| 21 | `host-quickwins-2026-12-18.md` | **DONE (host tools)** | `pendantctl` USB JSON/TUI/RPC; live USB mic bridge (WAV/UDP/CoreAudio); memo export Ogg/WAV+local transcript; MQTT/HA BLE telemetry bridge via loopback broker; low-power baseline regression gate; `vendor/limitful` converted to fork submodule |
| 22 | `firmware-foundation-2026-12-18.md` | **DONE (P0.1)** | clean power-monitor source moved to tracked `firmware/power-monitor/` with configurable paths; `tools/build-power-fw.sh` rebuild raw image bit-identical (`64920f1a…b7c6`), `imgtool verify` OK, signed 264,943 B |
| 23 | `firmware-state-machines-2026-12-18.md` | **DONE (host-only)** | tracked pure-C capture/storage/power/UX FSMs + feature flags in `firmware/common/`; host check passes; read-only swarm review fixes; safe build-cache cleanup 541→417 MiB preserving keys/images/logs |
| 24 | `firmware-moment-profile-2026-12-18.md` | **DONE (hardware)** | clean `firmware/moment/` profile wires FSMs + read-only button P1.05/RGB `hwprobe`; 257,536 B raw/257,687 B signed, `imgtool verify` OK; flashed via unchanged loader as USB `2FE3:0113`; shell state/FSM/LED paths verified; C/Zephyr architecture decision recorded |
| 25 | `firmware-moment-audio-2026-12-18.md` | **DONE (hardware)** | native PDM→Opus CELT→HPKE seal-before-commit in clean moment profile; 3 encrypted 2 s segments captured, host HPKE Open/OPNDOP1 validate/WAV/Ogg/local transcript OK; 500,268 B raw (60.48% flash), 317,860 B RAM (70.55%); loader unchanged; NAND scratch-gate plan linked separately |
| 26 | `star-markers-and-bench-2026-12-18.md` | **DONE (hardware)** | durable CRC/readback star markers in dedicated 8 KiB `pendant_marks` partition, reboot-verified; 60-min bench completed: 3606.1 s, 1463 sealed 2 s segments, dropped=0/fault=0/plaintext_committed=0, 59 new stars/total 60 marks, encrypted ring latest flags=2 crc_ok=1; sequential cadence ~2.465 s/seg (~81% duty, ~19% inter-segment gap — not gap-free yet) |
| 27 | `nand-ring-sim-2026-12-18.md` | **DONE (host-only)** | seal-only log-structured NAND ring/FTL `firmware/common/storage/nand_ring.{h,c}`; simulated 4 KiB × 64-page × 8-block NAND power-cut fault-injection harness passes every erase/page/header/commit boundary, torn commit, corruption rejection, bad blocks, wrap eviction; no NAND hardware touched |
| 28 | `nand-readonly-probe-2026-12-18.md` | **DONE (hardware read-only)** | resolved NAND pin map; one-shot `nandprobe`: CS1 P1.15 and CS3 P1.12 both `00 00 2c 35` Micron, CS0/CS2 zeros; unique-ID OTP pages read on both, complement valid, **distinct UIDs** (`unique_distinct_cs1_cs3=1`), feature B0 restored+verified; teardown stopped=1 aux_high=1 bus_released=1; latest UID build raw 505,496 B/signed 505,646 B digest `d397f617…e60cb` flashed 43.0 s; no array erase/program/load/write |
| 31 | `nand-readonly-backup-2026-12-18.md` | **DONE (hardware read-only)** | repeatable `nandread <cs> <row> [dump]` + host `nand_read_backup.py`: selected rows 0/63/64/65536/131071 on CS1/CS3 backed up privately (`dumps/nand-readonly/`), double-read identical, status=0x00 ecc=0 config=0x10 clean=1, CRC+sha256 manifest verified; CS1 non-blank / CS3 sampled rows blank; full-die 2×512MiB bulk design + bounded scratch driver plan included; latest build raw 507,356 B/signed 507,507 B (61.33% flash/73.57% RAM) digest `60abed9b…efbf` flashed 43.1 s; no erase/program/feature write |
| 32 | `nand-bounded-driver-sim-2026-12-18.md` | **DONE (host-only)** | bounded single-block raw driver `firmware/common/storage/nand_bounded.{h,c}` with hard CS1/CS3 + exact scratch-block guard, ID/config checks, no SET FEATURE/RESET/unknown opcodes; host mock verifies out-of-range zero-transfer rejection, erase→all-FF→program→readback→erase, E_FAIL/ECC/timeout; single-block device test plan documented; no device writes |
| 33 | `gapfree-continuous-capture-2026-12-18.md` | **DONE (hardware PASS)** | continuous PDM/Opus session + async double-buffer HPKE seal/commit implemented; 200 ms PDM DMA blocks (7 slabs + staged copy-out/release before encode), OPNDOP1 v1 preserved; short benches 30 s/120 s PASS; first 60-min attempt on pre-fix 5-slab build aborted at 3122.6 s/1561 segments after marks-wrap/slab-exhaustion edge; fixed build forced marks-wrap stress PASS (132 markers, wrap erase at seq257, 35 sealed segments, 0 faults); **final 60-min re-bench PASS 2026-12-19: 1,801 sealed segments, 180,090 frames = 3,601.8 s audio / 3,601.913 s window, dropped=0 fault=0 plaintext_committed=0, 59 new stars, ring max_seq=5038 all flags=2 crc_ok=1, host open/WAV of seq5038 OK**; fixed image signed 511,008 B/raw 510,856 B digest `7ea79dd5…c73ad`; gated NAND scratch compile check passes offline (no device writes) |
| 34 | `button-physical-test-2026-12-19.md` | **DONE (hardware PASS)** | real physical button test on fixed moment build: first press started capture physically; tap while recording `held_ms=141/181 gesture=TAP` wrote durable stars marker_seq321/322 (`STAR_FLASH`→green, capture uninterrupted); hold `held_ms=1602 gesture=HOLD` saved/stopped (`capture ev=2 act=2 IDLE`, LED off, final partial seq5067 80 frames sealed, session_err0/fault0); second hold idle ignored; final state IDLE stars193 committed1865, ring valid5 max_seq5067 all flags=2 crc_ok=1 |
| 29 | `pendant-simulator-2026-12-18.md` | **DONE (host)** | behavioral digital-twin simulator linking real FSMs + NAND ring; scenarios moment/power/faults/wrap/powercut/60min/ambient all pass; virtual 60min = 1,800 segments/59 stars/ring latest 8 exact; agent review fixes applied to power FSM and moment main; latest offline build 504,556 B raw (60.99% flash) digest `2f9510fe…013f`, flash after bench |
| 30 | `../hardware-research-2026-12-18.md` | **DONE (research)** | persisted web/local hardware+tooling research: Micron MT29F4G01ABBFD/12 512MiB single-die, 4 CS likely slots/variant; IMU I2C1 0x6A no verified IRQ; P0.25 blue LED not haptic; Grepow 373026 245mAh/FCC 2BL99-LSPT01; loader/System-OFF wake; community emulator survey; anomaly 135/DMIC/PSA/MCUboot links |

## Final app / device reference

- Final signed app: **824,588 B**, raw **824,436 B**, `imgtool verify` OK
  (digest `b81f5a5c…1105`), uploaded via loader recovery in 69.8 s.
- Loader unchanged: 53,672 B sha256 `fee2b4dc…d010`.
- Final layout: loader `0x0..0x14000`, app `0x14000..0xDE000`, audio `0xDE000..0xE8000`
  (5 × 8 KiB), nRF70 patch `0xE8000..0x100000` (96 KiB).
- Footprint: FLASH 824,436 / 827,226 B (99.66%, 2,790 B free); RAM 448,544 /
  450,560 B (99.55%, 2,016 B free).
- Hardware logs (gitignored): `build/custom-fw/*2026-12-18.log` and
  `build/custom-ble-net/b0n-verify.log`.
- Complete closeout summary: `../project-summary-2026-12-18.md`; runbook:
  `../../REPRODUCE.md`; top-level overview: `../../README.md`.
