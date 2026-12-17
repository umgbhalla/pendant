#!/usr/bin/env python3
"""Decode local Limitless Pendant FlashPages to a 16 kHz mono PCM WAV."""

import argparse
from contextlib import closing
from itertools import chain
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import wave

# Reuse Limitful's pure-Python Ogg writer even outside the project virtualenv.
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "vendor/limitful/src"))
from limitful.ogg import packet_samples, write_ogg_opus


RATE = 16000


def varint(data, pos):
    value = 0
    for shift in range(0, 70, 7):
        if pos == len(data):
            raise ValueError("truncated protobuf varint")
        byte = data[pos]
        pos += 1
        if shift == 63 and byte > 1:
            raise ValueError("protobuf varint exceeds 64 bits")
        value |= (byte & 127) << shift
        if byte < 128:
            return value, pos


def fields(data):
    """Read protobuf fields without scanning for tags inside opaque bytes."""
    pos = 0
    while pos < len(data):
        tag, pos = varint(data, pos)
        number, wire = tag >> 3, tag & 7
        if not 1 <= number < 2**29:
            raise ValueError("invalid protobuf field number")
        if wire == 0:
            value, pos = varint(data, pos)
        else:
            if wire == 2:
                size, pos = varint(data, pos)
            elif wire == 1:
                size = 8
            elif wire == 5:
                size = 4
            else:
                raise ValueError(f"unsupported protobuf wire type {wire}")
            end = pos + size
            if end > len(data):
                raise ValueError(f"truncated protobuf field {number}")
            value, pos = data[pos:end], end
        yield number, wire, value


def messages(data, field_number):
    for number, wire, value in fields(data):
        if number == field_number:
            if wire != 2:
                raise ValueError(f"expected bytes in protobuf field {number}")
            yield value


def flash_packets(page):
    for chunk in messages(page, 3):
        for audio in messages(chunk, 2):
            packet = manual = b""
            for number, wire, value in fields(audio):
                if number in (4, 5, 13) and wire != 2:
                    raise ValueError(f"expected bytes in audio field {number}")
                if number == 13:
                    raise ValueError("encrypted audio in PendantAudioData field 13")
                if number == 4:
                    packet = value
                if number == 5:
                    manual = value
            packet = packet or manual
            if packet:
                if packet[0] & 4 or packet_samples(packet) != 960:
                    raise ValueError("expected a mono Opus packet with 20 ms of audio")
                yield packet


def input_pages(path, pendant_message):
    if not path.is_file():
        raise ValueError("expected a regular input file")
    with path.open("rb") as stream:
        is_database = stream.read(16) == b"SQLite format 3\x00"
        if not is_database:
            stream.seek(0)
            data = stream.read()
    if is_database:
        if pendant_message:
            raise ValueError("--pendant-message applies to protobuf files only")
        uri = path.resolve().as_uri() + "?mode=ro"
        with closing(sqlite3.connect(uri, uri=True)) as db:
            for page_id, raw in db.execute("SELECT id, raw FROM pages ORDER BY id"):
                yield f"page row {page_id}", raw
    elif pendant_message:
        for index, buffer in enumerate(messages(data, 2), start=1):
            for number, wire, value in fields(buffer):
                if number == 7 and wire == 0 and value:
                    raise ValueError(f"storage buffer {index} reported a flash page error")
                if number == 6:
                    if wire != 2:
                        raise ValueError(f"expected FlashPage bytes in storage buffer {index}")
                    yield f"storage buffer {index}", value
    else:
        yield "FlashPage", data


def input_packets(paths, pendant_message):
    for path in paths:
        try:
            for label, page in input_pages(path, pendant_message):
                try:
                    yield from flash_packets(page)
                except ValueError as error:
                    raise ValueError(f"{label}: {error}") from error
        except (OSError, ValueError, sqlite3.Error) as error:
            raise ValueError(f"{path}: {error}") from error


def write_pyav(av, decoder, packets, output):
    resampler = av.AudioResampler(format="s16", layout="mono", rate=RATE)
    with wave.open(str(output), "wb") as wav:
        wav.setparams((1, 2, RATE, 0, "NONE", "not compressed"))

        def write_frames(frames):
            for frame in frames:
                # The plane buffer can include alignment padding after the samples.
                wav.writeframesraw(bytes(frame.planes[0])[: frame.samples * 2])

        try:
            for index, packet in enumerate(packets, start=1):
                for frame in decoder.decode(av.Packet(packet)):
                    write_frames(resampler.resample(frame))
            for frame in decoder.decode(None):
                write_frames(resampler.resample(frame))
            write_frames(resampler.resample(None))
        except av.FFmpegError as error:
            raise ValueError(f"Opus decode failed near packet {index}: {error}") from error


def write_ffmpeg(ffmpeg, packets, output):
    with tempfile.TemporaryFile() as ogg:
        write_ogg_opus(ogg, packets)
        ogg.seek(0)
        subprocess.run(
            [ffmpeg, "-hide_banner", "-loglevel", "error", "-xerror", "-nostdin",
             "-protocol_whitelist", "pipe", "-f", "ogg", "-i", "pipe:0",
             "-ac", "1", "-ar", str(RATE), "-c:a", "pcm_s16le", "-f", "wav", str(output)],
            stdin=ogg, stdout=subprocess.DEVNULL, check=True,
        )


def write_wav(packets, output):
    try:
        import av
    except ImportError:
        pass
    else:
        try:
            decoder = av.CodecContext.create("opus", "r")
            decoder.layout = "mono"
            decoder.open()
        except (av.FFmpegError, ValueError):
            pass
        else:
            write_pyav(av, decoder, packets, output)
            return "PyAV"

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise ValueError("no Opus decoder available; use the project .venv with PyAV or local FFmpeg")
    write_ffmpeg(ffmpeg, packets, output)
    return "FFmpeg"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", nargs="+", type=Path, help="raw FlashPages or Limitful pendant.db")
    parser.add_argument("-o", "--output", type=Path, required=True, help="new WAV file")
    parser.add_argument("--pendant-message", action="store_true",
                        help="read one reassembled PendantAllMsg per input file")
    args = parser.parse_args()

    try:
        if args.output.exists() or args.output.is_symlink():
            raise ValueError(f"output already exists: {args.output}")
        packets = input_packets(args.inputs, args.pendant_message)
        with closing(packets):
            first = next(packets, None)
            if first is None:
                raise ValueError("no plaintext Opus packets found")
            with tempfile.TemporaryDirectory(dir=args.output.parent) as work_dir:
                wav_path = Path(work_dir) / "audio.wav"
                backend = write_wav(chain((first,), packets), wav_path)
                with wave.open(str(wav_path), "rb") as wav:
                    samples = wav.getnframes()
                    if not samples:
                        raise ValueError("decoder produced no PCM samples")
                # Publish the complete WAV in one step without overwriting a file.
                args.output.hardlink_to(wav_path)
    except (OSError, ValueError, wave.Error, subprocess.CalledProcessError) as error:
        parser.exit(1, f"decode: {error}\n")

    print(f"{args.output} ({samples / RATE:.3f} s, {RATE} Hz mono PCM, {backend})")


if __name__ == "__main__":
    main()
