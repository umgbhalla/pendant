#!/usr/bin/env python3
"""Read a sealed moment-profile segment over USB, HPKE-open it on the host,
validate OPNDOP1, and optionally decode to OGG/WAV.

The device never downloads plaintext: `sealed read <seq>` streams the OPNDES1
container (128 B header + 65 B P-256 enc + ciphertext + 16 B GCM tag) in hex
chunks. Host opens RFC 9180 base mode (DHKEM P-256/HKDF-SHA256, HKDF-SHA256,
AES-256-GCM) with the local owner private key.
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import pathlib
import struct
import sys
import wave

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/usb"))
sys.path.insert(0, str(ROOT / "tools/audio"))
sys.path.insert(0, str(ROOT / "vendor/limitful/src"))

from pendant_shell import PendantShell  # noqa: E402
import decode as audio_decode  # noqa: E402
from limitful.ogg import write_ogg_opus  # noqa: E402

RATE = 16000
ES_HEADER_BYTES = 128
ES_ENCAP_BYTES = 65
ES_TAG_BYTES = 16
ES_DOMAIN = b"OpenPendant encrypted segment v1\x00"
KEM_SUITE = b"KEM\x00\x10"
HPKE_SUITE = b"HPKE\x00\x10\x00\x01\x00\x02"


def hkdf_extract(salt: bytes, suite: bytes, label: bytes, ikm: bytes) -> bytes:
    return hmac.new(salt, b"HPKE-v1" + suite + label + ikm, hashlib.sha256).digest()


def hkdf_expand(prk: bytes, suite: bytes, label: bytes, info: bytes, length: int) -> bytes:
    out = b""
    t = b""
    counter = 1
    while len(out) < length:
        t = hmac.new(prk, t + struct.pack(">H", length) + b"HPKE-v1" + suite +
                     label + info + bytes([counter]), hashlib.sha256).digest()
        out += t
        counter += 1
    return out[:length]


def hpke_open(container: bytes, private_key) -> tuple[bytes, bytes, dict]:
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM

    if len(container) < ES_HEADER_BYTES + ES_ENCAP_BYTES + ES_TAG_BYTES:
        raise ValueError("container too short")
    header = container[:ES_HEADER_BYTES]
    if header[:8] != b"OPNDES1\x00":
        raise ValueError("bad OPNDES1 magic")
    version, hdr_len, kem, kdf, aead, reserved = struct.unpack(">HHHHHH", header[8:20])
    if (version, hdr_len, kem, kdf, aead, reserved) != (1, 128, 16, 1, 2, 0):
        raise ValueError("unexpected OPNDES1 header fields")
    if header[116:128] != b"\x00" * 12:
        raise ValueError("nonzero reserved header bytes")
    kfp = header[20:52]
    device_id = header[52:68]
    volume_id = header[68:84]
    generation = struct.unpack(">Q", header[84:92])[0]
    recording_id = header[92:108]
    segment_seq = struct.unpack(">I", header[108:112])[0]
    plaintext_len = struct.unpack(">I", header[112:116])[0]
    expected_len = ES_HEADER_BYTES + ES_ENCAP_BYTES + plaintext_len + ES_TAG_BYTES
    if len(container) < expected_len:
        raise ValueError(f"short container {len(container)} < {expected_len}")
    if any(container[expected_len:]):
        raise ValueError("nonzero trailing padding")

    pub = private_key.public_key().public_bytes(
        serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    if hashlib.sha256(pub).digest() != kfp:
        raise ValueError("header key fingerprint does not match host key")
    if len(pub) != 65 or pub[0] != 0x04:
        raise ValueError("bad local P-256 public key encoding")

    enc = container[ES_HEADER_BYTES:ES_HEADER_BYTES + ES_ENCAP_BYTES]
    if enc[0] != 0x04:
        raise ValueError("bad HPKE encap point prefix")
    epk = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), enc)
    dh = private_key.exchange(ec.ECDH(), epk)
    eae_prk = hkdf_extract(b"", KEM_SUITE, b"eae_prk", dh)
    kem_context = enc + pub
    shared = hkdf_expand(eae_prk, KEM_SUITE, b"shared_secret", kem_context, 32)

    info = ES_DOMAIN + header
    psk_id_hash = hkdf_extract(b"", HPKE_SUITE, b"psk_id_hash", b"")
    info_hash = hkdf_extract(b"", HPKE_SUITE, b"info_hash", info)
    ctx = b"\x00" + psk_id_hash + info_hash
    secret = hkdf_extract(shared, HPKE_SUITE, b"secret", b"")
    key = hkdf_expand(secret, HPKE_SUITE, b"key", ctx, 32)
    nonce = hkdf_expand(secret, HPKE_SUITE, b"base_nonce", ctx, 12)
    ct = container[ES_HEADER_BYTES + ES_ENCAP_BYTES:expected_len]
    plaintext = AESGCM(key).decrypt(nonce, ct, None)

    meta = {
        "container_len": expected_len,
        "stored_len": len(container),
        "plaintext_bytes": plaintext_len,
        "device_id": device_id,
        "volume_id": volume_id,
        "recording_id": recording_id,
        "generation": generation,
        "segment_sequence": segment_seq,
        "key_fingerprint": kfp.hex(),
    }
    return plaintext, header, meta


def parse_opndop1(p: bytes) -> tuple[list[bytes], dict]:
    if len(p) < 80 or p[:8] != b"OPNDOP1\x00":
        raise ValueError("plaintext does not start with OPNDOP1")
    version, hdr_len = struct.unpack_from("<HH", p, 8)
    rate, = struct.unpack_from("<I", p, 12)
    channels, frame_samples = struct.unpack_from("<HH", p, 16)
    bitrate, complexity = struct.unpack_from("<II", p, 20)
    frames, packets, preskip, end_trim, payload_bytes, valid_samples, profile = \
        struct.unpack_from("<IIIIIII", p, 48)
    if (version, hdr_len, rate, channels, frame_samples) != (1, 80, RATE, 1, 320):
        raise ValueError("unexpected OPNDOP1 format header")
    if bitrate != 24000 or complexity not in range(1, 11):
        raise ValueError("unexpected Opus profile constants")
    if packets != frames + 1 or profile != 2 or len(p) != 80 + payload_bytes:
        raise ValueError("unexpected OPNDOP1 frame/packet counts")
    if payload_bytes != packets * 68 or frames == 0 or frames > 100:
        raise ValueError("invalid OPNDOP1 payload geometry")
    packets_out = []
    for i in range(packets):
        rec = p[80 + i * 68:80 + (i + 1) * 68]
        plen, flush, index = struct.unpack_from("<HHI", rec, 0)
        if plen != 60 or index != i or flush != (1 if i == frames else 0):
            raise ValueError(f"bad OPNDOP1 record {i}")
        packets_out.append(rec[8:68])
    return packets_out, {
        "frames": frames, "packets": packets, "preskip": preskip,
        "end_trim": end_trim, "valid_samples": valid_samples, "profile": profile,
    }


def pull_container(port: str, seq: int) -> bytes:
    with PendantShell(port) as sh:
        text = sh.cmd(f"sealed read {seq}", wait=15)
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    begin = next((ln for ln in lines if ln.startswith("SEALED_BEGIN ")), None)
    done = next((ln for ln in lines if ln.startswith("SEALED_DONE ")), None)
    if begin is None or done is None:
        raise ValueError(f"incomplete sealed read output (got {len(lines)} lines)")
    kv = dict(x.split("=", 1) for x in begin.split()[1:] if "=" in x)
    length = int(kv["len"])
    if int(kv["flags"]) != 2:
        raise ValueError(f"seq={seq} is not encrypted (flags={kv['flags']})")
    if int(kv["crc_ok"]) != 1:
        raise ValueError(f"seq={seq} flash CRC failed")
    buf = bytearray(length)
    seen = bytearray(length)
    for ln in lines:
        if not ln.startswith("SEALED_CHUNK "):
            continue
        parts = ln.split()
        if len(parts) != 4 or int(parts[1]) != seq:
            raise ValueError("bad SEALED_CHUNK line")
        off = int(parts[2])
        data = bytes.fromhex(parts[3])
        if off + len(data) > length:
            raise ValueError("chunk past container length")
        buf[off:off + len(data)] = data
        seen[off:off + len(data)] = b"\x01" * len(data)
    if sum(seen) != length:
        raise ValueError(f"incomplete container: {sum(seen)}/{length} bytes")
    if "crc_ok=1" not in done:
        raise ValueError("sealed read did not confirm CRC")
    return bytes(buf)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("--seq", type=int, required=True)
    ap.add_argument("--key", type=pathlib.Path,
                    default=ROOT / "build/custom-fw/hpke-recipient-2026-12-18.pem")
    ap.add_argument("--out-wav", type=pathlib.Path, default=None)
    ap.add_argument("--out-ogg", type=pathlib.Path, default=None)
    args = ap.parse_args()
    if not args.key.is_file():
        ap.error(f"recipient private key not found: {args.key}")
    port = args.port
    if not port:
        import glob
        ports = sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            ap.error("no /dev/cu.usbmodem* port found")
        port = ports[0]
    from cryptography.hazmat.primitives import serialization
    key = serialization.load_pem_private_key(args.key.read_bytes(), password=None)

    container = pull_container(port, args.seq)
    plaintext, header, meta = hpke_open(container, key)
    packets, ometa = parse_opndop1(plaintext)
    print(f"SEALED_OPEN_OK seq={args.seq} container_len={meta['container_len']} "
          f"stored_len={meta['stored_len']} plaintext_bytes={meta['plaintext_bytes']} "
          f"packets={len(packets)} frames={ometa['frames']} "
          f"matches_OPNDOP1={plaintext[:8] == b'OPNDOP1\x00'} "
          f"ciphertext_contains_OPNDOP1={b'OPNDOP1' in container} "
          f"key_fingerprint={meta['key_fingerprint'][:16]}... "
          f"binding_seq={meta['segment_sequence']} generation={meta['generation']}")
    if args.out_wav:
        backend = audio_decode.write_wav(packets, args.out_wav)
        with wave.open(str(args.out_wav), "rb") as wav:
            samples = wav.getnframes()
        print(f"WAV {args.out_wav} ({samples / RATE:.3f} s, {RATE} Hz mono PCM, {backend})")
    if args.out_ogg:
        with args.out_ogg.open("wb") as f:
            write_ogg_opus(f, packets)
        print(f"OGG {args.out_ogg} ({len(packets)} packets)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
