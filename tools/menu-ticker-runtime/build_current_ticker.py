"""Build the ticker from an exact supported shell, preserving its own package."""
import argparse
import hashlib
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'RankRewardRuntime'))
import reward_level
import abclib
from patch_menu_ticker_movie import doabc_range, write_u30
from patch_marquee_color import tags
from finalize_discord_ad import MESSAGE

STOCK_HASH = '7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118'
CURRENT_STOCK_HASH = '10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c'


def patch(movie):
    if movie[:3] not in (b'GFX', b'FWS', b'CFX', b'CWS'):
        raise ValueError('Unsupported shell movie')
    body = zlib.decompress(movie[8:]) if movie[:3] in (b'CFX', b'CWS') else movie[8:]
    plain = bytearray(b'GFX' + movie[3:8] + body)
    start, end = doabc_range(plain)
    abc = bytearray(plain[start:end])
    info = abclib.locate(abc, 'ShellTaskBar', 'onCommunityMotDChanged')
    method = next(m for name, traits in info['instances'] if name == 'ShellTaskBar'
                  for name, kind, m in traits if name == 'onCommunityMotDChanged' and kind == 1)
    _, length, offset = info['bodies'][method]
    code = bytes(abc[offset:offset + length])
    if code[:4] != bytes.fromhex('d0 30 d0 66'):
        raise ValueError('Unsupported ticker source instructions')
    reader = abclib.R(code); reader.i = 4
    visible = reader.u30()
    if info['multinames'][visible] != 'visible' or code[reader.i:reader.i + 5] != bytes.fromhex('11 01 00 00 47'):
        raise ValueError('Unsupported ticker visibility guard')
    reader.i += 5
    guard_end = reader.i
    if code[reader.i] != 0x60: raise ValueError('Unsupported ticker community source')
    reader.i += 1; community = reader.u30()
    if code[reader.i] != 0x66: raise ValueError('Unsupported ticker message property')
    reader.i += 1; motd = reader.u30()
    if info['multinames'][community] != 'Community' or info['multinames'][motd] != 'MotD':
        raise ValueError('The ticker no longer reads the community message')
    source_end = reader.i
    # Same-size instruction edits: branches, stack limits and method sizes stay intact.
    abc[offset + 2:offset + guard_end] = b'\x02' * (guard_end - 2)
    push = b'\x2c' + write_u30(info['str_count'])
    if len(push) > source_end - guard_end: raise ValueError('The ticker constant does not fit its source instructions')
    abc[offset + guard_end:offset + source_end] = push + b'\x02' * (source_end - guard_end - len(push))
    def symbol(name):
        matches = [index for index, value in enumerate(info['multinames']) if value == name]
        if len(matches) != 1: raise ValueError('Ambiguous ticker symbol: ' + name)
        return matches[0]
    callback = symbol('onCommunityMotDChanged')
    register = symbol('registerOnMotDChanged')
    registration = b'\x60' + write_u30(community) + b'\xd0\x66' + write_u30(callback) + b'\x4f' + write_u30(register) + b'\x01'
    if abc.count(registration) != 1:
        raise ValueError('Unsupported ticker registration')
    at = abc.index(registration)
    direct = b'\xd0\x4f' + write_u30(callback) + b'\x00'
    abc[at:at + len(registration)] = direct + b'\x02' * (len(registration) - len(direct))
    # Append a constant instead of overwriting an unrelated game string.
    abc[info['sec_end']:info['sec_end']] = write_u30(len(MESSAGE)) + MESSAGE
    count_at = info['str_count_off']
    old_count = write_u30(info['str_count'])
    abc[count_at:count_at + len(old_count)] = write_u30(info['str_count'] + 1)
    checked = abclib.locate(abc, 'ShellTaskBar', 'onCommunityMotDChanged')
    if checked['end'] != len(abc) or checked['strings'][-1].encode() != MESSAGE:
        raise ValueError('Patched movie failed structural validation')
    # All other methods must be byte-identical, except the one registration edit.
    for index, (_, old_length, old_offset) in info['bodies'].items():
        _, new_length, new_offset = checked['bodies'][index]
        original = bytes(plain[start + old_offset:start + old_offset + old_length])
        updated = bytes(abc[new_offset:new_offset + new_length])
        if index != method:
            expected = original.replace(registration, direct + b'\x02' * (len(registration) - len(direct)))
            if updated != expected:
                raise ValueError('Unrelated movie method changed')
    payload, tag_end = next((p, e) for kind, p, e in tags(plain) if kind == 82)
    if struct.unpack_from('<I', plain, payload - 4)[0] != tag_end - payload:
        raise ValueError('Expected a long DoABC tag')
    struct.pack_into('<I', plain, payload - 4, tag_end - payload + len(abc) - (end - start))
    plain[start:end] = abc
    struct.pack_into('<I', plain, 4, len(plain))
    compressed = min((zlib.compress(plain[8:], n) for n in range(1, 10)), key=len)
    if len(compressed) > len(movie) - 8:
        raise ValueError('Patched movie exceeds reserved package space')
    return b'CFX' + movie[3:4] + struct.pack('<I', len(plain)) + compressed + bytes(len(movie) - 8 - len(compressed))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--keys', type=Path, required=True)
    args = parser.parse_args()
    if hashlib.sha256(args.input.read_bytes()).hexdigest() not in (STOCK_HASH, CURRENT_STOCK_HASH):
        raise ValueError('Unsupported stock shell; do not replace another game revision')
    reward_level.patch_package(args.input, args.output, args.keys, 0, movie_transform=patch)
    print('PASS: current stock shell, ticker-only movie edits, exact package round-trip verification')
    print('output_sha256=' + hashlib.sha256(args.output.read_bytes()).hexdigest())
