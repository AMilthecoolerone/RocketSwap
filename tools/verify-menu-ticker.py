"""Check the shipped banner's active callback in all supported menu revisions."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(root / 'tools/custom-texture-runtime/Backend'),
               str(root / 'tools/CarColorsRuntime'), str(root / 'tools/menu-ticker-runtime')]
import rl_upk_editor as editor
import rocketswap_custom_texture_injector as runtime
import abclib
from patch_menu_ticker_movie import doabc_range, write_u30
from finalize_discord_ad import MESSAGE
from patch_marquee_color import tags

assets = Path(sys.argv[1])
expected = {'GFxShell_SF.upk': '298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9',
            'GFxShell_SF.current.upk': '9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5',
            'GFxShell_SF.updated.upk': 'daa5cd5d3fbb823be0104ab8517347c90c310b0e94f46a3c849e3e351be99356',
            'GFxShell_SF.update60.upk': '34585783ac498de6ac6553d5fe2084959587d5b1d197e67fc5de0781a8647efa'}
workspace_temp=root/'build';workspace_temp.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=workspace_temp) as temporary:
    for name, digest in expected.items():
        source = assets / 'tools/menu-ticker' / name
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest, name
        _, package, *_ = runtime.resolve_with_optional_keys(source, Path(temporary) / name,
            assets / 'tools/swapper/keys.txt')
        export = next(value for value in package.exports if package.resolve_name(value.object_name) == 'CodeLibrary')
        prop = next(value for value in editor.parse_serialized_properties(package, export, None) if value.name == 'RawData')
        at = export.serial_offset + prop.value_offset
        length = struct.unpack_from('<i', package.file_bytes, at)[0]
        movie = package.file_bytes[at + 4:at + 4 + length]
        plain = b'GFX' + movie[3:8] + zlib.decompress(movie[8:]) if movie[:3] in (b'CFX', b'CWS') else movie
        modules=[]
        for kind,payload,end in tags(plain):
            if kind==82:
                start=plain.index(0,payload+4,end)+1
                module=plain[start:end];located=abclib.locate(module,'','')
                assert located['end']==len(module)
                modules.append((module,located))
        abc,info=next((module,located) for module,located in modules if any(cls=='ShellTaskBar' for cls,_ in located['instances']))
        method = next(method for cls, traits in info['instances'] if cls == 'ShellTaskBar'
            for method_name, kind, method in traits if method_name == 'onCommunityMotDChanged' and kind == 1)
        _, code_length, offset = info['bodies'][method]
        code = abc[offset:offset + code_length]
        message_index=next(i for i,s in enumerate(info['strings']) if s.encode()==MESSAGE)
        original_at=code.find(bytes.fromhex('d0 30') + b'\x02' * 9)
        assert 0<=original_at<40
        push = b'\x2c' + write_u30(message_index)
        assert code[original_at+11:original_at+11+len(push)] == push
        callback = info['multinames'].index('onCommunityMotDChanged')
        assert b'\xd0\x4f' + write_u30(callback) + b'\x00' in abc
        if name.endswith(('.current.upk', '.updated.upk', '.update60.upk')):
            bridge,bridge_info=next((module,located) for module,located in modules if any(cls=='ReadOnlyProbe' for cls,_ in located['classes']))
            assert 'RSP1|' in bridge_info['strings'] and 'RSPR1|' in bridge_info['strings']
            assert 'EXPORT' in bridge_info['strings'] and 'IMPORT' in bridge_info['strings']
            assert 'ReadOnlyProbe' in info['multinames'] and 'start' in info['multinames']
print('PASS: all packaged menu revisions contain the active Discord banner; current and updated revisions retain the preset bridge and startup callback.')
