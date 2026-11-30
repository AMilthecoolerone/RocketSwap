#!/usr/bin/env python3
"""Read-only structural analysis for a Packet Monitor pcapng capture."""

from __future__ import annotations

import argparse
import collections
import hashlib
import math
import pathlib
import struct
import zlib


def entropy(data: bytes) -> float:
    if not data:
        return 0.0
    counts = collections.Counter(data)
    size = len(data)
    return -sum((count / size) * math.log2(count / size) for count in counts.values())


def packet_blocks(path: pathlib.Path):
    raw = path.read_bytes()
    offset = 0
    endian = "<"
    while offset + 12 <= len(raw):
        block_type = struct.unpack_from(endian + "I", raw, offset)[0]
        block_length = struct.unpack_from(endian + "I", raw, offset + 4)[0]
        if block_type == 0x0A0D0D0A and offset + 16 <= len(raw):
            magic = raw[offset + 8 : offset + 12]
            endian = "<" if magic == b"\x4d\x3c\x2b\x1a" else ">"
            block_type = struct.unpack_from(endian + "I", raw, offset)[0]
            block_length = struct.unpack_from(endian + "I", raw, offset + 4)[0]
        if block_length < 12 or offset + block_length > len(raw):
            break
        if block_type == 6 and block_length >= 32:
            captured_length = struct.unpack_from(endian + "I", raw, offset + 20)[0]
            packet_start = offset + 28
            yield raw[packet_start : packet_start + captured_length]
        offset += block_length


def udp_payload(frame: bytes):
    if len(frame) < 42 or frame[12:14] != b"\x08\x00":
        return None
    ip = 14
    ihl = (frame[ip] & 0x0F) * 4
    if ihl < 20 or len(frame) < ip + ihl + 8 or frame[ip + 9] != 17:
        return None
    udp = ip + ihl
    src_ip = ".".join(str(value) for value in frame[ip + 12 : ip + 16])
    dst_ip = ".".join(str(value) for value in frame[ip + 16 : ip + 20])
    src_port, dst_port, udp_length = struct.unpack_from("!HHH", frame, udp)
    end = min(len(frame), udp + max(8, udp_length))
    return src_ip, src_port, dst_ip, dst_port, frame[udp + 8 : end]


def printable_runs(data: bytes, minimum: int = 5):
    runs = []
    start = None
    for index, value in enumerate(data + b"\x00"):
        if 32 <= value <= 126:
            if start is None:
                start = index
        elif start is not None:
            if index - start >= minimum:
                runs.append(data[start:index].decode("ascii"))
            start = None
    return runs


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--server", required=True, help="IP:port from session.json")
    parser.add_argument("--product", type=int, action="append", default=[])
    parser.add_argument("--instance", action="append", default=[])
    args = parser.parse_args()
    server_ip, raw_port = args.server.rsplit(":", 1)
    server_port = int(raw_port)

    packets = []
    seen = set()
    raw_packet_count = 0
    for frame in packet_blocks(args.capture):
        decoded = udp_payload(frame)
        if decoded is None:
            continue
        src_ip, src_port, dst_ip, dst_port, payload = decoded
        if not ((src_ip == server_ip and src_port == server_port) or (dst_ip == server_ip and dst_port == server_port)):
            continue
        raw_packet_count += 1
        direction = "rx" if src_ip == server_ip else "tx"
        fingerprint = hashlib.sha256(direction.encode() + frame).digest()
        if fingerprint in seen:
            continue
        seen.add(fingerprint)
        packets.append((direction, payload))

    print(f"captured endpoint frames: {raw_packet_count}")
    print(f"unique endpoint datagrams: {len(packets)}")
    print(f"duplicate capture appearances: {raw_packet_count - len(packets)}")
    for direction in ("rx", "tx"):
        values = [payload for packet_direction, payload in packets if packet_direction == direction]
        lengths = collections.Counter(map(len, values))
        joined = b"".join(values)
        average_entropy = sum(entropy(value) for value in values) / max(1, len(values))
        compressed = len(zlib.compress(joined, 9)) if joined else 0
        print(f"{direction}: packets={len(values)} bytes={len(joined)} entropy={entropy(joined):.4f} avg_packet_entropy={average_entropy:.4f}")
        print(f"{direction}: zlib_ratio={compressed / max(1, len(joined)):.4f} common_lengths={lengths.most_common(12)}")
        prefixes = collections.Counter(value[:4].hex() for value in values if len(value) >= 4)
        print(f"{direction}: common_4byte_prefixes={prefixes.most_common(10)} unique_prefixes={len(prefixes)}")

    joined_all = b"".join(payload for _, payload in packets)
    runs = collections.Counter(printable_runs(joined_all))
    print(f"printable ASCII runs >=5 bytes: {sum(runs.values())}; unique={len(runs)}")
    print(f"most common ASCII runs: {runs.most_common(20)}")

    for product in args.product:
        patterns = {
            "ascii": str(product).encode(),
            "u16le": struct.pack("<H", product) if 0 <= product <= 0xFFFF else b"",
            "u16be": struct.pack(">H", product) if 0 <= product <= 0xFFFF else b"",
            "u32le": struct.pack("<I", product),
            "u32be": struct.pack(">I", product),
        }
        print(f"product {product} pattern hits: " + ", ".join(f"{name}={joined_all.count(pattern)}" for name, pattern in patterns.items() if pattern))

    for raw_instance in args.instance:
        value = int(raw_instance)
        big = value.to_bytes(16, "big")
        little = value.to_bytes(16, "little")
        print(f"instance {raw_instance} hits: big_endian={joined_all.count(big)}, little_endian={joined_all.count(little)}, ascii={joined_all.count(raw_instance.encode())}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
