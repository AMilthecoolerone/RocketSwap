#!/usr/bin/env python3
"""Dump resolved object/name references around a symbol in one UPK export."""

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor


package_path = Path(sys.argv[1])
keys_path = Path(sys.argv[2])
export_path = sys.argv[3]
symbol = sys.argv[4]
radius = int(sys.argv[5]) if len(sys.argv) > 5 else 192

plain, package, _provider, _key, _encrypted = editor.resolve_input_package(
    package_path, package_path.parent / ".rs-decrypted", keys_path
)
export = next(
    entry for index, entry in enumerate(package.exports)
    if package.resolve_object_path(index + 1) == export_path
)
raw = package.object_data(export)
name = next(entry for entry in package.names if entry.name == symbol)
needle = struct.pack("<ii", name.index, 0)

for occurrence in (i for i in range(len(raw)) if raw.startswith(needle, i)):
    low = max(0, occurrence - radius)
    high = min(len(raw), occurrence + len(needle) + radius)
    print(f"\n{export_path}: {symbol} at {occurrence} (window {low}..{high})")
    for row in range(low, high, 16):
        chunk = raw[row:row + 16]
        print(f"{row:04x}  {chunk.hex(' ')}")

    print("Resolved FNames in window:")
    for pos in range(low, high - 7):
        name_index, instance = struct.unpack_from("<ii", raw, pos)
        if instance == 0 and 0 <= name_index < len(package.names):
            print(f"  +{pos:04x}: {package.names[name_index].name}")

    print("Resolved object references in window:")
    for pos in range(low, high - 3):
        value = struct.unpack_from("<i", raw, pos)[0]
        if value == 0 or not (-len(package.imports) <= value <= len(package.exports)):
            continue
        try:
            path = package.resolve_object_path(value)
        except Exception:
            continue
        if path and path != "None":
            print(f"  +{pos:04x}: {value} -> {path}")
