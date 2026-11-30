"""Verify a disposable Fennec Lightning -> painted Affluenter package.

Usage: python tools/test-painted-swap-material.py PACKAGE PALETTE_JSON WORK_DIR [IDENTITY]
This reads the supplied package; it never edits an installed game file.
"""
import json
from pathlib import Path
import struct
import sys

root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / 'tools/custom-texture-runtime/Backend'))
import rocketswap_custom_texture_injector as r
import rl_upk_editor as upk

source, palette_path, work = map(Path, sys.argv[1:4])
identity = sys.argv[4] if len(sys.argv) > 4 else 'Skin_bartees'
_, package, *_ = r.resolve_with_optional_keys(source, work, root / 'assets/tools/swapper/keys.txt')
palette = json.loads(palette_path.read_text(encoding='utf-8-sig'))
color = next(p for p in palette['paints'] if p['internal'] == 'Blue_00')['colors'][0]
assert not any('MIC_Grain_Lightning' in package.resolve_name(e.object_name) for e in package.exports), 'Original Lightning material remains'
skins = [e for e in package.exports if package.export_class_name(e) == 'ProductAsset_Skin_TA']
assert len(skins) == 1 and package.resolve_name(skins[0].object_name).lower() == identity.lower()
properties = upk.parse_serialized_properties(package, skins[0], None)
skin = next(p for p in properties if p.name == 'Skin')
painted = next(e for e in package.exports if package.resolve_name(e.object_name) == 'MIC_Bartees_Painted')
assert skin.value.startswith(str(painted.table_index + 1) + ' '), 'Skin does not use painted Affluenter'
properties = upk.parse_serialized_properties(package, painted, None)
vectors = next(p for p in properties if p.name == 'VectorParameterValues')
raw = package.object_data(painted)[vectors.value_offset:vectors.value_offset + vectors.size]
cursor = 4
found = False
for _ in range(struct.unpack_from('<i', raw)[0]):
    end, nested, ended = upk._try_parse_property_stream(package, raw, cursor)
    assert ended and end > cursor
    name = next(p for p in nested if p.name == 'ParameterName')
    if name.value == 'PaintColor':
        value = next(p for p in nested if p.name == 'ParameterValue')
        actual = struct.unpack_from('<ffff', raw, value.value_offset)
        assert all(abs(a-b) < 1e-6 for a,b in zip(actual, color)), (actual, color)
        found = True
    cursor = end
assert found, 'Sky Blue PaintColor is missing'
print('PASS: target identity, painted Affluenter material, exact Sky Blue color, no Lightning material.')
