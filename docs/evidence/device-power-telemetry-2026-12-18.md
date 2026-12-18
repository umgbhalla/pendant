# Clean BLE-only power / telemetry firmware — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem101` (macOS re-enumerated the port after power cycle;
USB serial `CEEC651DF709FDA6`). Same loader `0x0..0x13FFF` (unchanged
`fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`).

Purpose: isolate heat/power behavior of the full pendant app by flashing a clean
BLE-only build with no Wi-Fi/RPU auto-start, no audio/Opus/HPKE, slow BLE
advertising, read-only BQ27427 battery sampling, CPU load telemetry, and BLE
battery/telemetry GATT services.

## Firmware built

Source: `build/power-fw/src` (local gitignored tree).

- **C/Zephyr/NCS** clean modular build; reuses only our embedded net-core HCI
  controller (`net_image.S`, 126,244 B signed) and PCD recovery (`net_update.c`).
- No nRF7002/Wi-Fi stack, no WPA supplicant, no Opus/audio/HPKE, no PSA app work.
- **BQ27427 read-only sampler** on I2C1 (`SDA P1.06 / SCL P1.14`, addr `0x55`,
  100 kHz) reading registers `0x04` voltage, `0x06` flags, `0x10` signed avg
  current, `0x1C` SOC, `0x1E` internal temp; no configuration/seal/control
  writes. Poll every 2 s.
- **CPU_LOAD** app-core load (permille) via Zephyr idle hooks; net-core heartbeat
  count read from shared SRAM `0x2007EFF4`.
- **BLE GATT** (fixed address `F6:CE:36:12:34:57`, slow 1.0–1.1 s connectable
  advertising, name `Pendant`, MTU 247, open/no SMP):
  - standard Battery Service `0x180F` / Battery Level `0x2A19` (read + notify)
  - custom telemetry service `632de010-…` / characteristic `632de011-…`
    (read + notify)
  - 32-byte little-endian packet: version, valid/charging flags, rc, soc,
    mv, current_ma, temp_0_1k, gauge_flags, cpu_load_permille, uptime_ms,
    sequence, net_hb_count.
- **USB CDC shell** (`2FE3:0112` “Pendant Power Monitor”): `battery [read]`,
  `telemetry`, `blestatus`, `bleadv`, `recovery`, `reboot`, `netstatus`,
  `netupdate`.
- Host logger `build/power-fw/ble_battery_log.py` subscribes to BLE telemetry
  and writes CSV (`--seconds N --out FILE`).

Build/layout:
- raw app **260,896 B** (`0x3FB20`), CRC32 `0xd12cdc0a`, sha256
  `b5362f5a2928d4480d9c92d7a1200d0b84b32530636b73010b3375e5678da314`;
- signed app **261,047 B**, CRC32 `0x0110a7a3`, sha256
  `e070c0a1cf46a76bab42caa80ea00967c18090a54c0dfe36b18f9d7cfb4e6019`;
- `imgtool verify` digest
  `58706f246e36d78bfa8614ad15827df8bc7867a08eda846e0e2ab305fbe622c3`;
- linker: **FLASH 260,896 / 827,226 B (31.54%)**, RAM **173,712 / 450,560 B
  (38.55%)**; loader unchanged;
- flashed via app shell `recovery` → loader CDC `2FE3:0110` → upload 22.1 s →
  reset rc=0 (`build/power-fw/update-power-fw-2026-12-18.log` and
  `update-power-fw-addr-2026-12-18.log`).

## Hardware logs

Boot/USB evidence (`build/power-fw/boot-check-2026-12-18.log`):

```text
USB: idVendor=0x2fe3 idProduct=0x0112  "Pendant Power Monitor"
help: battery, telemetry, blestatus, bleadv, recovery, reboot,
      netstatus, netupdate
net ipc magic=0x4e455431 (NET1) count=79; pcd=0x00000000; extdomain=0x00000012
BATTERY seq=4 uptime_ms=7118 valid=1 charging=1 rc=0 mv=4155 current_ma=88
        temp_0_1k=3091 temp_c=36 soc=82 flags=0x0188 errors=0
TELEMETRY cpu_load_permille=0 net_hb=80 packet_len=32 packet_hex=01030052...
BLESTATUS addr=F6:CE:36:12:34:57 ready=1 adv_rc=0 connected=0 ...
```

Note: after initial build on address `…:56`, macOS CoreBluetooth served a stale
GATT cache from the old app (showing `632de001` services); the telemetry build
was given fixed address `…:57` so host service discovery is clean. The final
flashed image is the `…:57` build with the `58706f24…` verify digest.

### USB-connected charging baseline

`build/power-fw/ble-battery-log-usb-2026-12-18.log`
(`battery-log-usb-2026-12-18.csv`), BLE telemetry read + 2 s notifications:

```text
found C1CB1473-C3CA-5C77-E5CD-C2BB546EB5C6 Pendant
connected=True mtu=247
BAS battery level=83%
seq=22 valid=1 chg=1 soc=83% mv=4181 i=89mA temp=33.75C cpu=0.0% net=446
seq=24 valid=1 chg=1 soc=84% mv=4182 i=88mA temp=33.75C cpu=0.0% net=467
...
seq=30 valid=1 chg=1 soc=84% mv=4184 i=89mA temp=33.65C cpu=0.0% net=587
```

### Battery-only 3-minute capture

After unplugging USB during a 45 s log, then running a 3-minute battery-only
BLE capture (`build/power-fw/ble-battery-log-onbattery-3min-2026-12-18.log`,
CSV `battery-log-onbattery-3min-2026-12-18.csv`), 91 samples:

```text
host_time 2026-12-18T12:13:20.693 -> 2026-12-18T12:16:20.241
uptime_ms 205762 -> 386371   seq 103 -> 193
charging=0 all samples · valid=1 all samples · rc=0 all samples
SOC 84% -> 84%
mv 4101 -> 4093 (min 4093, max 4101, avg 4095.791)
current_ma 0 (avg device current register reads 0 mA on battery)
temp_c 29.75 -> 26.95 (min 26.95, max 29.75, avg 28.147)
cpu_load_permille 0..1 (max 0.1% = 1 permille; avg 0.341 permille ≈ 0.034%)
net_hb 2061 -> 3855 (steady 10 Hz; 20 counts per 2 s)
```

## Findings

- Clean BLE-only firmware is effectively idle compute: **0–0.1% CPU load**; no
  app-core spin. Net core only emits its 10 Hz heartbeat.
- On USB charging it drew **+88–89 mA** and the gauge reported ~33–34 °C; after
  unplug, temperature fell steadily over 3 minutes to ~27 °C with only an 8 mV
  voltage drop and stable 84% SOC, so no thermal runaway and no obvious leak.
- BQ27427 average current reads **0 mA on battery idle** (below the gauge's
  average-current quantization at this small load), while +88–89 mA charging is
  clearly measured; voltage/temperature trends remain usable.
- The full pendant app's likely heat contributors remain nRF7002 Wi-Fi boot
  auto-start with low-power disabled, WPA supplicant/activity, fast BLE
  advertising, and USB charging while plugged in — not raw app-core compute.

Logs are local gitignored under `build/power-fw/`; this document records the
observed values and reproducibility.
