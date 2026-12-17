#!/usr/bin/env python3
"""reinject_daemon.py — Stage 2 "always-on" for the owner's Pendant (nRF5340).

A reboot or re-plug wipes our RAM-resident runtime (it is never written to flash).
This host-side daemon watches for the device to enumerate and re-runs the loader to
re-establish the resident thread + RPC mailbox, so from the owner's seat the device
behaves as permanently ours whenever it is connected.

Pure host-side orchestration of tools/usb/payload/loader.py. It writes nothing to the
device itself beyond what that loader already does (RAM only: scratch SRAM +
vector/MPU regs; NVMC/UICR/NAND are refused by the loader). A device reboot fully
restores stock. Owner's own device (see CLAUDE.md).

Usage:
  reinject_daemon.py --dry-run          # print what it would do, touch nothing
  reinject_daemon.py --once             # inject once if the device is present, then exit
  reinject_daemon.py --watch            # poll for the device; (re)inject on each new appearance
  reinject_daemon.py --watch --rpc      # also start the RPC mailbox thread

Idempotent: before injecting it reads our marker word; if the runtime is already live
it skips. Safe default is --dry-run.
"""
import argparse, subprocess, sys, time, os

HERE = os.path.dirname(os.path.abspath(__file__))
LOADER = os.path.join(HERE, "payload", "loader.py")
PYTHON = sys.executable
VID_PID = ("2fe3", "0110")          # ZEPHYR Pendant CDC-ACM
HEARTBEAT_ADDR = "0x20068410"       # 'ours' thread heartbeat (resident-thread-proof.md)

def find_port():
    """Return the device's serial path if present, else None (pyserial)."""
    try:
        from serial.tools import list_ports
    except Exception:
        return None
    for p in list_ports.comports():
        vid = f"{p.vid:04x}" if p.vid is not None else ""
        pid = f"{p.pid:04x}" if p.pid is not None else ""
        if (vid, pid) == VID_PID or "ZEPHYR Pendant" in (p.description or ""):
            return p.device
    # macOS fallback: the cu.usbmodem node
    import glob
    hits = glob.glob("/dev/cu.usbmodem*")
    return hits[0] if hits else None

def runtime_live(port):
    """True if our resident runtime already appears present (heartbeat advancing)."""
    try:
        a = read_word(port, HEARTBEAT_ADDR)
        time.sleep(1.2)
        b = read_word(port, HEARTBEAT_ADDR)
        return a is not None and b is not None and b != a and a != 0xFFFFFFFF
    except Exception:
        return False

def read_word(port, addr):
    """One devmem read via the loader's shell helper, best-effort."""
    try:
        import serial
    except Exception:
        return None
    try:
        with serial.Serial(port, 115200, timeout=0.6) as s:
            s.write(f"devmem {addr}\r\n".encode()); s.flush(); time.sleep(0.2)
            out = s.read(512).decode(errors="replace")
        for tok in out.split():
            if tok.startswith("0x") and len(tok) >= 6:
                try: return int(tok, 16)
                except ValueError: pass
    except Exception:
        return None
    return None

def inject(port, rpc, dry):
    cmd = [PYTHON, LOADER, ("spawn-rpc" if rpc else "spawn")]
    if not dry:
        cmd += ["--execute", "--i-mean-it"]
    print(f"[reinject] {'(dry-run) ' if dry else ''}port={port} -> {' '.join(cmd)}", flush=True)
    if dry:
        return 0
    return subprocess.call(cmd, cwd=HERE)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true", help="print only, touch nothing (default)")
    ap.add_argument("--once", action="store_true", help="inject once if present, then exit")
    ap.add_argument("--watch", action="store_true", help="poll and (re)inject on each new appearance")
    ap.add_argument("--rpc", action="store_true", help="also start the RPC mailbox thread")
    ap.add_argument("--interval", type=float, default=2.0, help="poll seconds in --watch")
    a = ap.parse_args()
    dry = a.dry_run or not (a.once or a.watch)
    if dry and not a.dry_run:
        print("[reinject] no mode given; defaulting to --dry-run. Use --once or --watch to act.", flush=True)

    if a.once or (dry and not a.watch):
        port = find_port()
        if not port:
            print("[reinject] device not found.", flush=True); return 1
        if not dry and runtime_live(port):
            print("[reinject] runtime already live (heartbeat advancing); skipping.", flush=True); return 0
        return inject(port, a.rpc, dry)

    # --watch
    seen = None
    print(f"[reinject] watching for {VID_PID} every {a.interval}s (ctrl-c to stop)", flush=True)
    while True:
        port = find_port()
        if port and port != seen:
            print(f"[reinject] device appeared at {port}", flush=True)
            time.sleep(1.5)  # let the shell come up
            if runtime_live(port):
                print("[reinject] runtime already live; skipping.", flush=True)
            else:
                inject(port, a.rpc, False)
            seen = port
        elif not port and seen:
            print("[reinject] device gone.", flush=True)
            seen = None
        time.sleep(a.interval)

if __name__ == "__main__":
    sys.exit(main())
