# Physical button interaction test (2026-12-19)

Device: owned pendant running the clean moment gap-free-fix image
(USB `2FE3:0113`, `/dev/cu.usbmodem101`, signed 511,008 B digest
`7ea79dd5…c73ad`); loader unchanged (`53,672 B`, sha256 `fee2b4dc…d010`).
No firmware changes were made for this test; input path uses existing
`button_thread` 20 ms polling of P1.05 active-low (`hwprobe_read_button`) and
gesture threshold `PENDANT_BUTTON_HOLD_MS = 1500`.

## Result: **PASS — physical tap, star tap, and hold/save all verified**

1. **First short press (start capture)** happened just before the logger fully
   attached (`PendantShell.reopen()` drained initial serial bytes); capture was
   already physically started in `MOMENT_REC` session 3 and continuously
   produced encrypted segments (`seq=5039,5040...`) before the next press. No
   shell command was sent to start it.
2. **Quick tap while recording → durable STAR**
   (`build/moment-fw/button-test-tap3-2026-12-19.log`,
   sha256 `6a943f73dd3fb11aec531785bec5b0e2ab2c940c3b16373ca4ab63bc433f0db8`):
   - `MOMENT_BUTTON: released held_ms=141 gesture=TAP` at host-relative 5.177 s
     → `capture ev=1 act=3 state=MOMENT_REC stars=192 session=3`,
     `MOMENT_MARK: marker_seq=321 session=3 star=192 frame=299 uptime_ms=69249556
     nearest_seq=1838 rc=0`, `MOMENT_STAR: count=192`,
     `MOMENT_UX: pattern=STAR_FLASH rgb=255,255,255 rc=0` followed ~163 ms
     later by `MOMENT_GREEN_SOLID rgb=0,255,0`.
   - Second quick tap: `released held_ms=181 gesture=TAP` at 11.204 s →
     `stars=193`, `marker_seq=322`, `crc_ok=1`, `STAR_FLASH` then green solid.
   - Capture continued uninterrupted through both taps (segments through
     `seq=5045`, all `flags=2 kind=encrypted crc_ok=1`, `fault=0`).
3. **Press-and-hold → save/stop**
   (`build/moment-fw/button-test-hold-2026-12-19.log`,
   sha256 `2aaefdb149705604de3bca67f99fcf1dd8e48d0b9f943e7716a38c2ebd374c34`):
   - `MOMENT_BUTTON: released held_ms=1602 gesture=HOLD` at 13.064 s →
     `MOMENT_FSM: capture ev=2 act=2 state=IDLE stars=193 session=3`,
     `MOMENT_AUDIO: stop/pause requested; finalizing segment`,
     `MOMENT_UX: pattern=OFF rgb=0,0,0 rc=0`.
   - Worker stopped PDM, drained 1 block, `session stopped segments=29
     session_err=0 fault=0`; final partial segment sealed:
     `seq=5067 stored_len=5800 container_len=5797 frames=80 packets=81
     samples=25600 flash_verify=1 rc=0`.
   - A second hold while already idle (`held_ms=1848 gesture=HOLD` at 18.131 s)
     produced `capture ev=2 act=0 state=IDLE` (safely ignored, no fault).
4. **Final state readback:** `cap=IDLE storage=IDLE power=BATTERY_OK ux=OFF
   stars=193 session=3 dropped=0 committed=1865 fault=0 plaintext=0 sealed=0
   plaintext_committed=0 capture_allowed=1 audio_busy=0 audio_segments=1865`;
   `hwprobe button pin=P1.05 ready=1 pressed=0 active_low=1 rc=0`;
   `SEALED_LIST valid=5 max_seq=5067 slots=5`, latest ring
   `seq=5063..5067` all `flags=2 kind=encrypted crc_ok=1`, including partial
   `seq=5067 len=5800 frames=80 samples=25600`.

## Notes

- Earlier 60 s / 180 s listener windows saw no event because the owner was not
  pressing yet; the synchronized window captured the real presses.
- Physical LED visual confirmation is reported by the owner-side test; device
  logs show the LED driver being driven to `rgb=255,255,255` (STAR_FLASH),
  `0,255,0` (MOMENT_GREEN_SOLID), and `0,0,0` (OFF) with `rc=0`.
- No writes to NAND, no recovery/loader changes, no plaintext commits.
