#!/usr/bin/env python3
"""MQTT / Home Assistant telemetry bridge for the clean power-monitor firmware.

Connects to the Pendant over BLE (telemetry characteristic 632de011), publishes
telemetry + optional Home Assistant MQTT Discovery configs to a local MQTT
broker using a minimal built-in MQTT 3.1.1 QoS0 client (no external packages).
Use --dry-run to print messages without a broker.
"""
from __future__ import annotations

import argparse
import asyncio
import datetime
import json
import re
import socket
import struct
import sys
import time

from bleak import BleakClient, BleakScanner

TELEMETRY_CHR = '632de011-604c-446b-a80f-7963e950f3fb'


def parse_packet(data: bytes) -> dict:
    if len(data) < 32:
        raise ValueError(f'short packet {len(data)}')
    (ver, flags, rc, soc, mv, current_ma, temp_0_1k, gauge_flags,
     cpu_permille, rsv, uptime_ms, seq, net_hb) = struct.unpack(
        '<BBbBHhHHHHQII', data[:32])
    return {
        'version': ver, 'flags': flags,
        'valid': bool(flags & 1), 'charging': bool(flags & 2), 'rc': rc,
        'soc': soc, 'mv': mv, 'current_ma': current_ma,
        'temp_0_1k': temp_0_1k,
        'temp_c': round(temp_0_1k / 10.0 - 273.15, 2),
        'gauge_flags': gauge_flags, 'cpu_load_permille': cpu_permille,
        'uptime_ms': uptime_ms, 'seq': seq, 'net_hb': net_hb,
    }


def _varint(n: int) -> bytes:
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def _mqtt_str(s: str | bytes) -> bytes:
    b = s.encode() if isinstance(s, str) else s
    return struct.pack('>H', len(b)) + b


class MiniMqtt:
    """Minimal MQTT 3.1.1 QoS0 publisher (CONNECT + PUBLISH + DISCONNECT)."""

    def __init__(self, host: str, port: int, client_id: str):
        self.host = host
        self.port = port
        self.client_id = client_id
        self.sock: socket.socket | None = None
        self.connected = False
        self.published = 0

    def connect(self, timeout: float = 4.0):
        self.close()
        s = socket.create_connection((self.host, self.port), timeout=timeout)
        payload = (_mqtt_str('MQTT') + bytes([4, 2]) +
                   struct.pack('>H', 60) + _mqtt_str(self.client_id))
        s.sendall(b'\x10' + _varint(len(payload)) + payload)
        connack = s.recv(4)
        if len(connack) < 4 or connack[0] != 0x20 or connack[3] != 0:
            s.close()
            raise ConnectionError(f'bad CONNACK: {connack!r}')
        self.sock = s
        self.connected = True

    def publish(self, topic: str, payload: str | bytes, retain: bool = False):
        if not self.connected or self.sock is None:
            self.connect()
        body = _mqtt_str(topic) + (payload.encode() if isinstance(payload, str) else payload)
        header = 0x30 | (0x01 if retain else 0x00)
        try:
            self.sock.sendall(bytes([header]) + _varint(len(body)) + body)
            self.published += 1
        except OSError:
            self.close()
            self.connect()
            self.sock.sendall(bytes([header]) + _varint(len(body)) + body)
            self.published += 1

    def close(self):
        if self.connected and self.sock is not None:
            try:
                self.sock.sendall(b'\xe0\x00')
            except OSError:
                pass
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
        self.sock = None
        self.connected = False


class DryRunMqtt:
    def __init__(self):
        self.published = 0

    def publish(self, topic: str, payload: str | bytes, retain: bool = False):
        self.published += 1
        print(f'MQTT {topic} retain={int(retain)} payload={payload}', flush=True)

    def close(self):
        pass


def discovery_configs(device_id: str):
    base = f'pendant/{device_id}'
    dev = {
        'identifiers': [device_id],
        'name': 'Limitless Pendant',
        'manufacturer': 'Pendant Local',
        'model': 'Own Firmware (Power Monitor)',
    }
    avail = f'{base}/availability'
    sensors = [
        ('battery_soc', 'Battery', '%', 'battery', 'sensor', 'battery_soc'),
        ('voltage', 'Battery Voltage', 'V', 'voltage', 'sensor', 'voltage'),
        ('current', 'Battery Current', 'mA', 'current', 'sensor', 'current'),
        ('temperature', 'Battery Temperature', '°C', 'temperature', 'sensor', 'temperature'),
        ('cpu_load', 'CPU Load', '%', None, 'sensor', 'cpu_load'),
        ('net_hb', 'Net Heartbeat', 'count', None, 'sensor', 'net_hb'),
    ]
    out = []
    for key, name, unit, dclass, comp, topic in sensors:
        cfg = {
            'name': f'Pendant {name}',
            'unique_id': f'{device_id}_{key}',
            'state_topic': f'{base}/sensor/{topic}',
            'availability_topic': avail,
            'unit_of_measurement': unit,
            'device': dev,
        }
        if dclass:
            cfg['device_class'] = dclass
        if key == 'battery_soc':
            cfg['value_template'] = '{{ value_json.value }}'
            cfg['state_topic'] = f'{base}/sensor/battery_soc'
            cfg['payload_available'] = 'online'
            cfg['payload_not_available'] = 'offline'
        out.append((f'homeassistant/{comp}/{device_id}/{key}/config', json.dumps(cfg), True))
    for key, name in [('charging', 'Battery Charging')]:
        cfg = {
            'name': f'Pendant {name}',
            'unique_id': f'{device_id}_{key}',
            'state_topic': f'{base}/binary_sensor/{key}',
            'availability_topic': avail,
            'device_class': 'battery_charging',
            'device': dev,
        }
        out.append((f'homeassistant/binary_sensor/{device_id}/{key}/config', json.dumps(cfg), True))
    return out


def publish_sample(mqtt, device_id: str, p: dict):
    base = f'pendant/{device_id}'
    state = dict(p)
    state['host_time'] = datetime.datetime.now().isoformat(timespec='milliseconds')
    # scalar sensor topics
    mqtt.publish(f'{base}/sensor/battery_soc', json.dumps({'value': p['soc']}), retain=True)
    mqtt.publish(f'{base}/sensor/voltage', f'{p["mv"] / 1000.0:.3f}')
    mqtt.publish(f'{base}/sensor/current', str(p['current_ma']))
    mqtt.publish(f'{base}/sensor/temperature', f'{p["temp_c"]:.2f}')
    mqtt.publish(f'{base}/sensor/cpu_load', f'{p["cpu_load_permille"] / 10.0:.1f}')
    mqtt.publish(f'{base}/sensor/net_hb', str(p['net_hb']))
    mqtt.publish(f'{base}/binary_sensor/charging', 'ON' if p['charging'] else 'OFF', retain=True)
    mqtt.publish(f'{base}/telemetry', json.dumps(state, sort_keys=True))
    mqtt.publish(f'{base}/state', json.dumps({
        'soc': p['soc'], 'mv': p['mv'], 'current_ma': p['current_ma'],
        'temp_c': p['temp_c'], 'charging': p['charging'], 'valid': p['valid'],
        'cpu_load_permille': p['cpu_load_permille'], 'net_hb': p['net_hb'],
        'uptime_ms': p['uptime_ms'], 'seq': p['seq'],
    }, sort_keys=True), retain=True)


async def find_pendant():
    for attempt in range(3):
        devices = await BleakScanner.discover(timeout=10.0)
        for d in devices:
            if d.name and 'Pendant' in d.name:
                return d
        print(f'scan attempt {attempt + 1}: Pendant not found', flush=True)
    return None


async def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--broker', default='127.0.0.1:1883')
    ap.add_argument('--device-id', default='pendant')
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--no-discovery', action='store_true')
    ap.add_argument('--seconds', type=float, default=0.0)
    ap.add_argument('--client-id', default='pendant-mqtt-bridge')
    args = ap.parse_args()
    device_id = re.sub(r'[^A-Za-z0-9_-]', '_', args.device_id)
    if args.dry_run:
        mqtt = DryRunMqtt()
    else:
        host, _, port = args.broker.rpartition(':')
        if not host:
            host, port = '127.0.0.1', args.broker
        mqtt = MiniMqtt(host, int(port), args.client_id)
        mqtt.connect()
    base = f'pendant/{device_id}'
    if not args.no_discovery:
        for topic, payload, retain in discovery_configs(device_id):
            mqtt.publish(topic, payload, retain=retain)
    mqtt.publish(f'{base}/availability', 'online', retain=True)
    device = await find_pendant()
    if device is None:
        mqtt.close()
        print('Pendant not found', flush=True)
        return 2
    print(f'bridge connected to {device.address} {device.name} broker={args.broker}', flush=True)
    queue: asyncio.Queue[dict] = asyncio.Queue(maxsize=32)

    def on_notify(_h, data):
        try:
            p = parse_packet(bytes(data))
        except Exception as exc:
            print(f'bad packet: {exc}', flush=True)
            return
        try:
            queue.put_nowait(p)
        except asyncio.QueueFull:
            try:
                queue.get_nowait()
            except asyncio.QueueEmpty:
                pass
            queue.put_nowait(p)

    try:
        async with BleakClient(device) as client:
            await client.start_notify(TELEMETRY_CHR, on_notify)
            try:
                raw = await client.read_gatt_char(TELEMETRY_CHR)
                on_notify(0, raw)
            except Exception as exc:
                print(f'telemetry read failed: {exc}', flush=True)
            end = time.time() + args.seconds if args.seconds else None
            while end is None or time.time() < end:
                try:
                    p = await asyncio.wait_for(queue.get(), timeout=1.0)
                except asyncio.TimeoutError:
                    continue
                publish_sample(mqtt, device_id, p)
                print(f'publish seq={p["seq"]} soc={p["soc"]}% mv={p["mv"]} '
                      f'cpu={p["cpu_load_permille"] / 10:.1f}% net={p["net_hb"]} '
                      f'published={mqtt.published}', flush=True)
            await client.stop_notify(TELEMETRY_CHR)
    finally:
        mqtt.publish(f'{base}/availability', 'offline', retain=True)
        mqtt.close()
    print(f'MQTT_BRIDGE_DONE published={mqtt.published}', flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(asyncio.run(main()))
