"""Read the installed garage palettes; never modify game packages or sessions."""
from __future__ import annotations
import argparse
import json
import math
from pathlib import Path
import struct
import tempfile
import rocketswap_car_colors_patcher as patcher


def read_export(package, export, width):
    props = {p.name: p for p in patcher.editor.parse_serialized_properties(package, export, None)}
    if not {'Colors', 'ValueCount'}.issubset(props):
        raise ValueError('This game package does not contain a supported car palette')
    raw = package.object_data(export)
    count, payload = patcher.array_data(raw, props['Colors'])
    rows = struct.unpack_from('<i', raw, props['ValueCount'].value_offset)[0]
    if not 7 <= rows <= 39 or count != rows * width or len(payload) != count * 16:
        raise ValueError('The game palette has an unsupported row layout')
    result = []
    for row in range(rows):
        colors = []
        for column in range(width):
            rgba = struct.unpack_from('<ffff', payload, (row * width + column) * 16)
            if any(not math.isfinite(v) or not 0 <= v <= 1 for v in rgba):
                raise ValueError('The game palette contains an invalid color')
            colors.append(''.join(f'{int(v * 255 + 0.5):02X}' for v in rgba[:3]))
        result.append(colors)
    return result


def inspect(source, keys_dir):
    before = patcher.sha256(source)
    with tempfile.TemporaryDirectory(prefix='rocketswap_palette_read_') as work:
        _, package, _, _, encrypted = patcher.editor.resolve_input_package(source, Path(work), keys_dir)
        if not encrypted:
            raise ValueError('The installed game palette could not be read')
        palettes = [read_export(package, patcher.find_export(package, target), 15 if target.endswith('Accent') else 10)
                    for target in patcher.TARGETS]
    if patcher.sha256(source) != before:
        raise ValueError('The game package changed while reading its colors; refresh the palette')
    return {'success': True, 'palettes': palettes, 'sourceSha256': before}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--read-palette', action='store_true', required=True)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--keys-dir', type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(inspect(args.input, args.keys_dir)))
        return 0
    except Exception as error:
        print(json.dumps({'success': False, 'error': str(error)}))
        return 1
