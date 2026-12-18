#!/usr/bin/env python3
"""Tiny local MQTT 3.1.1 test broker (CONNECT/CONNACK + QoS0 PUBLISH capture).

Used only to verify tools/host/mqtt_bridge.py loopback wire behavior when no
Mosquitto/Home Assistant broker is installed. Binds 127.0.0.1 by default.
"""
import argparse
import json
import pathlib
import socket
import struct
import time


def read_exact(conn, n):
    buf = b''
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise EOFError
        buf += chunk
    return buf


def read_packet(conn):
    h = read_exact(conn, 1)[0]
    mult = 1
    rem = 0
    while True:
        b = read_exact(conn, 1)[0]
        rem += (b & 0x7F) * mult
        if not (b & 0x80):
            break
        mult *= 128
    body = read_exact(conn, rem) if rem else b''
    return h, body


def varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=18884)
    ap.add_argument('--seconds', type=float, default=30.0)
    ap.add_argument('--out', type=pathlib.Path, default=None)
    args = ap.parse_args()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', args.port))
    srv.listen(4)
    srv.settimeout(1.0)
    out = args.out.open('w') if args.out else None
    print(f'TEST_BROKER_READY port={args.port}', flush=True)
    count = 0
    end = time.time() + args.seconds
    try:
        while time.time() < end:
            try:
                conn, _addr = srv.accept()
            except socket.timeout:
                continue
            conn.settimeout(2.0)
            try:
                while time.time() < end:
                    try:
                        h, body = read_packet(conn)
                    except (EOFError, socket.timeout):
                        break
                    ptype = h >> 4
                    if ptype == 1:  # CONNECT -> CONNACK
                        conn.sendall(b'\x20\x02\x00\x00')
                    elif ptype == 3:  # PUBLISH QoS0
                        tlen = struct.unpack('>H', body[:2])[0]
                        topic = body[2:2 + tlen].decode('utf-8', 'replace')
                        payload = body[2 + tlen:].decode('utf-8', 'replace')
                        count += 1
                        rec = {'n': count, 'topic': topic,
                               'retain': bool(h & 1), 'payload': payload}
                        line = json.dumps(rec, sort_keys=True)
                        print('MQTT_PUB ' + line, flush=True)
                        if out:
                            out.write(line + '\n')
                            out.flush()
                    elif ptype == 14:  # DISCONNECT
                        break
            finally:
                conn.close()
    finally:
        if out:
            out.close()
        srv.close()
    print(f'TEST_BROKER_DONE published={count}', flush=True)


if __name__ == '__main__':
    main()
