#!/usr/bin/env python3
"""Inspect already-authorized session traffic after offline AES-CBC decoding."""

from __future__ import annotations

import argparse
import base64
import collections
import pathlib
import struct
import zlib

from Crypto.Cipher import AES

from probe_session_crypto import entropy, frames


def decrypt(payload: bytes, key: bytes) -> bytes | None:
    if len(payload) < 32 or (len(payload) - 16) % 16:
        return None
    plain = AES.new(key, AES.MODE_CBC, payload[:16]).decrypt(payload[16:])
    pad = plain[-1]
    if not (1 <= pad <= 16 and plain.endswith(bytes([pad]) * pad)):
        return None
    return plain[:-pad]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--server", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--product", type=int, action="append", default=[])
    args = parser.parse_args()
    key = base64.b64decode(args.key)

    decoded = []
    for index, (direction, payload) in enumerate(frames(args.capture, args.server)):
        plain = decrypt(payload, key)
        if plain is not None:
            decoded.append((index, direction, plain))

    print(f"decoded={len(decoded)}")
    for direction in ("rx", "tx"):
        values = [plain for _, packet_direction, plain in decoded if packet_direction == direction]
        joined = b"".join(values)
        prefixes = collections.Counter(value[:8].hex() for value in values)
        lengths = collections.Counter(map(len, values))
        print(
            f"{direction}: packets={len(values)} bytes={len(joined)} entropy={entropy(joined):.4f} "
            f"zlib={len(zlib.compress(joined, 9)) / max(1, len(joined)):.4f} "
            f"lengths={lengths.most_common(12)} prefixes={prefixes.most_common(15)}"
        )

    for product in args.product:
        patterns = {
            "u16le": struct.pack("<H", product),
            "u16be": struct.pack(">H", product),
            "u32le": struct.pack("<I", product),
            "u32be": struct.pack(">I", product),
        }
        print(f"\nproduct={product}")
        for index, direction, plain in decoded:
            for label, pattern in patterns.items():
                start = 0
                while True:
                    offset = plain.find(pattern, start)
                    if offset < 0:
                        break
                    left = max(0, offset - 32)
                    right = min(len(plain), offset + len(pattern) + 48)
                    print(
                        f"packet={index} direction={direction} length={len(plain)} "
                        f"encoding={label} offset={offset} context={plain[left:right].hex()}"
                    )
                    start = offset + 1

    print("\nfirst packets:")
    for index, direction, plain in decoded[:40]:
        print(f"packet={index} direction={direction} length={len(plain)} data={plain[:96].hex()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
