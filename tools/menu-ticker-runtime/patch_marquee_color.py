from __future__ import annotations

import argparse
import struct
from pathlib import Path


def rect_end(data: bytes, offset: int) -> int:
    bits = data[offset] >> 3
    return offset + (5 + bits * 4 + 7) // 8


def tags(movie: bytes):
    offset = rect_end(movie, 8) + 4
    while offset + 2 <= len(movie):
        header = struct.unpack_from("<H", movie, offset)[0]
        offset += 2
        code = header >> 6
        length = header & 0x3F
        if length == 0x3F:
            length = struct.unpack_from("<I", movie, offset)[0]
            offset += 4
        end = offset + length
        if end > len(movie):
            raise ValueError("Tag extends beyond movie")
        yield code, offset, end
        if code == 0:
            return
        offset = end


def symbol_ids(movie: bytes) -> dict[str, int]:
    result: dict[str, int] = {}
    for code, start, end in tags(movie):
        if code not in (56, 76):
            continue
        count = struct.unpack_from("<H", movie, start)[0]
        cursor = start + 2
        for _ in range(count):
            symbol = struct.unpack_from("<H", movie, cursor)[0]
            cursor += 2
            nul = movie.index(0, cursor, end)
            result[movie[cursor:nul].decode("utf-8", errors="replace")] = symbol
            cursor = nul + 1
    return result


def sprite_children(movie: bytes, sprite_id: int) -> set[int]:
    result: set[int] = set()
    for code, start, end in tags(movie):
        if code != 39 or struct.unpack_from("<H", movie, start)[0] != sprite_id:
            continue
        cursor = start + 4
        while cursor + 2 <= end:
            header = struct.unpack_from("<H", movie, cursor)[0]
            cursor += 2
            nested_code = header >> 6
            length = header & 0x3F
            if length == 0x3F:
                length = struct.unpack_from("<I", movie, cursor)[0]
                cursor += 4
            nested_end = cursor + length
            if nested_code == 26 and length >= 5:
                flags = movie[cursor]
                value = cursor + 3
                if flags & 0x02:
                    result.add(struct.unpack_from("<H", movie, value)[0])
            elif nested_code == 70 and length >= 6:
                flags1, flags2 = movie[cursor], movie[cursor + 1]
                value = cursor + 4
                has_character = bool(flags1 & 0x02)
                has_class_name = bool(flags2 & 0x08)
                has_image = bool(flags2 & 0x10)
                if has_class_name or (has_image and has_character):
                    value = movie.index(0, value, nested_end) + 1
                if has_character:
                    result.add(struct.unpack_from("<H", movie, value)[0])
            if nested_code == 0:
                break
            cursor = nested_end
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description="Patch the native headline marquee text-field color.")
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--color", required=True, help="Six-digit RGB color, for example 4F7CFF")
    parser.add_argument("--font-height", type=int, help="Native font height in twentieths of a pixel")
    args = parser.parse_args()

    movie = args.input.read_bytes()
    if movie[:3] != b"GFX":
        raise ValueError("Expected an uncompressed GFX movie")
    rgb = bytes.fromhex(args.color)
    if len(rgb) != 3:
        raise ValueError("Color must contain exactly six hexadecimal digits")

    names = symbol_ids(movie)
    matching = [(name, symbol) for name, symbol in names.items() if name.endswith("HeadlineMarqueeMessage")]
    if len(matching) != 1:
        raise ValueError(f"Expected one HeadlineMarqueeMessage symbol, found {matching}")
    name, symbol_id = matching[0]

    target_ids = {symbol_id}
    target_ids.update(sprite_children(movie, symbol_id))
    patched = bytearray(movie)
    found = 0
    old_color = b""
    for code, start, _ in tags(movie):
        if code != 37 or struct.unpack_from("<H", movie, start)[0] not in target_ids:
            continue
        cursor = rect_end(movie, start + 2)
        flags = struct.unpack_from(">H", movie, cursor)[0]
        cursor += 2
        has_text_color = bool(flags & (1 << 10))
        has_font = bool(flags & (1 << 8))
        has_font_class = bool(flags & (1 << 7))
        if has_font:
            cursor += 2
        if has_font_class:
            cursor = movie.index(0, cursor) + 1
        font_height_at = cursor if has_font or has_font_class else None
        if font_height_at is not None:
            cursor += 2
        if not has_text_color:
            raise ValueError("Headline marquee field has no native text color")
        old_color = movie[cursor:cursor + 4]
        patched[cursor:cursor + 4] = rgb + old_color[3:4]
        if args.font_height is not None:
            if font_height_at is None or not 1 <= args.font_height <= 65535:
                raise ValueError("Invalid or unavailable native font height")
            struct.pack_into("<H", patched, font_height_at, args.font_height)
        found += 1

    if found != 1:
        raise ValueError(
            f"Expected one matching DefineEditText tag for {name} id={symbol_id} "
            f"children={sorted(target_ids)}, found {found}"
        )
    if len(patched) != len(movie):
        raise AssertionError("Color patch changed movie length")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(patched)
    print(f"symbol={name} id={symbol_id}")
    print(f"old_rgba={old_color.hex().upper()}")
    print(f"new_rgba={(rgb + old_color[3:4]).hex().upper()}")
    if args.font_height is not None:
        print(f"font_height={args.font_height}")
    print(f"movie_bytes={len(patched)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
