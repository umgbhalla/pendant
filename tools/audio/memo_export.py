#!/usr/bin/env python3
"""Export a stored Pendant voice memo over USB to Ogg/WAV + Markdown transcript.

Pulls plaintext OPNDOP1 segments from the full Pendant app via `micsync [seq]`
(stock FlashPage/StorageBufferMsg protobuf envelopes over the USB CDC shell),
reassembles each envelope, extracts the Opus packets, writes:

  memo.ogg       Ogg Opus (Limitful's pure-Python writer)
  memo.wav       16 kHz mono PCM WAV (PyAV / local ffmpeg)
  memo.md        metadata + local transcript

Transcription runs locally with `whisper-cli` and a local GGML model (no
network); use `--no-transcribe` to skip.
"""
from __future__ import annotations

import argparse
import datetime
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import wave

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
sys.path.insert(0, str(ROOT / "tools/audio"))
sys.path.insert(0, str(ROOT / "vendor/limitful/src"))
from pendant_shell import ANSI, PendantShell  # noqa: E402
import decode as audio_decode  # noqa: E402
from limitful.ogg import write_ogg_opus  # noqa: E402

RATE = 16000
PAGE_RE = re.compile(r"^MICSYNC_PAGE\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)")
CHUNK_RE = re.compile(r"^MICSYNC_CHUNK\s+(\d+)\s+(\d+)\s+([0-9a-fA-F]+)")
SKIP_RE = re.compile(r"^MICSYNC_SKIP\s+(\d+)\s+(\d+)")
DONE_RE = re.compile(r"^MICSYNC_DONE\b(.*)")


def parse_kv(text: str) -> dict[str, str]:
    return dict(re.findall(r"([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)", text))


def pull_segments(port: str, seq: int | None) -> dict:
    """Run `micsync [seq]` and reassemble PendantAllMsg envelopes by seq."""
    pages: dict[int, dict] = {}
    order: list[int] = []
    skipped: list[tuple[int, int]] = []
    done: dict[str, str] = {}
    cmd = "micsync" if seq is None else f"micsync {seq}"
    with PendantShell(port) as sh:
        text = sh.cmd(cmd, wait=30)
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        m = PAGE_RE.match(line)
        if m:
            s, index, env_len, pkt_count = (int(x) for x in m.groups())
            pages[s] = {
                "seq": s, "index": index, "envelope_len": env_len,
                "packet_count": pkt_count, "buf": bytearray(env_len),
                "seen": bytearray(env_len), "bytes": 0,
            }
            order.append(s)
            continue
        m = CHUNK_RE.match(line)
        if m:
            s, off = int(m.group(1)), int(m.group(2))
            data = bytes.fromhex(m.group(3))
            p = pages.get(s)
            if p is None:
                raise ValueError(f"chunk for page {s} before MICSYNC_PAGE")
            end = off + len(data)
            if end > p["envelope_len"]:
                raise ValueError(f"page {s}: chunk past envelope end")
            p["buf"][off:end] = data
            p["seen"][off:end] = b"\x01" * len(data)
            p["bytes"] += len(data)
            continue
        m = SKIP_RE.match(line)
        if m:
            skipped.append((int(m.group(1)), int(m.group(2))))
            continue
        m = DONE_RE.match(line)
        if m:
            done = parse_kv(m.group(1))
            continue
        if line.startswith(("MICSYNC_BEGIN", "MICSYNC_ERROR")):
            continue
        if "uart:~$" in line or line.startswith(("uart:", "MICS")):
            continue
    for s in order:
        p = pages[s]
        if p["bytes"] != p["envelope_len"] or sum(p["seen"]) != p["envelope_len"]:
            missing = p["envelope_len"] - sum(p["seen"])
            raise ValueError(f"page {s}: incomplete envelope ({missing} bytes missing)")
        p["data"] = bytes(p["buf"])
        del p["buf"], p["seen"]
    if not order and seq is not None and not skipped:
        raise ValueError(f"no page received for seq {seq} (micsync done={done})")
    return {"pages": [pages[s] for s in order], "skipped": skipped,
            "done": done, "raw_cmd": cmd}


def extract_packets(env: bytes) -> list[bytes]:
    """Unwrap PendantAllMsg.storage_buffer(2).flash_page(6) -> Opus packets."""
    found_pages = []
    for n, wire, value in audio_decode.fields(env):
        if n == 2 and wire == 2:
            for n2, w2, v2 in audio_decode.fields(value):
                if n2 == 6 and w2 == 2:
                    found_pages.append(v2)
    if not found_pages:
        raise ValueError("no storage_buffer.flash_page in PendantAllMsg")
    packets = []
    for fp in found_pages:
        packets.extend(audio_decode.flash_packets(fp))
    return packets


def wav_from_packets(packets: list[bytes], output: pathlib.Path) -> str:
    backend = audio_decode.write_wav(packets, output)
    return backend


def condition_audio(wav_path: pathlib.Path, flt: str) -> pathlib.Path | None:
    """Make a temporary denoised/normalized analysis WAV for local STT."""
    if not flt:
        return None
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return None
    fd, name = tempfile.mkstemp(prefix="pendant-stt-", suffix=".wav")
    os.close(fd)
    out = pathlib.Path(name)
    cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", str(wav_path),
           "-af", flt, str(out)]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if proc.returncode != 0:
        out.unlink(missing_ok=True)
        return None
    return out


def transcribe(wav_path: pathlib.Path, model: pathlib.Path, cli: str,
               language: str) -> str:
    cmd = [cli, "-m", str(model), "-f", str(wav_path), "-np", "-nt"]
    if language:
        cmd += ["-l", language]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True, timeout=600)
    if proc.returncode != 0:
        raise RuntimeError(f"whisper-cli failed ({proc.returncode}): "
                           f"{proc.stderr.strip()[-400:]}")
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip()]
    return "\n".join(lines).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("--seq", type=int, default=None,
                    help="export one stored segment instead of all")
    ap.add_argument("--out-dir", type=pathlib.Path, required=True)
    ap.add_argument("--no-transcribe", action="store_true")
    ap.add_argument("--model", type=pathlib.Path,
                    default=pathlib.Path.home() / ".whisper-models/ggml-base.bin")
    ap.add_argument("--whisper-cli", default="whisper-cli")
    ap.add_argument("--language", default="en")
    ap.add_argument("--stt-filter", default="highpass=f=100,afftdn=nr=10:nf=-30,volume=20dB",
                    help="FFmpeg filter for a temp analysis copy fed to local STT "
                         "(empty = raw WAV; source memo.wav is never modified)")
    ap.add_argument("--keep-pages", action="store_true",
                    help="also save reassembled PendantAllMsg envelopes")
    args = ap.parse_args()

    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            raise SystemExit("memo_export: no /dev/cu.usbmodem* port found")
        port = ports[0]
    if args.out_dir.exists():
        raise SystemExit(f"memo_export: output already exists: {args.out_dir}")
    if not args.no_transcribe:
        if not pathlib.Path(args.whisper_cli).exists() and not shutil.which(args.whisper_cli):
            raise SystemExit(f"memo_export: whisper-cli not found: {args.whisper_cli}")
        if not args.model.is_file():
            raise SystemExit(f"memo_export: local whisper model not found: {args.model}")

    pulled = pull_segments(port, args.seq)
    all_packets: list[bytes] = []
    page_summary = []
    for p in pulled["pages"]:
        pkts = extract_packets(p["data"])
        if len(pkts) != p["packet_count"]:
            raise ValueError(f"page {p['seq']}: extracted {len(pkts)} packets, "
                             f"header says {p['packet_count']}")
        all_packets.extend(pkts)
        page_summary.append({"seq": p["seq"], "packets": len(pkts),
                             "envelope_len": p["envelope_len"]})
    if not all_packets:
        raise SystemExit(f"memo_export: no plaintext audio packets "
                         f"(skipped encrypted: {pulled['skipped']})")

    args.out_dir.mkdir(parents=True)
    if args.keep_pages:
        pdir = args.out_dir / "pages"
        pdir.mkdir()
        for p in pulled["pages"]:
            (pdir / f"page-{p['seq']:04d}.pb").write_bytes(p["data"])

    ogg_path = args.out_dir / "memo.ogg"
    with ogg_path.open("wb") as f:
        write_ogg_opus(f, all_packets)
    wav_path = args.out_dir / "memo.wav"
    backend = wav_from_packets(all_packets, wav_path)
    with wave.open(str(wav_path), "rb") as wav:
        samples = wav.getnframes()
    duration = samples / RATE

    transcript = ""
    stt_note = "skipped (--no-transcribe)"
    if not args.no_transcribe:
        t0 = time.time()
        stt_input = condition_audio(wav_path, args.stt_filter)
        try:
            transcript = transcribe(stt_input or wav_path, args.model,
                                    args.whisper_cli, args.language)
        finally:
            if stt_input is not None:
                stt_input.unlink(missing_ok=True)
        filt_note = f", filter={args.stt_filter}" if stt_input else ""
        stt_note = (f"{args.whisper_cli} ({args.model.name}, local, "
                    f"{time.time() - t0:.1f}s{filt_note})")
    md = [
        "# Pendant voice memo",
        "",
        f"- Exported: {datetime.datetime.now().isoformat(timespec='seconds')}",
        f"- Source: `{port}` via `{pulled['raw_cmd']}`",
        f"- Segments: {len(pulled['pages'])} page(s), "
        f"{len(all_packets)} Opus packets, {duration:.3f} s @ {RATE} Hz mono",
        f"- Encrypted records skipped: {len(pulled['skipped'])} "
        f"({', '.join(f'seq={s} kind={k}' for s, k in pulled['skipped']) or 'none'})",
        f"- Audio: `memo.ogg`, `memo.wav` (WAV backend: {backend})",
        f"- Transcript engine: {stt_note}",
        "",
        "## Transcript",
        "",
        transcript if transcript else "_(empty / no speech detected)_",
        "",
    ]
    (args.out_dir / "memo.md").write_text("\n".join(md))
    print(f"MEMO_EXPORT_OK pages={len(pulled['pages'])} packets={len(all_packets)} "
          f"samples={samples} duration_s={duration:.3f} skipped={len(pulled['skipped'])} "
          f"out={args.out_dir}")
    print(f"TRANSCRIPT_CHARS {len(transcript)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
