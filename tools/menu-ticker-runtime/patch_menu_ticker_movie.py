from __future__ import annotations

import argparse
import struct
from dataclasses import dataclass
from pathlib import Path


def read_u30(data: bytes, offset: int) -> tuple[int, int]:
    value = 0
    for shift in range(0, 35, 7):
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, offset
    raise ValueError("Invalid U30 value")


def write_u30(value: int) -> bytes:
    result = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            byte |= 0x80
        result.append(byte)
        if not value:
            return bytes(result)


def skip_pool(data: bytes, offset: int, width: int | None = None) -> int:
    count, offset = read_u30(data, offset)
    for _ in range(1, count):
        if width is None:
            _, offset = read_u30(data, offset)
        else:
            offset += width
    return offset


@dataclass(frozen=True)
class StringEntry:
    index: int
    length_offset: int
    value_offset: int
    value: bytes


def string_pool(abc: bytes) -> list[StringEntry]:
    offset = 4  # minor_version, major_version
    offset = skip_pool(abc, offset)  # ints
    offset = skip_pool(abc, offset)  # uints
    offset = skip_pool(abc, offset, 8)  # doubles
    count, offset = read_u30(abc, offset)
    result: list[StringEntry] = []
    for index in range(1, count):
        length_offset = offset
        length, offset = read_u30(abc, offset)
        value_offset = offset
        result.append(StringEntry(index, length_offset, value_offset, abc[offset : offset + length]))
        offset += length
    return result


def doabc_range(movie: bytes) -> tuple[int, int]:
    if movie[:3] != b"GFX":
        raise ValueError("Expected an uncompressed GFX movie")
    rect_bits = movie[8] >> 3
    rect_bytes = (5 + rect_bits * 4 + 7) // 8
    offset = 8 + rect_bytes + 4
    while offset + 2 <= len(movie):
        header = struct.unpack_from("<H", movie, offset)[0]
        offset += 2
        tag = header >> 6
        length = header & 0x3F
        if length == 0x3F:
            length = struct.unpack_from("<I", movie, offset)[0]
            offset += 4
        payload = offset
        end = payload + length
        if end > len(movie):
            raise ValueError("Tag extends beyond the movie")
        if tag == 82:
            name_end = movie.index(0, payload + 4, end)
            return name_end + 1, end
        if tag == 0:
            break
        offset = end
    raise ValueError("DoABC tag not found")


def main() -> int:
    parser = argparse.ArgumentParser(description="Surgically patch the existing Rocket League menu ticker movie.")
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--message")
    parser.add_argument("--link-color", help="Optional seven-byte native link color such as #587CFF")
    parser.add_argument("--text-color", help="Optional native marquee text color such as #587CFF")
    parser.add_argument("--compact-bar", action="store_true", help="Reduce the shell ticker safe-zone height")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()

    movie = args.input.read_bytes()
    abc_start, abc_end = doabc_range(movie)
    abc = movie[abc_start:abc_end]
    entries = string_pool(abc)

    if args.list:
        for entry in entries:
            if 55 <= len(entry.value) <= 220:
                value = entry.value.decode("utf-8", errors="replace").replace("\n", "\\n")
                print(f"{entry.index}\t{len(entry.value)}\t{value}")
        return 0

    if not args.output or args.message is None:
        parser.error("--output and --message are required unless --list is used")
    replacement = args.message.encode("utf-8")
    candidates = [entry for entry in entries if len(entry.value) == len(replacement)]
    if not candidates:
        raise ValueError(f"No existing string-pool slot is exactly {len(replacement)} bytes")

    # Prefer a compiler/debug metadata string. Reusing it changes no user-facing game data.
    entry = next((item for item in candidates if any(marker in item.value for marker in
        (b"ERROR:", b"WARNING:", b"Warning:", b"[CLUBS", b"MainMenu", b"ShellTaskBar"))), candidates[0])
    def find_once(pattern: bytes, label: str) -> int:
        first = abc.find(pattern)
        if first < 0 or abc.find(pattern, first + 1) >= 0:
            count = abc.count(pattern)
            raise ValueError(f"Expected one {label} sequence, found {count}")
        return first

    # Rocket League ships the class in both a menu movie and the global shell
    # CodeLibrary.  The multiname indexes differ, so select the bytecode profile
    # that is actually present instead of assuming one package revision.
    profiles = [
        {
            "name": "main-menu-copy",
            "source": bytes.fromhex("60 c2 0a 66 9f 49"),
            "guard": bytes.fromhex("d0 66 b3 17 11 01 00 00 47"),
            "registration": bytes.fromhex("60 c2 0a d0 66 b2 21 4f a0 49 01"),
            "direct_call": bytes.fromhex("d0 4f b2 21 00"),
        },
        {
            "name": "global-shell",
            "source": bytes.fromhex("60 ff 0b 66 db 72"),
            "guard": bytes.fromhex("d0 66 9d 24 11 01 00 00 47"),
            "registration": bytes.fromhex("60 ff 0b d0 66 e8 42 4f dc 72 01"),
            "direct_call": bytes.fromhex("d0 4f e8 42 00"),
        },
    ]
    matching = [profile for profile in profiles if abc.count(profile["source"]) == 1]
    if len(matching) != 1:
        raise ValueError(f"Expected one ticker bytecode profile, found {len(matching)}")
    profile = matching[0]
    source = profile["source"]
    source_at = find_once(source, "ticker source")
    visible_guard = profile["guard"]
    visible_guard_at = source_at - len(visible_guard)
    if visible_guard_at < 0 or abc[visible_guard_at:source_at] != visible_guard:
        raise ValueError("The ticker visibility guard was not immediately before its source instructions")
    registration = profile["registration"]
    registration_at = find_once(registration, "ticker callback registration")

    instruction = b"\x2c" + write_u30(entry.index)
    if len(instruction) > len(source):
        raise ValueError("Replacement pushstring instruction does not fit")
    instruction += b"\x02" * (len(source) - len(instruction))  # AVM2 nop

    patched = bytearray(movie)
    value_at = abc_start + entry.value_offset
    code_at = abc_start + source_at
    patched[value_at : value_at + len(replacement)] = replacement
    if args.link_color:
        color = args.link_color.encode("ascii")
        if len(color) != 7 or not color.startswith(b"#"):
            raise ValueError("--link-color must be a seven-character #RRGGBB value")
        color_entries = [item for item in entries if item.value == b"#0080FF"]
        if len(color_entries) != 1:
            raise ValueError(f"Expected one native link-color constant, found {len(color_entries)}")
        color_at = abc_start + color_entries[0].value_offset
        patched[color_at : color_at + 7] = color
        hover_entries = [item for item in entries if item.value == b"#00FFFF"]
        if len(hover_entries) != 1:
            raise ValueError(f"Expected one native hover-color constant, found {len(hover_entries)}")
        hover_at = abc_start + hover_entries[0].value_offset
        patched[hover_at : hover_at + 7] = color
    patched[code_at : code_at + len(source)] = instruction
    # A static advertisement does not need to wait for the server's MotD
    # change callback. Queue it once when the taskbar is added to the stage,
    # and do not discard that call merely because visibility is still being
    # initialized at that instant.
    guard_at = abc_start + visible_guard_at
    patched[guard_at : guard_at + len(visible_guard)] = b"\x02" * len(visible_guard)
    direct_call = profile["direct_call"]
    direct_call += b"\x02" * (len(registration) - len(direct_call))
    callback_at = abc_start + registration_at
    patched[callback_at : callback_at + len(registration)] = direct_call
    if args.text_color:
        rgb_value = int(args.text_color.removeprefix("#"), 16)
        if not 0 <= rgb_value <= 0xFFFFFF or len(args.text_color.removeprefix("#")) != 6:
            raise ValueError("--text-color must be a six-digit RGB value")
        style_call = bytes.fromhex(
            "60 8b 02 46 c8 73 00 60 8c 02 66 e7 6c d0 66 ca 23 "
            "60 8c 02 66 eb 6c 4f a1 09 03"
        )
        style_at = find_once(style_call, "marquee stylesheet call")
        def push_component(value: int) -> bytes:
            return b"\x24" + bytes([value]) if value <= 0x7F else b"\x25" + write_u30(value)
        red, green, blue = (rgb_value >> 16) & 0xFF, (rgb_value >> 8) & 0xFF, rgb_value & 0xFF
        set_color = bytes.fromhex("d0 66 ca 23") + push_component(red)
        set_color += bytes.fromhex("24 10 a5") + push_component(green)
        set_color += bytes.fromhex("24 08 a5 a9") + push_component(blue) + bytes.fromhex("a9 61 e9 23")
        if len(set_color) > len(style_call):
            raise ValueError("Native text-color instructions do not fit")
        set_color += b"\x02" * (len(style_call) - len(set_color))
        absolute = abc_start + style_at
        patched[absolute:absolute + len(style_call)] = set_color
    if args.compact_bar:
        layout = bytes.fromhex(
            "24 01 60 c4 02 46 88 90 01 00 a1 2f 15 a2 75 d6 "
            "d0 60 c4 02 66 f7 8f 01 61 86 96 01"
        )
        layout_at = find_once(layout, "taskbar safe-zone scale")
        compact = bytearray(layout)
        compact[12] = 0x0D  # use the existing 0.2 double instead of 0.5
        absolute = abc_start + layout_at
        patched[absolute:absolute + len(layout)] = compact
    if len(patched) != len(movie):
        raise AssertionError("Surgical patch changed movie length")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(patched)
    print(f"string_index={entry.index}")
    print(f"profile={profile['name']}")
    print(f"replaced={entry.value.decode('utf-8', errors='replace')}")
    print(f"message={args.message}")
    if args.link_color:
        print(f"native_link_color={args.link_color}")
    if args.text_color:
        print(f"native_text_color={args.text_color}")
    if args.compact_bar:
        print("compact_bar=true")
    print(f"movie_bytes={len(patched)}")
    print(f"output={args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
