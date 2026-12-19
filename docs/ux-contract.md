# UX contract — button, LED and IMU-gradient behaviour

Status: **active contract** (2026-12-19). Verified on the owned unit where
marked; detailed requirements in
[allrounder-system-requirements-2026-12-19.md](allrounder-system-requirements-2026-12-19.md).

The on-device UI is only an RGB LED, one active-low button (P1.05) and an
optional IMU test/gradient feature. Apps never rely on hidden state: what the
LED shows is the contract.

## 1. Product gesture grammar (normal moment image)

`[VERIFIED]` physical tests on the clean gap-free image (2026-12-19):

| State | Tap (<1500 ms) | Hold (≥1500 ms) | Notes |
|---|---|---|---|
| **IDLE** | Start `MOMENT_REC` capture | ignored | capture starts on release; white LED |
| **MOMENT_REC** | Add a durable **STAR** marker; capture uninterrupted | Save/stop → IDLE | star `marker_seq=321/322`; hold `held_ms=1602` |
| **AMBIENT_ARMED** (opt-in, future/product states in UX FSM) | STAR | Pause → PAUSED | enabled only by explicit opt-in |
| **PAUSED** | ignored | Resume → AMBIENT_ARMED | pause state visibly amber |
| **FAULT** | ignored | **Recover → IDLE** | UX-test verified short hold; wire into product image |

Rules:
- The button is read-only input (never drive guessed pins). Long physical hold
  at boot can enter `Pendant Bootloader` (`2FE3:0110`) because of loader
  `BOOT_SERIAL_ENTRANCE_GPIO`; product gestures must not depend on very long
  hold.
- No gesture may silently erase data, unpair, factory reset, or disable the
  recording LED in this phase.
- **Normal image vs test images:** test firmware (`PENDANT_UX_TEST` and
  `PENDANT_IMU_TEST`) adds preview/demo gestures and remaps idle single-tap;
  those are compile-time gated out of the normal product image.

## 2. Test-only gestures (`PENDANT_UX_TEST` / `PENDANT_IMU_TEST` images)

`[PROTOTYPE + VERIFIED]`, all removed from the normal moment image:

| Gesture | Test image behaviour |
|---|---|
| Short tap while idle, IMU-test image only | Starts a **120 s live IMU gradient LED mode** (not audio capture); refuses if audio busy; any next gesture exits; auto-restores LED |
| Double tap | Dry-run preview only: cyan `sync_cyan_blink` for 1 s; no capture/storage change |
| Tap then hold | Dry-run reset preview: purple `reset_purple` 2 s; no erase/unpair |
| Very long hold (≥10 s) | Fault-only recovery in test grammar; on hardware long physical holds triggered reset-pin loader entry — **do not use as a product gesture**; normal UX-test image uses **hold ~2 s in FAULT → recover IDLE** |
| Synthetic button (`uxtest button push ...`) | Routes through the real button thread/recognizer with `synthetic=1`; generated release waits 350 ms tap-confirm window for short taps |

Gesture timing notes: releases 500–1499 ms remain TAP; <500 ms uses a 350 ms
tap-confirm window to distinguish double-tap/tap-hold; ≥1500 ms HOLD; ≥10 s
VERY_LONG (fault only). FAULT short-hold recovery physically verified at
`held_ms=2314`, `RESETREAS=0x0`; physical very-long hold earlier produced
`RESETREAS=0x1 resetpin=1` and loader recovery (hardware/loader behaviour, not a
product action).

## 3. LED truth table (official theme default; legacy optional)

Pattern engine tick: **50 ms**, single writer; timed overrides auto-restore the
base pattern. Pattern priorities (highest first): `fault/recovery >
low-battery > storage-full > star > syncing > capture state > charging > off`.
Recording/ambient states must remain visibly lit (brightness floor).

| Semantic | Official theme | Legacy theme | Notes |
|---|---|---|---|
| OFF | `0,0,0` | same | mic not capturing and no active indication |
| MOMENT_REC | solid white `255,255,255` | solid green `0,255,0` | visible recording truth |
| STAR | star flash `0,255,255` (test verified white/cyan flash) then restore | same | ~short flash |
| AMBIENT_ARMED | blue breath `(0,0,128)` period 2000 ms | same | opt-in only; physical breathing b=96→108→56→5→46 observed |
| PAUSED | solid amber `255,128,0` | same | verified pause/resume physical test |
| FAULT | red 3-blink: 150 ms on/150 ms off, 2000 ms pause | same | additional test patterns: 10-blink, 4-blink, red breath, rapid red, recovery solid red |
| CHARGING | orange `255,96,0` | dim white `32,32,32` | stock log observed amber/charge LED; exact stock colour not fully decoded |
| FULL / charged | green `0,255,0` | same | proposed semantic |
| LOW_BATTERY | amber blink `255,64,0` 300/300 | same | warning |
| STORAGE_FULL | magenta blink `128,0,128` 300/300 | same | visible stop warning |
| SYNCING | cyan blink `0,128,128` 300/300 | same | transfer activity |
| pairing / reset preview | blue `0,0,255` / purple `128,0,255` | same | test/preview only |

Fault state is latched with red blink plus `FSM fault`; recovery returns to
IDLE and clears red. Led brightness config (`0..100`) exists, but capture-state
indication must not be allowed to become invisible; a nonzero floor is required.

## 4. IMU orientation → LED gradient (test/prototype)

`[PROTOTYPE + VERIFIED]` in `PENDANT_IMU_TEST` firmware; live mode can be
entered with shell `imu gradient [sec]` or, in the combined UX+IMU test image,
by a single idle press (120 s auto-off; second tap/hold exits; refuses while
audio capture is busy).

Algorithm (25 Hz update, low-pass filtered):
- `a = (ax, ay, az)` in mg from the 3D accelerometer; normalize conceptually.
- **Hue** = `atan2(ay, ax)` — tilt direction sweeps the colour wheel
  smoothly (integer atan2 table in firmware).
- **Tilt magnitude** `hypot(ax, ay)` → saturation and base brightness
  (flat = dim soft white `~29,32,31`; on-edge = bright saturated colour).
- **Face sign** `az < 0` → brightness dims smoothly (~40% at face-down).
- **Motion energy** = accel magnitude deviation from 1 g + gyro magnitude →
  brightness boost up to vivid/pulse during shake/rotation.
- Continuous values: `val = clamp(24 + 190*tilt255/255)*face/100 + motion_boost`;
  `sat = clamp(2*tilt255)` (values 0–255).
- Restores prior LED state at exit; never runs while audio capture is active.
- Known limits: ±2 g/±250 dps settings clip during vigorous shake; gyro static
  bias ~−2.4 dps on Y means gyro-based orientation/gesture math needs
  calibration; no verified IMU interrupt GPIO. See
  [hardware-capabilities.md](hardware-capabilities.md) and
  [evidence/ux-imu-test-firmware-2026-12-19.md](evidence/ux-imu-test-firmware-2026-12-19.md).

Product decision still open: keep gradient as opt-in demo/ambient feature or
replace with another mode/gesture. It must not replace capture semantics in the
normal product image.

## 5. Stock UX status (reference only)

Stock 1.1.5 evidence reconstructed: button events (`SHORT`, `LONG`, `DOUBLE`,
`SHORT_AND_SUPER_LONG`) reported over BLE, `StartRecording`/`StopRecording`
commands, VAD threshold default 5000 ms/min 1000 ms, LED brightness and
debug/VAD LEDs, charge LED amber on USB, pairing purple→blue, time-unsynced red
blink ×3. The complete stock LED pattern state machine and all stock gesture
actions were **not** fully decoded; see
[reference/README.md](reference/README.md) and [reference/ble-protocol.md](reference/ble-protocol.md).
