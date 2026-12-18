#!/usr/bin/env python3
"""Live USB microphone bridge for the full Pendant app.

Streams live PDM audio from `micstream <ms>` (stock RealTimeAudioData protobuf
over the USB CDC shell), decodes the Opus frames to 16 kHz mono PCM with PyAV,
and feeds a sink:

  null       decode + statistics only (test)
  udp        raw s16le mono 16 kHz datagrams (20 ms / 640 B default) to host:port
             (use with ffmpeg/other tools as a software virtual-mic source)
  fifo       raw s16le mono 16 kHz bytes to an existing named pipe
  coreaudio  play through FFmpeg's AudioToolbox output (device index)

Also supports `--record memo.wav` to save the decoded stream. `--seconds` loops
`micstream` chunks (max 2000 ms each) until the target duration is reached.
"""
from __future__ import annotations

import argparse
import pathlib
import re
import socket
import subprocess
import sys
import time
import wave

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
sys.path.insert(0, str(ROOT / "tools/audio"))
from pendant_shell import ANSI, PendantShell  # noqa: E402
import decode as audio_decode  # noqa: E402

RATE = 16000
PKT_RE = re.compile(r"^MICSTREAM_PKT\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+([0-9a-fA-F]+)\s*$")
DONE_RE = re.compile(r"^MICSTREAM_DONE\b")
BEGIN_RE = re.compile(r"^MICSTREAM_BEGIN\b")


def extract_opus(msg: bytes) -> bytes:
    """PendantAllMsg.real_time_audio_data(9).opus_packet(4)."""
    for number, wire, value in audio_decode.fields(msg):
        if number == 9:
            if wire != 2:
                raise ValueError("real_time_audio_data is not bytes")
            for n2, w2, v2 in audio_decode.fields(value):
                if n2 == 4:
                    if w2 != 2:
                        raise ValueError("opus_packet is not bytes")
                    return v2
    raise ValueError("no opus_packet in RealTimeAudioData")


class OpusStreamDecoder:
    def __init__(self):
        import av
        self.av = av
        self.decoder = av.CodecContext.create("opus", "r")
        self.decoder.layout = "mono"
        self.decoder.open()
        self.resampler = av.AudioResampler(format="s16", layout="mono", rate=RATE)
        self.pending = bytearray()

    @staticmethod
    def _pcm(frame) -> bytes:
        return bytes(frame.planes[0])[: frame.samples * 2]

    def decode(self, packet: bytes) -> bytes:
        out = bytearray()
        for frame in self.decoder.decode(self.av.Packet(packet)):
            for res in self.resampler.resample(frame):
                out += self._pcm(res)
        return bytes(out)

    def flush(self) -> bytes:
        out = bytearray()
        for frame in self.decoder.decode(None):
            for res in self.resampler.resample(frame):
                out += self._pcm(res)
        for res in self.resampler.resample(None):
            out += self._pcm(res)
        return bytes(out)


class Sink:
    def __init__(self, args, wav_out=None):
        self.mode = args.sink
        self.bytes = 0
        self.packets = 0
        self.datagrams = 0
        self.udp = None
        self.fifo = None
        self.proc = None
        self.wav = wav_out
        if self.mode == "udp":
            self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.addr = (args.udp_host, args.udp_port)
        elif self.mode == "fifo":
            if not args.fifo:
                raise ValueError("--sink fifo requires --fifo PATH")
            self.fifo = open(args.fifo, "wb", buffering=0)
        elif self.mode == "coreaudio":
            if args.coreaudio_device is None:
                raise ValueError("--sink coreaudio requires --coreaudio-device INDEX")
            cmd = [
                args.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin",
                "-f", "s16le", "-ar", str(RATE), "-ac", "1", "-i", "pipe:0",
                "-f", "audiotoolbox", "-audio_device_index", str(args.coreaudio_device), "-",
            ]
            self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE)

    def write(self, pcm: bytes):
        if not pcm:
            return
        if self.wav is not None:
            self.wav.writeframesraw(pcm)
        self.bytes += len(pcm)
        if self.mode == "udp":
            step = 640  # 20 ms s16le mono @ 16 kHz
            for off in range(0, len(pcm), step):
                self.udp.sendto(pcm[off:off + step], self.addr)
                self.datagrams += 1
        elif self.mode == "fifo":
            self.fifo.write(pcm)
        elif self.mode == "coreaudio":
            self.proc.stdin.write(pcm)
            self.proc.stdin.flush()

    def close(self):
        if self.mode == "coreaudio" and self.proc is not None:
            try:
                self.proc.stdin.close()
                self.proc.wait(timeout=10)
            except Exception:
                self.proc.kill()
        if self.udp is not None:
            self.udp.close()
        if self.fifo is not None:
            self.fifo.close()


def list_coreaudio_devices(ffmpeg: str):
    cmd = [ffmpeg, "-hide_banner", "-f", "lavfi", "-i", "anullsrc", "-t", "0.01",
           "-f", "audiotoolbox", "-list_devices", "true", "-"]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    return proc.stderr + proc.stdout


def stream_chunk(sh: PendantShell, chunk_ms: int, decoder: OpusStreamDecoder, sink: Sink,
                 pkt_counter: list[int], total_start: float):
    sh.drain(0.03)
    sh.ser.write(f"micstream {chunk_ms}\r\n".encode())
    sh.ser.flush()
    buf = b""
    done = False
    deadline = time.time() + chunk_ms / 1000.0 + 6.0
    while time.time() < deadline and not done:
        chunk = sh.ser.read(65536)
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            text = ANSI.sub("", line.decode("utf-8", "replace")).replace("\r", "").strip()
            m = PKT_RE.match(text)
            if m:
                idx, plen, ts_ms, samples, hexstr = m.groups()
                raw = bytes.fromhex(hexstr)
                if len(raw) != int(plen):
                    raise ValueError(f"packet {idx}: length {len(raw)} != {plen}")
                opus = extract_opus(raw)
                pcm = decoder.decode(opus)
                sink.write(pcm)
                sink.packets += 1
                pkt_counter[0] += 1
                if pkt_counter[0] == 1 or pkt_counter[0] % 25 == 0:
                    elapsed = time.time() - total_start
                    print(f"live pkt={pkt_counter[0]} idx={idx} ts_ms={ts_ms} "
                          f"opus={len(opus)}B pcm={len(pcm)}B elapsed={elapsed:.2f}s",
                          flush=True)
            elif BEGIN_RE.match(text) or DONE_RE.match(text):
                if DONE_RE.match(text):
                    done = True
                print(text, flush=True)
            elif text.startswith("MICS") or text.startswith("uart:~$") or not text:
                if "uart:~$" in text and done:
                    return
                if text:
                    print(text, flush=True)
    if not done:
        raise TimeoutError("micstream chunk did not emit MICSTREAM_DONE")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("--seconds", type=float, default=2.0,
                    help="total live capture duration (default 2.0)")
    ap.add_argument("--chunk-ms", type=int, default=2000,
                    help="per-micstream chunk, 20..2000 step 20 (default 2000)")
    ap.add_argument("--sink", choices=["null", "udp", "fifo", "coreaudio"], default="null")
    ap.add_argument("--udp-host", default="127.0.0.1")
    ap.add_argument("--udp-port", type=int, default=47800)
    ap.add_argument("--fifo", type=pathlib.Path, default=None)
    ap.add_argument("--coreaudio-device", type=int, default=None)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--record", type=pathlib.Path, default=None)
    ap.add_argument("--list-devices", action="store_true")
    args = ap.parse_args()

    if args.list_devices:
        print(list_coreaudio_devices(args.ffmpeg))
        return 0
    if not 20 <= args.chunk_ms <= 2000 or args.chunk_ms % 20:
        ap.error("--chunk-ms must be 20..2000 step 20")
    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            ap.error("no /dev/cu.usbmodem* port found")
        port = ports[0]

    wav_out = None
    if args.record:
        args.record.parent.mkdir(parents=True, exist_ok=True)
        wav_out = wave.open(str(args.record), "wb")
        wav_out.setparams((1, 2, RATE, 0, "NONE", "not compressed"))

    decoder = OpusStreamDecoder()
    sink = Sink(args, wav_out)
    counter = [0]
    start = time.time()
    try:
        with PendantShell(port) as sh:
            remaining_ms = max(20, int(round(args.seconds * 1000.0)))
            while remaining_ms > 0:
                chunk_ms = min(args.chunk_ms, remaining_ms)
                stream_chunk(sh, chunk_ms, decoder, sink, counter, start)
                remaining_ms -= chunk_ms
        tail = decoder.flush()
        sink.write(tail)
    finally:
        sink.close()
        if wav_out is not None:
            wav_out.close()

    samples = sink.bytes // 2
    duration = samples / RATE
    print(f"MICSTREAM_HOST_OK packets={sink.packets} samples={samples} "
          f"duration_s={duration:.3f} bytes={sink.bytes} sink={args.sink} "
          f"datagrams={sink.datagrams}", flush=True)
    if args.record:
        print(f"recorded {args.record} ({duration:.3f} s, {RATE} Hz mono PCM)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
