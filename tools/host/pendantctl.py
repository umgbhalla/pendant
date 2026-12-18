#!/usr/bin/env python3
"""pendantctl — host USB control/telemetry CLI for owned Pendant firmware.

Quick-win host tool wrapping the USB CDC shell (no firmware changes required).
Supports profiles with `battery` + `telemetry` (clean power-monitor build) and
the full pendant app (`blestatus`, `micsync`, etc. via shell). Safe allowlist
only: status/telemetry/battery/blestatus/netstatus/led read + watch + JSON-RPC.
"""
from __future__ import annotations

import argparse
import csv
import glob
import json
import pathlib
import re
import struct
import sys
import time
from datetime import datetime

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
from pendant_shell import PendantShell  # noqa: E402

KV_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)")


def intval(v: str):
    try:
        if v.startswith("0x") or v.startswith("0X"):
            return int(v, 16)
        if v.lstrip("-").isdigit():
            return int(v)
        if v.lower() in ("true", "false"):
            return v.lower() == "true"
    except Exception:
        pass
    return v


def parse_kv(line: str) -> dict:
    return {k: intval(v) for k, v in KV_RE.findall(line)}


def find_port(port: str | None) -> str:
    if port:
        return port
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        raise RuntimeError("no /dev/cu.usbmodem* port found")
    return ports[0]


def parse_battery(text: str) -> dict | None:
    for line in text.splitlines():
        if not line.strip().startswith("BATTERY "):
            continue
        d = parse_kv(line)
        if "flags" in d:
            d["gauge_flags"] = d.pop("flags")
        if "temp_0_1k" in d:
            try:
                d["temp_c"] = round(d["temp_0_1k"] / 10.0 - 273.15, 2)
            except Exception:
                pass
        return d
    return None


def parse_telemetry(text: str) -> dict | None:
    for line in text.splitlines():
        if not line.strip().startswith("TELEMETRY "):
            continue
        d = parse_kv(line)
        hexstr = str(d.get("packet_hex", ""))
        raw = bytes.fromhex(hexstr) if hexstr else b""
        if len(raw) >= 32:
            (ver, flags, rc, soc, mv, current_ma, temp_0_1k, gauge_flags,
             cpu_permille, rsv, uptime_ms, seq, net_hb) = struct.unpack(
                "<BBbBHhHHHHQII", raw[:32])
            d.update({
                "packet_len": len(raw),
                "version": ver,
                "flags": flags,
                "valid": bool(flags & 1),
                "charging": bool(flags & 2),
                "read_rc": rc,
                "soc": soc,
                "mv": mv,
                "current_ma": current_ma,
                "temp_0_1k": temp_0_1k,
                "temp_c": round(temp_0_1k / 10.0 - 273.15, 2),
                "gauge_flags": gauge_flags,
                "cpu_load_permille": cpu_permille,
                "uptime_ms": uptime_ms,
                "seq": seq,
                "net_hb": net_hb,
            })
        return d
    return None


def parse_netstatus(text: str) -> dict | None:
    for line in text.splitlines():
        if "net ipc magic=" not in line:
            continue
        d = parse_kv(line)
        d["net1"] = "(NET1)" in line
        return d
    return None


def parse_blestatus(text: str) -> dict | None:
    for line in text.splitlines():
        if line.strip().startswith("BLESTATUS "):
            return parse_kv(line)
    return None


def parse_led(text: str) -> dict | None:
    for line in text.splitlines():
        if line.strip().startswith("LED "):
            return parse_kv(line)
    return None


def read_status(sh: PendantShell, include_heavy: bool = True) -> dict:
    out = {"host_time": datetime.now().isoformat(timespec="milliseconds"),
           "raw": {}}
    for cmd, key, parser in [
        ("blestatus", "blestatus", parse_blestatus),
        ("battery", "battery", parse_battery),
        ("telemetry", "telemetry", parse_telemetry),
        ("netstatus", "netstatus", parse_netstatus),
        ("led", "led", parse_led),
    ]:
        try:
            text = sh.cmd(cmd, wait=3)
        except Exception as exc:  # keep other fields available
            out["raw"][cmd] = f"error: {type(exc).__name__}: {exc}"
            continue
        out["raw"][cmd] = text
        parsed = parser(text) if text else None
        if parsed is not None:
            out[key] = parsed
    if "battery" in out and "telemetry" in out:
        out["profile"] = "power-monitor"
    elif "blestatus" in out:
        out["profile"] = "pendant"
    else:
        out["profile"] = "unknown"
    return out


def print_status_line(st: dict, json_mode: bool = False):
    if json_mode:
        print(json.dumps(st, sort_keys=True), flush=True)
        return
    p = st.get("profile", "?")
    parts = [f"[{p}]"]
    t = st.get("telemetry", {})
    b = st.get("battery", {})
    bs = st.get("blestatus", {})
    if t:
        parts.append(
            f"uptime={t.get('uptime_ms', 0) / 1000:.1f}s "
            f"seq={t.get('seq')} cpu={t.get('cpu_load_permille', 0) / 10:.1f}% "
            f"net={t.get('net_hb')}"
        )
    if b:
        parts.append(
            f"bat={b.get('mv')}mV {b.get('current_ma')}mA "
            f"{b.get('soc')}% {b.get('temp_c')}C "
            f"valid={b.get('valid')} chg={b.get('charging')}"
        )
    elif t:
        parts.append(
            f"bat={t.get('mv')}mV {t.get('current_ma')}mA "
            f"{t.get('soc')}% {t.get('temp_c')}C "
            f"valid={t.get('valid')} chg={t.get('charging')}"
        )
    if bs:
        parts.append(
            f"ble_ready={bs.get('ready')} adv={bs.get('adv_rc')} "
            f"conn={bs.get('connected')} mtu={bs.get('mtu')}"
        )
    print(" ".join(parts), flush=True)


def cmd_status(args):
    port = find_port(args.port)
    with PendantShell(port) as sh:
        st = read_status(sh)
    st["port"] = port
    if args.json:
        print(json.dumps(st, indent=2, sort_keys=True))
    else:
        print_status_line(st)
        if "raw" in st and not st.get("blestatus") and not st.get("battery"):
            print(st["raw"])
    return 0


def cmd_watch(args):
    port = find_port(args.port)
    fields = [
        "host_time", "profile", "uptime_ms", "seq", "mv", "current_ma",
        "temp_c", "soc", "charging", "valid", "cpu_load_permille", "net_hb",
        "connected", "mtu",
    ]
    rows = []
    csv_file = None
    csv_writer = None
    if args.csv:
        args.csv.parent.mkdir(parents=True, exist_ok=True)
        csv_file = args.csv.open("w", newline="")
        csv_writer = csv.DictWriter(csv_file, fieldnames=fields)
        csv_writer.writeheader()
    deadline = time.time() + args.seconds if args.seconds else None
    clear = sys.stdout.isatty() and not args.json_lines
    try:
        with PendantShell(port) as sh:
            while True:
                st = read_status(sh)
                st["port"] = port
                t = st.get("telemetry", {})
                b = st.get("battery", t)
                bs = st.get("blestatus", {})
                row = {
                    "host_time": st["host_time"],
                    "profile": st.get("profile"),
                    "uptime_ms": t.get("uptime_ms", b.get("uptime_ms")),
                    "seq": t.get("seq", b.get("seq")),
                    "mv": b.get("mv"),
                    "current_ma": b.get("current_ma"),
                    "temp_c": b.get("temp_c"),
                    "soc": b.get("soc"),
                    "charging": b.get("charging"),
                    "valid": b.get("valid"),
                    "cpu_load_permille": t.get("cpu_load_permille", 0),
                    "net_hb": t.get("net_hb"),
                    "connected": bs.get("connected"),
                    "mtu": bs.get("mtu"),
                }
                rows.append(row)
                if csv_writer:
                    csv_writer.writerow(row)
                    csv_file.flush()
                if args.json_lines:
                    print(json.dumps(st, sort_keys=True), flush=True)
                else:
                    if clear:
                        print("\033[2J\033[H", end="")
                    print_status_line(st)
                if deadline and time.time() >= deadline:
                    break
                time.sleep(max(0.0, args.interval))
    except KeyboardInterrupt:
        pass
    finally:
        if csv_file:
            csv_file.close()
    if args.csv:
        print(f"wrote {len(rows)} samples to {args.csv}", flush=True)
    return 0


def rpc_dispatch(sh: PendantShell, op: str, args: dict):
    if op == "status":
        return read_status(sh)
    if op == "battery":
        t = sh.cmd("battery", wait=3)
        return parse_battery(t) or {"raw": t}
    if op == "telemetry":
        t = sh.cmd("telemetry", wait=3)
        return parse_telemetry(t) or {"raw": t}
    if op == "blestatus":
        t = sh.cmd("blestatus", wait=3)
        return parse_blestatus(t) or {"raw": t}
    if op == "netstatus":
        t = sh.cmd("netstatus", wait=3)
        return parse_netstatus(t) or {"raw": t}
    if op == "led":
        if args:
            vals = [int(args[k]) for k in ("r", "g", "b")]
            if any(v < 0 or v > 255 for v in vals):
                raise ValueError("led levels must be 0..255")
            text = sh.cmd("led %d %d %d" % tuple(vals), wait=3)
        else:
            text = sh.cmd("led", wait=3)
        return parse_led(text) or {"raw": text}
    raise ValueError(f"unsupported op: {op}")


def cmd_rpc(args):
    port = find_port(args.port)
    with PendantShell(port) as sh:
        for raw in sys.stdin:
            line = raw.strip()
            if not line:
                continue
            rid = None
            try:
                req = json.loads(line)
                rid = req.get("id")
                op = req.get("op")
                req_args = req.get("args") or {}
                result = rpc_dispatch(sh, op, req_args)
                print(json.dumps({"id": rid, "ok": True, "result": result},
                                 sort_keys=True), flush=True)
            except Exception as exc:
                print(json.dumps({"id": rid, "ok": False,
                                  "error": f"{type(exc).__name__}: {exc}"},
                                 sort_keys=True), flush=True)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="command", required=True)

    p = sub.add_parser("status", help="one-shot device status as text or JSON")
    p.add_argument("--port", default=None)
    p.add_argument("--json", action="store_true")
    p.set_defaults(func=cmd_status)

    p = sub.add_parser("watch", help="live dashboard / CSV capture")
    p.add_argument("--port", default=None)
    p.add_argument("--seconds", type=float, default=0.0, help="0 = run until Ctrl-C")
    p.add_argument("--interval", type=float, default=2.0)
    p.add_argument("--csv", type=pathlib.Path, default=None)
    p.add_argument("--json-lines", action="store_true")
    p.set_defaults(func=cmd_watch)

    p = sub.add_parser("rpc", help="line-delimited JSON-RPC over stdin/stdout")
    p.add_argument("--port", default=None)
    p.set_defaults(func=cmd_rpc)

    args = ap.parse_args()
    try:
        return args.func(args)
    except (RuntimeError, OSError, ValueError) as exc:
        ap.exit(1, f"pendantctl: {exc}\n")


if __name__ == "__main__":
    raise SystemExit(main())
