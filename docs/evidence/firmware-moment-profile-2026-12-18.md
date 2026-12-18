# Clean moment profile: wired FSMs + read-only hardware probe (2026-12-18)

New tracked profile `firmware/moment/` built and flashed via the unchanged
loader recovery path (`Pendant Bootloader` `2FE3:0110`, uploader 21.9 s). Loader
image untouched (`fee2b4dc…d010`); full app and power-monitor signed images
preserved; device now enumerates as USB `2FE3:0113` “Pendant Moment”. No
destructive flash commands were used.

## Build

```text
$ tools/build-moment-fw.sh
Memory region: app FLASH 257,536 B / 827,226 B (31.13%); RAM 174,632 B / 440 KB (38.76%)
Image was correctly validated
Image digest: f84f6e61911ceba2ac01b25c48a4af7775fc8e1db01eea155a02ed33d5568455
raw 257,536 B   signed 257,687 B (flashed build; rebuild signed 257,688 B — ECDSA signature length variance, same digest/raw)
sha256 raw    a491971c01da4e9fb264196d3aa512c6d0174122818c2ec34fae6b6223126ce2
preserved artifact: build/moment-fw/moment.signed.bin (257,688 B, same verified digest; build cache purged)
```

Tracked profile: `firmware/moment/{CMakeLists.txt,prj.conf,app.overlay,sysbuild*}`,
`src/main.c` (FSM wiring + shell `state`/`fsm`/`recovery`/`reboot`),
`src/hwprobe.{c,h}` (read-only button/RGB probe). It links the shared
`firmware/common/state/{capture,storage,power,ux}_fsm.c` and reuses the verified
power-monitor `battery.c`/`led.c`/`net_update.c` and net-core `.incbin` template
without modifying `firmware/power-monitor/`.

## Hardware verification over USB shell

```text
$ hwprobe
HWPROBE button pin=P1.05 ready=1 pressed=0 active_low=1 rc=0
HWPROBE rgb pwm0_ready=1 red=P0.26 green=P0.27 blue=P0.25 current=0,0,0 (...)
HWPROBE unverified imu=none nand=none haptic=none (read-only; no guessed pins driven)

$ state
STATE capture=IDLE storage=IDLE power=BATTERY_OK ux=OFF stars=0 session=0
      dropped=0 committed=0 fault=0 plaintext=0 sealed=0 plaintext_committed=0
      capture_allowed=1 auto_save=0

$ battery
BATTERY seq=2 uptime_ms=2841 valid=1 charging=0 rc=0 mv=4236 current_ma=-6 ...
soc=100 flags=0x0208 errors=0

$ fsm tap
MOMENT_FSM: capture ev=1 act=1 state=MOMENT_REC ...
MOMENT_FSM: storage ev=1 act=0 state=ACQUIRING committed=0 dropped=0 plaintext=1 sealed=0 inv_ok=1
MOMENT_UX: pattern=MOMENT_GREEN_SOLID rgb=0,255,0 rc=0
$ fsm hold
MOMENT_FSM: capture ev=2 act=2 state=IDLE ...
MOMENT_FSM: storage ev=7 act=4 state=IDLE ... dropped=1 plaintext=0 ... inv_ok=1
MOMENT_UX: pattern=OFF rgb=0,0,0 rc=0

$ fsm storage begin / ready / seal_ok / commit_ok
ACQUIRING plaintext=1 inv_ok=1 → SEALING inv_ok=1 →
COMMITTING plaintext=0 sealed=1 inv_ok=1 → IDLE committed=1 plaintext_committed=0
$ fsm storage begin / ready / seal_fail
FAULT dropped++ plaintext=0 sealed=0 inv_ok=1, ux=FAULT_RED_BLINK
$ fsm storage recover
IDLE inv_ok=1, ux=OFF
$ fsm fault / state / fsm recover / state
capture+storage FAULT ux=FAULT_RED_BLINK → both recovered IDLE ux=OFF
```

Read-only RGB channel check via existing PWM output + readback: `led 255 0 0`
→ `hwprobe current=255,0,0`; `led 0 255 0` → `current=0,255,0`; `led off` →
`current=0,0,0`. Button P1.05 was verified configured as input with pull-up,
active-low, reading released (`pressed=0`); no physical press was possible from
the host, so shell `fsm tap|hold` exercised the same event path. IMU/NAND/haptic
remain explicitly unprobed (no guessed pins driven).

A first flash showed a misleading invariant log during normal ACQUIRING/SEALING
(transient plaintext is allowed before seal); `pendant_storage_seal_before_commit_ok`
was corrected, host check re-passed, rebuilt/reflashed, and the final hardware
log above has clean `inv_ok=1` throughout. `fsm recover` now clears both capture
and storage faults.

## Architecture decision: stay C/Zephyr (Rust/FFI not adopted now)

- NCS 3.4 / Zephyr 3.5.99 has no Rust integration (`CONFIG_RUST`/scripts absent);
  host `rustc` has no `thumbv8m.main` target installed, and adding a Rust static
  library/FFI layer only for the small pure-C state logic adds panic-handler,
  allocator, ABI and link-risk without improving Zephyr driver reliability.
- Keep firmware C/Zephyr with static allocation (FSMs use fixed structs, no heap),
  explicit enums/actions, small pure modules, `-Wall -Wextra -Werror` host checks,
  and unchanged loader recovery. Rust/Python remain fine for host-side tools; an
  isolated Rust module via FFI can be revisited only if toolchain support is
  proven and a concrete memory-safety need justifies it.
