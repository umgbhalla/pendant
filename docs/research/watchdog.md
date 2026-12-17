# nRF5340 WDT (watchdog@18000, Zephyr `nordic,nrf-wdt`): public-doc reference

Scope: public documentation only (Nordic nRF5340 Product Specification, Zephyr devicetree and driver sources). No device data, no repo device-dumps, no non-public material. Research date: 2026-12-17.

Caveat on method: the WebFetch tool returns model-processed excerpts, not byte-verbatim copies. Register offsets, reset values and the timeout formula below were read from the Nordic PS page and should be re-checked against the PS revision you target. Zephyr source details come from fetched excerpts of the cited files.

## Sources

- Nordic nRF5340 PS, WDT chapter (canonical, 301/302 redirect from infocenter): http://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/wdt.html (also https://infocenter.nordicsemi.com/topic/ps_nrf5340/wdt.html and https://docs.nordicsemi.com/bundle/ps_nrf5340/page/wdt.html)
- Zephyr devicetree, nRF5340 peripherals (WDT nodes): https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/dts/arm/nordic/nrf5340_cpuapp_peripherals.dtsi
- Zephyr nordic,nrf-wdt binding page: https://docs.zephyrproject.org/latest/build/dts/api/bindings/watchdog/nordic%2Cnrf-wdt.html
- Zephyr nRF WDT driver: https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/watchdog/wdt_nrfx.c
- Zephyr watchdog API header (doc comments): https://github.com/zephyrproject-rtos/zephyr/blob/main/include/zephyr/drivers/watchdog.h
- Zephyr watchdog sample: https://github.com/zephyrproject-rtos/zephyr/blob/main/samples/drivers/watchdog/src/main.c

## 1. Node and instances

- Devicetree node: `wdt: wdt0: watchdog@18000`, `compatible = "nordic,nrf-wdt"`, `reg = <0x18000 0x1000>`, `interrupts = <24 ...>`, `status = "okay"`. (Source: nrf5340_cpuapp_peripherals.dtsi)
- `wdt1: watchdog@19000`, same compatible, IRQ 25, `status = "disabled"` by default. (Same source)
- Nordic PS instance table: WDT0 at 0x50018000 (secure) / 0x40018000 (non-secure); WDT1 at 0x50019000 / 0x40019000; network-core WDT at 0x4100B000. (PS WDT page)
- Driver compatible in C: `#define DT_DRV_COMPAT nordic_nrf_wdt` (underscore form is Zephyr's C macro convention for `nordic,nrf-wdt`). (wdt_nrfx.c)

## 2. Default / typical timeout

- Hardware reset value of CRV is 0xFFFFFFFF, i.e. the maximum. Timeout formula from the PS: `timeout [s] = (CRV + 1) / 32768`. At reset value that is 131072 s, about 36.4 hours. (PS WDT page)
- Minimum valid CRV is 0xF, giving (0xF+1)/32768 s, about 0.49 ms. (PS WDT page: "valid range 0xF-0xFFFFFFFF")
- Zephyr does not set a hardware default: the application calls `wdt_install_timeout()` with `window.max` in **milliseconds**, then `wdt_setup()`. The driver rejects `window.max == 0` and values above `NRF_WDT_RR_VALUE_MS`, and requires `window.min == 0`. (watchdog.h, wdt_nrfx.c)
- Converting ms to CRV: CRV ≈ ms × 32.768 − 1 (e.g. 2000 ms → CRV 65535 → (65536)/32768 = 2 s). Exact driver rounding and the value of `NRF_WDT_RR_VALUE_MS` are **not in the fetched public text** — needs the nrfx header (`nrfx_wdt.h`), which I could not fetch (404 on the path tried), so mark as needs non-public/community source or a direct check of the SDK tree.
- Zephyr sample (excerpt): generic defaults `WDT_MAX_WINDOW 1000U` ms, `WDT_MIN_WINDOW 0U`, `WDG_FEED_INTERVAL 50U` ms, and no nRF5340-specific entry (only `nordic_nrf_gswdt` for nRF54H20 has its own). So the sample's implied timeout on nRF5340 is 1000 ms, and it feeds every 50 ms. Verify against the sample source tree for your Zephyr version.
- Typical in-tree timeout for a given board: **not in public docs** I could fetch — the nRF5340DK DTS fetched had no watchdog node override. Needs non-public/community source for real firmware values.

## 3. Reload registers and how firmware kicks it

- **Eight** reload registers: RR[0]..RR[7], at offsets 0x600 + n×0x4 (RR[n] reset 0x00000000). (PS WDT page: "The number of reload request registers is eight")
- **RREN** (offset 0x508, reset 0x00000001): bits A–H enable RR[0]–RR[7]. Reset value enables only **RR[0]**. (PS)
- **Kick**: write the key **0x6E524635** to every *enabled* RR[n]. This reloads the counter with CRV. (PS: "Writing 0x6E524635 to all enabled RR registers reloads the counter with CRV"; RR[n] field: "Value to request a reload of the watchdog timer")
- **REQSTATUS** (offset 0x404, reset 0x00000001): read-only, bits A–H per RR[n]: 0 = DisabledOrRequested, 1 = EnabledAndUnrequested. (PS)
- Consequence: if any enabled RR is not reloaded in time, the WDT times out. Missing one enabled register is enough. (PS semantics, plus Nordic DevZone thread https://devzone.nordicsemi.com/f/nordic-q-a/24751/watchdog---find-out-which-reload-register-has-triggered-reset, which is a community source and is not verified here)
- **Zephyr API** (not raw register writes): `wdt_feed(dev, channel_id)`. Return codes: `-EINVAL` if no installed timeout for the channel; `-EAGAIN` if the watchdog is not running. The nRF driver maps `wdt_feed` to `nrfx_wdt_channel_feed()`, i.e. it writes the RR register for that channel. (watchdog.h, wdt_nrfx.c)
- Zephyr's `wdt_nrf_install_timeout` allocates one channel per call; later channels must match the first channel's timeout. Only `WDT_FLAG_RESET_SOC` is accepted. (wdt_nrfx.c)

## 4. Config, lock and stop behaviour (PS)

- `CONFIG` (0x50C, reset 0x00000001): SLEEP (bit A), HALT (bit B), STOPEN (bit C).
- **SLEEP**: 0 = pause while CPU sleeps; 1 = keep running. Reset = 1, i.e. the WDT **keeps counting during sleep by default**. (PS)
- **HALT**: 0 = pause while halted by debugger; 1 = run. Reset = 0, i.e. paused when debugger halts. (PS)
- **STOPEN**: 0 = disable stopping, 1 = enable. Stopping also needs TSEN = 0x6E524635 and the STOP task. (PS)
- CRV, RREN and CONFIG are **blocked while the WDT is running**; configure before the START task. A TIMEOUT event leads automatically to a watchdog reset. (PS)
- Zephyr flags: `WDT_OPT_PAUSE_IN_SLEEP` and `WDT_OPT_PAUSE_HALTED_BY_DBG` map onto SLEEP/HALT. Driver logic (as fetched): run-in-sleep is set unless `WDT_OPT_PAUSE_IN_SLEEP` is passed, and run-in-halt is set unless `WDT_OPT_PAUSE_HALTED_BY_DBG` is passed. **Discrepancy to check**: that reading would make HALT=1 (run) by default in Zephyr, while the PS reset value of HALT is 0 (paused). Verify in the source before relying on halt behaviour.
- Zephyr `wdt_disable` for nRF returns `-EPERM` unless the nrfx build has the STOP capability; with it, the driver calls `nrfx_wdt_stop()`. (wdt_nrfx.c) Per PS, that also depends on STOPEN being set at configure time. So on a typical build the WDT cannot be stopped at runtime. (Inference from PS + driver text; mark as needs check.)
- Timing accuracy: the PS electrical table for tWDT timeout has only placeholder entries ("..") — **no numeric accuracy or tolerance given in public PS**.

## 5. Callbacks

- Zephyr's sample notes that the Nordic pre-reset callback has **61.2 µs** before the reset, "which is too short for this sample to do anything useful". (sample main.c excerpt)
- So a pre-reset callback cannot be used to save state. Public docs give no other pre-reset window.

## 6. What a long-running RAM payload thread must do

From public docs only:

1. The WDT is a hardware counter. It counts regardless of where the code runs (flash or RAM), so **running from RAM does not change the timeout**. Public docs say nothing special about RAM-resident code.
2. The thread (or whichever context owns the kick) must reload every enabled RR[n] with 0x6E524635 (or call `wdt_feed()` for each installed channel) at an interval **shorter than the configured timeout**, every time, for the life of the payload. Zephyr sample pattern: feed at a fixed interval well below `window.max`, e.g. 1000 ms timeout / 50 ms feed in the sample.
3. Every enabled RR register must be fed. If only RR[0] is enabled (reset RREN), one feed call is enough. If more channels are installed, feed each one.
4. The feeding context must not be starved. A long compute loop that never yields, or a higher-priority thread that blocks the feeder, will let the timeout expire. The public PS does not state a priority rule; this is a Zephyr scheduling issue.
5. There is no public pre-reset interrupt window worth using (see §5). Do not design around a callback.
6. Do not expect to reconfigure or stop the WDT from the payload. CRV/RREN/CONFIG are locked while running, and runtime stop needs STOPEN plus the TSEN key and the STOP task. Plan the kick loop and the timeout before START.
7. Secure/non-secure: the WDT has both secure (0x50018000) and non-secure (0x40018000) aliases in the PS table. Which alias a RAM payload sees, and whether it is allowed to kick the one the app core uses, depends on TrustZone/SPU setup. **Needs non-public/community source** for the actual access policy in this firmware.

## Not in public docs (needs non-public/community source)

- Real default timeout used by the pendant's firmware or bootloader (MCUboot or other). Public docs give only the reset value (36.4 h) and the sample's 1000 ms.
- Value of `NRF_WDT_RR_VALUE_MS` (nrfx) and the exact ms-to-CRV rounding in the Zephyr driver.
- Whether a bootloader enables the WDT before the application starts, and with which RREN/CRV.
- TrustZone/SPU policy for WDT0/WDT1 on this board.
- Whether the Zephyr STOP path is compiled in for the pendant build.
- Exact RR-channel count used by the pendant firmware.
- Any nRF5340 errata affecting the WDT. None was found in the searches; check the nRF5340 errata for your PS revision.
