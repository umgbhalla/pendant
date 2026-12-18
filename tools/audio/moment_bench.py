#!/usr/bin/env python3
"""Continuous clean moment-profile capture bench over USB shell.

Starts a real native PDM->Opus->HPKE sealed capture session, drains serial
continuously, periodically emits durable star markers (`fsm tap`) and polls
`state`, then finalizes and writes a summary. No firmware changes/hardware
flashing are performed. Intended for >=60 min P0 capture bench runs.
"""
from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
from pendant_shell import PendantShell, ANSI  # noqa: E402

SEALED_RE = re.compile(r"MOMENT_AUDIO: sealed seq=(\d+)")
MARK_RE = re.compile(r"MOMENT_MARK: marker_seq=(\d+)")
ERR_RE = re.compile(r"(failed|ERROR|FAULT|fault=1)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("--seconds", type=float, default=3600.0)
    ap.add_argument("--star-every", type=float, default=60.0)
    ap.add_argument("--state-every", type=float, default=300.0)
    ap.add_argument("--log", type=pathlib.Path, required=True)
    args = ap.parse_args()
    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            ap.error("no /dev/cu.usbmodem* port found")
        port = ports[0]
    args.log.parent.mkdir(parents=True, exist_ok=True)
    logf = args.log.open("w", buffering=1)
    summary = {
        "port": port, "requested_seconds": args.seconds,
        "started": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "sealed_log_lines": 0, "marker_log_lines": 0, "error_lines": 0,
        "stars_sent": 0, "states": [], "errors": [],
    }
    line_buf = b""

    def write_log_line(text: str):
        logf.write(text + "\n")

    def track_text(text: str):
        for raw_line in text.splitlines():
            line = ANSI.sub("", raw_line).strip()
            if not line or line.startswith("uart:~$"):
                continue
            write_log_line("DEV " + line)

    def consume_chunk(chunk: bytes):
        nonlocal line_buf
        line_buf += chunk
        while b"\n" in line_buf:
            line, line_buf = line_buf.split(b"\n", 1)
            text = ANSI.sub("", line.decode("utf-8", "replace")).replace("\r", "").strip()
            if not text or text.startswith("uart:~$"):
                continue
            write_log_line("DEV " + text)
            if SEALED_RE.search(text):
                summary["sealed_log_lines"] += 1
            if MARK_RE.search(text):
                summary["marker_log_lines"] += 1
            if ERR_RE.search(text) and "dropped=0" not in text:
                # Track suspicious error text (final state checked separately).
                if len(summary["errors"]) < 50:
                    summary["errors"].append(text)

    def drain_serial(seconds: float):
        end = time.time() + seconds
        while time.time() < end:
            chunk = sh.ser.read(65536)
            if chunk:
                consume_chunk(chunk)
            else:
                time.sleep(0.05)

    with PendantShell(port) as sh:
        # Ensure a clean idle baseline before starting the session.
        baseline = sh.cmd("state", wait=5)
        track_text(baseline)
        summary["baseline_state"] = baseline.splitlines()[-1] if baseline else ""
        write_log_line("BENCH baseline " + summary["baseline_state"])
        if "audio_busy=0" not in baseline:
            raise SystemExit("device audio session already busy; aborting")
        if "fault=0" not in baseline:
            raise SystemExit("device FSM fault active; recover/reboot first")

        out = sh.cmd("fsm tap", wait=8)
        track_text(out)
        summary["start_command"] = out.splitlines()[-1] if out else ""
        write_log_line(f"BENCH start {summary['start_command']}")

        t0 = time.time()
        end = t0 + args.seconds
        next_star = t0 + args.star_every
        next_state = t0 + args.state_every
        sh.ser.timeout = 0.05

        while time.time() < end:
            chunk = sh.ser.read(65536)
            if chunk:
                consume_chunk(chunk)
            now = time.time()
            if now >= next_star and now < end - 5.0:
                out = sh.cmd("fsm tap", wait=6)
                track_text(out)
                summary["stars_sent"] += 1
                write_log_line(
                    f"BENCH star {summary['stars_sent']} at {now - t0:.1f}s "
                    f"{(out.splitlines()[-1] if out else '')}")
                next_star += args.star_every
            if now >= next_state:
                out = sh.cmd("state", wait=6)
                track_text(out)
                st = out.splitlines()[-1] if out else ""
                elapsed = now - t0
                summary["states"].append({"t": round(elapsed, 1), "state": st})
                write_log_line(f"BENCH state t={elapsed:.1f}s {st}")
                next_state += args.state_every

        # Finalize the last in-flight segment, then collect final state/markers.
        out = sh.cmd("fsm hold", wait=8)
        track_text(out)
        write_log_line(f"BENCH hold {(out.splitlines()[-1] if out else '')}")
        drain_serial(5.0)
        final_state = sh.cmd("state", wait=8)
        track_text(final_state)
        final_line = final_state.splitlines()[-1] if final_state else ""
        summary["final_state"] = final_line
        write_log_line("BENCH final " + final_line)
        marks = sh.cmd("marks list", wait=12)
        track_text(marks)
        counts = [ln for ln in marks.splitlines() if "MARKS_COUNT" in ln]
        summary["marks_count_line"] = counts[-1] if counts else ""
        sealed = sh.cmd("sealed list", wait=12)
        track_text(sealed)
        summary["sealed_list_tail"] = "\n".join(sealed.splitlines()[-8:])
        sh.cmd("led off", wait=4)

    summary["finished"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    summary["elapsed_s"] = round(time.time() - t0, 2)
    write_log_line("BENCH_SUMMARY " + json.dumps(summary, sort_keys=True))
    logf.close()
    print("BENCH_SUMMARY " + json.dumps(summary, sort_keys=True), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
