"""Read painted chunks with the source's record width, without auto-detecting output.

Usage: python tools/test-painted-package-layout.py PRISTINE PAINTED
"""
import io
from pathlib import Path
import struct
import sys

root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / 'tools/custom-texture-runtime/Backend'))
import rl_upk_editor as upk

source, output = map(Path, sys.argv[1:])
provider = upk.DecryptionProvider(root / 'assets/tools/swapper/keys.txt')
source_summary, source_meta, source_encrypted, source_key = upk.find_valid_key(source, provider)
source_plain = provider.decrypt_ecb(source_key, source_encrypted)
source_chunks, width = upk.parse_rl_compressed_chunks(source_plain, source_meta.compressed_chunks_offset, return_entry_size=True)
summary, meta, encrypted, key = upk.find_valid_key(output, provider)
assert key == source_key
plain = provider.decrypt_ecb(key, encrypted)
chunks, padding = upk._parse_rl_compressed_chunks_candidate(
    plain, meta.compressed_chunks_offset, width,
    package_size=output.stat().st_size, expected_uncompressed_offset=summary.depends_offset)
assert len(chunks) == len(source_chunks)
assert meta.last_block_size == source_meta.last_block_size
assert chunks[0].compressed_offset == summary.total_header_size
source_gap = source.read_bytes()[source_summary.name_offset + len(source_encrypted):source_chunks[0].compressed_offset]
data = output.read_bytes()
gap = data[summary.name_offset + len(encrypted):chunks[0].compressed_offset]
assert gap == source_gap
assert meta.garbage_size == len(gap) + padding
for chunk in chunks:
    payload = data[chunk.compressed_offset:chunk.compressed_offset + chunk.compressed_size]
    restored = upk.decompress_chunk_payload(payload, chunk.uncompressed_size)
    assert len(restored) == chunk.uncompressed_size
print(f'PASS: {output.name}: strict {width}-byte source format, {len(chunks)} valid chunks, exact header gap and AES alignment.')
