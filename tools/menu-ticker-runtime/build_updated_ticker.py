"""Build the 10897 banner/preset UI from its own stock shell, never an older one."""
import argparse
import hashlib
from pathlib import Path
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'tools/native-cosmetics'), str(ROOT / 'tools/live-preset-ui'),
               str(ROOT / 'tools/CarColorsRuntime'), str(Path(__file__).parent)]
import abclib
import build_current_ticker
from build_probe_movie import plain, tags
from hook_probe_startup import hook_movie
import native_avatar
import rl_upk_editor as editor

STOCK = '5a636b32161918571b4a46111b995ad3d50fcd6a41c4c8ace89d97f307c1bdf1'
SUPPORTED_STOCK = frozenset({
    STOCK,
    '936ffb471c126bcb678836d7a76136d0b6041a8eecd6376371b70d008f839382',
    '5918e62740d77e9c00907aa8c33c4e545c73c4926a9aec5db50621f93539f40c',
    '9fbc7dc31074649fe647c2d840b2bdb3b9c0cb1cbde9a8eba871b16f01aea93f',
})
BRIDGE = '9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5'
MOVIES = {'CodeLibrary', 'EngagementIcon', 'UIShell'}


def movie(package, export):
    prop = next(p for p in editor.parse_serialized_properties(package, export, None) if p.name == 'RawData')
    at = export.serial_offset + prop.value_offset
    size = struct.unpack_from('<i', package.file_bytes, at)[0]
    if size + 4 != prop.size: raise ValueError('Unexpected movie allocation')
    return at + 4, package.file_bytes[at + 4:at + 4 + size]


def build(source, bridge, keys, output):
    if source.resolve() == output.resolve(): raise ValueError('Use a separate output package')
    if native_avatar.digest(source) not in SUPPORTED_STOCK or native_avatar.digest(bridge) != BRIDGE:
        raise ValueError('The stock shell or existing verified preset bridge is unsupported')
    provider = editor.DecryptionProvider(str(keys))
    with tempfile.TemporaryDirectory(prefix='rs-banner-build-') as folder:
        work = Path(folder)
        editor.unpack_package(str(bridge), str(work / 'bridge.plain'), provider)
        previous = editor.parse_decrypted_package(work / 'bridge.plain')
        library = next(e for e in previous.exports if previous.resolve_name(e.object_name) == 'CodeLibrary')
        _, raw = movie(previous, library)
        raw = plain(raw)
        modules = []
        for kind, _, at, end in tags(raw):
            if kind != 82: continue
            module = raw[raw.index(0, at + 4, end) + 1:end]
            info = abclib.locate(module, '', '')
            if info['end'] != len(module): raise ValueError('Invalid preset bridge module')
            if any(name == 'ReadOnlyProbe' for name, _ in info['classes']): modules.append(module)
        if len(modules) != 1: raise ValueError('Expected exactly one verified preset bridge')
        editor.unpack_package(str(source), str(work / 'stock.plain'), provider)
        package = editor.parse_decrypted_package(work / 'stock.plain')
        updated = bytearray(package.file_bytes)
        changed = []
        for export in package.exports:
            name = package.resolve_name(export.object_name)
            if name not in MOVIES or package.export_class_name(export) != 'SwfMovie': continue
            at, original = movie(package, export)
            patched = hook_movie(build_current_ticker.patch(original), modules[0], production=True)
            if len(patched) != len(original): raise ValueError('Movie allocation changed')
            updated[at:at + len(original)] = patched
            changed.append(name)
        if sorted(changed) != sorted(MOVIES): raise ValueError('The expected shell movies changed')
        native_avatar.write_package(source, output, updated, provider)
        editor.unpack_package(str(output), str(work / 'verified.plain'), provider)
        if (work / 'verified.plain').read_bytes() != updated:
            raise ValueError('The updated shell failed exact package roundtrip verification')
    print('PASS: updated stock revision; three banner/preset movies; original export allocations and all unrelated bytes retained')
    print('output_sha256=' + hashlib.sha256(output.read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--bridge', type=Path, default=ROOT / 'assets/tools/menu-ticker/GFxShell_SF.current.upk')
    parser.add_argument('--keys', type=Path, default=ROOT / 'assets/tools/custom-textures/keys.txt')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    build(args.input, args.bridge, args.keys, args.output)
