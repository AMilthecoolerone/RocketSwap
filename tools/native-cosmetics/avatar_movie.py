"""Embed a local-only avatar in the game's own PlayerAvatar control."""
from __future__ import annotations

from pathlib import Path
import struct
import hashlib
import sys
import zlib

from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'tools/CarColorsRuntime'), str(ROOT / 'tools/live-preset-ui')]
import abclib
from hook_probe_startup import pools
from build_probe_movie import plain, tags


def tag(kind, payload):
    return struct.pack('<HI', (kind << 6) | 63, len(payload)) + payload


def portrait(path):
    with Image.open(path) as image:
        image = ImageOps.fit(ImageOps.exif_transpose(image).convert('RGBA'), (96, 96))
        # BitmapData.setPixels consumes big-endian ARGB, including alpha.
        rgba = image.tobytes()
        argb = bytearray(len(rgba))
        argb[0::4], argb[1::4], argb[2::4], argb[3::4] = rgba[3::4], rgba[0::4], rgba[1::4], rgba[2::4]
        return zlib.compress(argb, 9)


def bind_namespace(module,namespace):
    old=b'rocketswap.avatar';needle=abclib.u30_bytes(len(old))+old
    if module.count(needle)!=1:raise ValueError('Ambiguous portrait namespace')
    replacement=namespace.encode('ascii')
    result=module.replace(needle,abclib.u30_bytes(len(replacement))+replacement)
    if abclib.locate(result,'','')['end']!=len(result):raise ValueError('Invalid namespaced portrait module')
    return result


def hook(original, namespace='rocketswap.avatar'):
    info = abclib.locate(original, '', '')
    methods = [method for cls, traits in info['instances'] if cls == 'PlayerAvatar'
               for name, kind, method in traits if name == 'updateAvatar' and kind == 1]
    if not methods:
        return None
    if len(methods) != 1 or any(name.startswith('rocketswap.avatar') for name in info['strings']):
        raise ValueError('Ambiguous or already modified avatar class')
    target = methods[0]
    p = pools(original)
    u = abclib.u30_bytes
    extra = [namespace, 'NativeAvatar', 'apply']
    ids = [len(p['strings']) + i for i in range(len(extra))]
    new_ns = len(p['namespaces'])
    public_ns = next(i for i, (kind, name) in enumerate(p['namespaces'])
                     if kind == 22 and p['strings'][name] == '')
    class_ref, method_ref = p['mn_length'], p['mn_length'] + 1
    edits = [(p['mne'], p['mne'], b'\x07' + u(new_ns) + u(ids[1]) + b'\x07' + u(public_ns) + u(ids[2])),
             (p['mnc'], p['mns'], u(p['mn_length'] + 2)),
             (p['nse'], p['nse'], b'\x16' + u(ids[0])),
             (p['nsc'], p['nsc'] + len(u(len(p['namespaces']))), u(new_ns + 1)),
             (p['se'], p['se'], b''.join(u(len(s)) + s.encode() for s in extra)),
             (p['sc'], p['sc'] + len(u(len(p['strings']))), u(len(p['strings']) + len(extra)))]
    data = bytearray(original)
    for a, b, value in sorted(edits, reverse=True):
        data[a:b] = value
    mapped = abclib.locate(data, '', '')
    length_at, length, offset = mapped['bodies'][target]
    code = bytes(data[offset:offset + length])
    # This supported method has no branches or exception handlers. Its existing
    # display updates run first; only then is the local player's image replaced.
    # PlayMenu ships debug opcodes around the same implementation. Validate
    # its instruction stream while retaining those opcodes in the output.
    reader = abclib.R(code)
    opcodes = []
    while reader.i < len(code):
        opcode = reader.u8()
        if opcode in (0xf0, 0xf1): reader.u30(); continue
        if opcode == 0xef:
            reader.u8(); reader.u30(); reader.u8(); reader.u30(); continue
        opcodes.append(opcode)
        if opcode in (0x66, 0x61): reader.u30()
        elif opcode in (0x46, 0x4f): reader.u30(); reader.u30()
        elif opcode == 0x11: reader.i += 3
        elif opcode not in (0xd0, 0xd1, 0xd5, 0x30, 0x76, 0x96, 0x2a, 0x29, 0x47):
            raise ValueError('Unsupported avatar instruction')
    expected = [0xd0,0x30,0xd0,0x66,0x46,0x76,0xd5,0xd0,0x66,0xd0,0x66,0x66,
                0x96,0x2a,0x11,0x29,0xd1,0x96,0x61,0xd0,0x4f,0x47]
    if opcodes != expected or not code.endswith(b'\x47'):
        raise ValueError('Unsupported PlayerAvatar.updateAvatar implementation')
    def symbol(name, package=None):
        matches = [i for i, v in enumerate(mapped['multinames']) if v == name]
        if package is not None:
            pool = pools(data)
            reader = abclib.R(data)
            reader.i = pool['mns']
            qualified = {}
            for i in range(1, pool['mn_length']):
                kind = reader.u8()
                if kind in (7, 13):
                    ns, _ = reader.u30(), reader.u30()
                    qualified[i] = pool['strings'][pool['namespaces'][ns][1]]
                elif kind in (9, 14): reader.u30(); reader.u30()
                elif kind in (15, 16, 27, 28): reader.u30()
                elif kind == 29:
                    reader.u30()
                    for _ in range(reader.u30()): reader.u30()
                elif kind not in (17, 18): raise ValueError('Unsupported multiname')
            matches = [i for i in matches if qualified.get(i) == package]
        if len(matches) != 1:
            raise ValueError('Ambiguous avatar symbol: ' + name)
        return matches[0]
    player = symbol('m_playerId', 'tagame.controls:PlayerAvatar')
    player_id = symbol('PlayerID', '')
    local_class = symbol('LocalPlayer', 'tagame.api')
    # Pass actual identities. Never use the sticky presentation flag or let
    # two empty IDs count as the same player in an uninitialized/recycled row.
    suffix = (b'\x60' + u(class_ref) + b'\xd0\xd0\x66' + u(player)
              + b'\x60' + u(local_class) + b'\x66' + u(player_id)
              + b'\x4f' + u(method_ref) + b'\x03\x47')
    r = abclib.R(data)
    r.i = offset + length
    if r.u30() != 0:
        raise ValueError('Unsupported avatar method exception table')
    header = mapped['body_headers'][target]
    r.i = header
    stack = r.u30()
    stack_end = r.i
    data[length_at:offset + length] = u(length - 1 + len(suffix)) + code[:-1] + suffix
    data[header:stack_end] = u(max(stack, 6))
    checked = abclib.locate(data, '', '')
    if checked['end'] != len(data):
        raise ValueError('Patched avatar ABC failed structural verification')
    for method, (_, old_size, old_at) in info['bodies'].items():
        _, size, at = checked['bodies'][method]
        before = original[old_at:old_at + old_size]
        after = bytes(data[at:at + size])
        if after != (before[:-1] + suffix if method == target else before):
            raise ValueError('Unrelated avatar movie instructions changed')
    return bytes(data)


def patch_movie(original, pixel_payload, module):
    movie = plain(original)
    # Keep the small adapter private to each movie's application domain.
    # Portrait pixels live only in the game's native GPU texture, not in SWF symbols.
    namespace='rocketswap.avatar.m'+hashlib.sha256(original).hexdigest()[:12]
    changes = []
    for kind, start, payload, end in tags(movie):
        if kind != 82:
            continue
        abc_at = movie.index(0, payload + 4, end) + 1
        replacement = hook(movie[abc_at:end],namespace)
        if replacement is not None:
            changes.append((start, end, tag(82, movie[payload:abc_at] + replacement)))
    if not changes:
        return None
    if len(changes) != 1:
        raise ValueError('Multiple PlayerAvatar definitions in one movie')
    first_abc = next(s for k, s, _, _ in tags(movie) if k == 82)
    additions = tag(82, struct.pack('<I', 1) + b'RocketSwap_NativeAvatar\0' + bind_namespace(module,namespace))
    changes.append((first_abc, first_abc, additions))
    patched = bytearray(movie)
    for a, b, value in sorted(changes, key=lambda c: (c[0], c[1]), reverse=True):
        patched[a:b] = value
    struct.pack_into('<I', patched, 4, len(patched))
    compressed = min((zlib.compress(patched[8:], level) for level in range(1, 10)), key=len)
    if len(compressed) + 8 > len(original):
        raise ValueError('This movie has insufficient reserved space for the portrait')
    output = b'CFX' + patched[3:8] + compressed + bytes(len(original) - 8 - len(compressed))
    if plain(output) != bytes(patched):
        raise ValueError('Avatar movie compression roundtrip failed')
    return output
