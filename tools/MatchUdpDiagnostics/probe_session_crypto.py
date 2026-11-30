#!/usr/bin/env python3
"""Offline framing/decryption probe for an authorized Rocket League match capture."""

from __future__ import annotations

import argparse
import base64
import collections
import hashlib
import hmac
import math
import pathlib
import struct
import zlib

from Crypto.Cipher import AES

from analyze_capture import packet_blocks, udp_payload


def entropy(data: bytes) -> float:
    if not data:
        return 0.0
    counts = collections.Counter(data)
    size = len(data)
    return -sum((count / size) * math.log2(count / size) for count in counts.values())


def frames(path: pathlib.Path, endpoint: str):
    ip, raw_port = endpoint.rsplit(":", 1)
    port = int(raw_port)
    seen = set()
    for frame in packet_blocks(path):
        decoded = udp_payload(frame)
        if decoded is None:
            continue
        src_ip, src_port, dst_ip, dst_port, payload = decoded
        if not ((src_ip == ip and src_port == port) or (dst_ip == ip and dst_port == port)):
            continue
        direction = "rx" if src_ip == ip else "tx"
        fingerprint = hashlib.sha256(direction.encode() + frame).digest()
        if fingerprint in seen:
            continue
        seen.add(fingerprint)
        yield direction, payload


def layouts(payload: bytes, static_iv: bytes):
    candidates = [("full/static", payload, static_iv)]
    if len(payload) >= 32:
        candidates.extend([
            ("iv16/body", payload[16:], payload[:16]),
            ("head16/static", payload[16:], static_iv),
            ("tail16/static", payload[:-16], static_iv),
        ])
    if len(payload) >= 48:
        candidates.extend([
            ("head32/static", payload[32:], static_iv),
            ("tail32/static", payload[:-32], static_iv),
            ("iv16/body-tail16", payload[16:-16], payload[:16]),
            ("head16/body-tail16-static", payload[16:-16], static_iv),
        ])
    if len(payload) >= 64:
        candidates.extend([
            ("head32-iv16/body", payload[48:], payload[32:48]),
            ("iv16/body-tail32", payload[16:-32], payload[:16]),
            ("head32/body-tail16-static", payload[32:-16], static_iv),
        ])
    for name, ciphertext, iv in candidates:
        if ciphertext and len(ciphertext) % 16 == 0:
            yield name, ciphertext, iv


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--server", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--iv", required=True)
    parser.add_argument("--hmac-key", required=True)
    parser.add_argument("--session-id", required=True)
    parser.add_argument("--product", type=int, action="append", default=[])
    args = parser.parse_args()

    key = base64.b64decode(args.key)
    static_iv = base64.b64decode(args.iv)
    hmac_key = base64.b64decode(args.hmac_key)
    session_id = base64.b64decode(args.session_id)
    packets = list(frames(args.capture, args.server))

    scores: dict[str, dict[str, object]] = {}
    for _, payload in packets:
        for name, ciphertext, iv in layouts(payload, static_iv):
            try:
                plain = AES.new(key, AES.MODE_CBC, iv).decrypt(ciphertext)
            except ValueError:
                continue
            score = scores.setdefault(name, {"values": [], "padding": 0, "zero_tail": 0})
            score["values"].append(plain)
            pad = plain[-1]
            if 1 <= pad <= 16 and plain.endswith(bytes([pad]) * pad):
                score["padding"] += 1
            if plain.endswith(b"\x00"):
                score["zero_tail"] += 1

    for name, score in sorted(scores.items()):
        values = score["values"]
        joined = b"".join(values)
        compressed = len(zlib.compress(joined, 9)) / max(1, len(joined))
        product_hits = {}
        for product in args.product:
            product_hits[product] = {
                "u16le": joined.count(struct.pack("<H", product)),
                "u32le": joined.count(struct.pack("<I", product)),
            }
        prefixes = collections.Counter(value[:4].hex() for value in values if len(value) >= 4)
        print(
            f"{name}: packets={len(values)} bytes={len(joined)} entropy={entropy(joined):.4f} "
            f"zlib={compressed:.4f} pkcs7={score['padding']} zero_tail={score['zero_tail']} "
            f"prefixes={prefixes.most_common(3)} products={product_hits}"
        )

    checks = collections.Counter()
    for _, payload in packets:
        if len(payload) < 48:
            continue
        variants = {
            "head32/body": (payload[:32], payload[32:]),
            "tail32/body": (payload[-32:], payload[:-32]),
        }
        for frame_name, (tag, body) in variants.items():
            messages = {
                "body": body,
                "session+body": session_id + body,
                "body+session": body + session_id,
                "iv+body": static_iv + body,
                "session+iv+body": session_id + static_iv + body,
            }
            for message_name, message in messages.items():
                if hmac.compare_digest(tag, hmac.new(hmac_key, message, hashlib.sha256).digest()):
                    checks[f"{frame_name}:{message_name}"] += 1
    print("hmac matches:", dict(checks))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
