"""Local season-reward display patch. Never writes the input package."""
from pathlib import Path
import argparse
import struct
import tempfile
import sys
import zlib

if not getattr(sys, 'frozen', False):
    root = Path(__file__).resolve().parents[2]
    sys.path[:0] = [str(root / 'tools/CarColorsRuntime'), str(root / 'tools/menu-ticker-runtime')]
import abclib
import rl_upk_editor as editor

def reward_abc_range(movie):
    # Titles and Instant Suite prepend their own ABCs. Locate the real reward
    # class rather than assuming the first ABC is always the game's library.
    if movie[:3]!=b'GFX':raise ValueError('Expected an uncompressed GFX movie')
    offset=8+(5+(movie[8]>>3)*4+7)//8+4
    matches=[]
    while offset+2<=len(movie):
        header=struct.unpack_from('<H',movie,offset)[0];offset+=2
        kind=header>>6;size=header&63
        if size==63:
            size=struct.unpack_from('<I',movie,offset)[0];offset+=4
        end=offset+size
        if end>len(movie):raise ValueError('Invalid reward movie tag')
        if kind==82:
            start=movie.index(0,offset+4,end)+1
            if abclib.locate(movie[start:end],'SeasonReward','Level',static=True)['target'] is not None:
                matches.append((start,end))
        if kind==0:break
        offset=end
    if len(matches)!=1:raise ValueError('Missing or ambiguous reward display')
    return matches[0]


def patch_movie(movie, level, wins=None):
    if not 0 <= level <= 8 and not (level == -1 and wins is not None):
        raise ValueError('Reward level must be between 0 and 8')
    if wins is not None and not 0 <= wins <= 10:
        raise ValueError('Reward wins must be between 0 and 10')
    if movie[:3] in (b'CFX', b'CWS'):
        plain = (b'GFX' if movie[:3] == b'CFX' else b'FWS') + movie[3:8] + zlib.decompress(movie[8:])
        if len(plain) != struct.unpack_from('<I', movie, 4)[0]:
            raise ValueError('Invalid compressed movie length')
        patched = patch_movie(plain, level, wins)
        payload = min((zlib.compress(patched[8:], n) for n in range(1, 10)), key=len)
        if len(payload) > len(movie) - 8:
            raise ValueError('Compressed reward movie exceeds its reserved space')
        return movie[:8] + payload + bytes(len(movie) - 8 - len(payload))
    if movie[:3] == b'FWS':
        return b'FWS' + patch_movie(b'GFX' + movie[3:], level, wins)[3:]
    start, end = reward_abc_range(movie)
    abc = movie[start:end]
    result = movie
    for name, value in [('Level', level if level >= 0 else None), ('Wins', wins)]:
        if value is not None:
            result = patch_getter(result, start, end, name, value)
    return result


def patch_getter(movie, start, end, name, value):
    abc = movie[start:end]
    info = abclib.locate(abc, 'SeasonReward', name, static=True)
    if info['target'] is None:
        raise ValueError('Unsupported reward display')
    _, length, offset = info['bodies'][info['target']]
    code = abc[offset:offset + length]
    # Keep the real init() call, so subscriptions and all other reward fields
    # retain their native behavior. Only replace this display getter's result.
    reader = abclib.R(code)
    if reader.u8() != 0xd0 or reader.u8() != 0x30 or reader.u8() != 0x5d:
        raise ValueError('Unsupported reward getter')
    method = reader.u30()
    if info['multinames'][method] != 'init' or reader.u8() != 0x4f or reader.u30() != method or reader.u30() != 0:
        raise ValueError('Unsupported reward initializer')
    prefix = reader.i
    if length < prefix + 3 or code[-1] != 0x48:
        raise ValueError('Unsupported reward return')
    result = bytearray(movie)
    replacement = code[:prefix] + b'\x02' * (length - prefix - 3) + bytes((0x24, value, 0x48))
    result[start + offset:start + offset + length] = replacement
    assert len(result) == len(movie)
    return bytes(result)


def patch_package(source, output, keys, level, wins=None, movie_transform=None):
    if source.resolve() == output.resolve():
        raise ValueError('A separate staged output is required')
    provider = editor.DecryptionProvider(str(keys))
    with tempfile.TemporaryDirectory(prefix='RocketSwap-reward-') as temp:
        decrypted = Path(temp) / 'input.upk'
        editor.unpack_package(str(source), str(decrypted), provider)
        package = editor.parse_decrypted_package(decrypted)
        exports = [e for e in package.exports if package.resolve_name(e.object_name) == 'CodeLibrary'
                   and package.export_class_name(e) == 'SwfMovie']
        if len(exports) != 1:
            raise ValueError('Unsupported code library')
        export = exports[0]
        prop = next(p for p in editor.parse_serialized_properties(package, export, None) if p.name == 'RawData')
        pos = export.serial_offset + prop.value_offset
        size = struct.unpack_from('<i', package.file_bytes, pos)[0]
        if size + 4 != prop.size:
            raise ValueError('Invalid movie size')
        original_movie = package.file_bytes[pos + 4:pos + 4 + size]
        movie = movie_transform(original_movie) if movie_transform else patch_movie(original_movie, level, wins)
        modified = bytearray(package.file_bytes)
        modified[pos + 4:pos + 4 + size] = movie
        summary, meta, encrypted_header, key = editor.find_valid_key(source, provider)
        plain_header = editor.DecryptionProvider.decrypt_ecb(key, encrypted_header)
        chunks, entry_size = editor.parse_rl_compressed_chunks(plain_header, meta.compressed_chunks_offset,
            package_size=source.stat().st_size, expected_uncompressed_offset=summary.depends_offset, return_entry_size=True)
        result = bytearray(source.read_bytes())
        updated_header = bytearray(plain_header)
        relocating = False
        for index, chunk in enumerate(chunks):
            first, last = chunk.uncompressed_offset, chunk.uncompressed_offset + chunk.uncompressed_size
            unchanged = modified[first:last] == package.file_bytes[first:last]
            if unchanged and not relocating:
                continue
            compressed = bytes(result[chunk.compressed_offset:chunk.compressed_offset + chunk.compressed_size]) if unchanged else min((editor.compress_chunk_payload(bytes(modified[first:last]), level=n) for n in range(1, 10)), key=len)
            if relocating or len(compressed) > chunk.compressed_size:
                relocating = True
                # Preserve every summary field and the encrypted header's size.
                # Relocate only this chunk, retaining unused original bytes.
                entry = meta.compressed_chunks_offset + 4 + index * entry_size
                struct.pack_into('<q', updated_header, entry + 12, len(result))
                struct.pack_into('<i', updated_header, entry + 20, len(compressed))
                result.extend(compressed)
            else:
                result[chunk.compressed_offset:chunk.compressed_offset + chunk.compressed_size] = compressed + bytes(chunk.compressed_size - len(compressed))
        result[summary.name_offset:summary.name_offset + len(encrypted_header)] = editor.DecryptionProvider.encrypt_ecb(key, bytes(updated_header))
        if result[:summary.name_offset] != source.read_bytes()[:summary.name_offset]:
            raise ValueError('Package startup metadata changed')
        staged = Path(temp) / 'patched.upk'
        staged.write_bytes(result)
        verified = Path(temp) / 'verified.upk'
        editor.unpack_package(str(staged), str(verified), provider)
        verified_bytes = verified.read_bytes()
        expected = bytearray(modified)
        table_start = summary.name_offset + meta.compressed_chunks_offset
        table_end = table_start + 4 + entry_size * len(chunks)
        # Chunk data begins at depends_offset and overwrites the serialized
        # compression table in the logical decrypted image.
        retained_end = min(table_end, summary.depends_offset)
        if retained_end > table_start:
            expected[table_start:retained_end] = updated_header[meta.compressed_chunks_offset:meta.compressed_chunks_offset + retained_end - table_start]
        if verified_bytes != expected:
            raise ValueError('Reward package verification failed')
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--keys', type=Path, required=True)
    parser.add_argument('--level', type=int, choices=range(-1, 9), required=True)
    parser.add_argument('--wins', type=int, choices=range(11))
    args = parser.parse_args()
    try:
        patch_package(args.input, args.output, args.keys, args.level, args.wins)
    except Exception:
        print('Season reward display could not be prepared for this game version.', file=sys.stderr)
        raise SystemExit(1)
