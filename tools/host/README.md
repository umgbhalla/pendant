# Host quick-win tools

Local-only host utilities that work over the existing USB CDC shell / BLE
telemetry without firmware changes.

## `pendantctl.py` — USB control CLI / live watch / JSON-RPC

Wraps the clean power-monitor shell (`battery`, `telemetry`, `blestatus`,
`netstatus`, `led`) and prints text, JSON, a live dashboard, or CSV. `rpc`
speaks line-delimited JSON on stdin/stdout (`{"id":1,"op":"status"}`).

```sh
.venv/bin/python tools/host/pendantctl.py status
.venv/bin/python tools/host/pendantctl.py status --json
.venv/bin/python tools/host/pendantctl.py watch --seconds 30 --interval 1 --csv build/watch.csv
printf '{"id":1,"op":"status"}\n' | .venv/bin/python tools/host/pendantctl.py rpc
```

## `mqtt_bridge.py` — BLE telemetry → MQTT / Home Assistant

Connects over BLE to the power-monitor telemetry characteristic (`632de011`),
publishes scalar sensors, a retained state JSON, and Home Assistant MQTT
Discovery configs. Uses a minimal built-in MQTT 3.1.1 QoS0 client (no extra
Python packages). `--dry-run` prints messages without a broker.

```sh
.venv/bin/python tools/host/mqtt_bridge.py --broker 127.0.0.1:1883 --seconds 30
.venv/bin/python tools/host/mqtt_bridge.py --dry-run --seconds 5
```

`mqtt_test_broker.py` is a loopback-only test broker (CONNECT/CONNACK + QoS0
PUBLISH capture) used to verify the wire behavior without Mosquitto/HA:

```sh
.venv/bin/python tools/host/mqtt_test_broker.py --port 18884 --seconds 20 \
  --out build/mqtt-test.jsonl &
.venv/bin/python tools/host/mqtt_bridge.py --broker 127.0.0.1:18884 --seconds 6
```

## `power_baseline.py` — low-power regression gate

Checks captured telemetry CSV(s) against the verified clean-power baseline:
valid gauge, no charging, low CPU load, steady ~10 Hz net-core heartbeat,
stable/cooling temperature, bounded voltage slope. Exit 0 = PASS, 1 = FAIL.

```sh
.venv/bin/python tools/host/power_baseline.py \
  build/power-fw/battery-log-onbattery-3min-2026-12-18.csv \
  build/power-fw/battery-log-led-ab-2026-12-18.csv --phase off1,green,off2
```
