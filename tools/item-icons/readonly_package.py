"""Read v33/v34 thumbnail packages into a temporary decompressed copy.

Format facts: 12-byte nonces, AES-256 CTR with a 32-bit big-endian counter,
and 36-byte compressed-chunk records. No game package writer is provided.
"""
import io
import struct
from pathlib import Path
from Crypto.Cipher import AES


def read_package(source, work, keys_dir, editor):
    with source.open('rb') as stream:
        summary = editor.parse_file_summary(stream)
        if summary.licensee_version < 33:
            return editor.resolve_input_package(source, work, keys_dir)[1]
        metadata = editor.parse_file_compression_metadata(stream)
    raw = source.read_bytes()
    size = (summary.total_header_size - metadata.garbage_size - summary.name_offset + 15) & ~15
    if summary.name_offset < 12 or size < 16 or summary.name_offset + size > len(raw):
        raise ValueError('New thumbnail header is outside its package')
    if not 0 <= metadata.compressed_chunks_offset < size - 4:
        raise ValueError('New thumbnail chunk table is outside its header')
    nonce = raw[summary.name_offset-12:summary.name_offset]
    encrypted = raw[summary.name_offset:summary.name_offset+size]
    extra = bool(summary.package_flags & 0x800)
    provider = editor.DecryptionProvider(str(keys_dir / 'keys.txt'))
    for key in provider.decryption_keys:
        header = AES.new(key, AES.MODE_CTR, nonce=nonce, initial_value=0).decrypt(encrypted) if extra else editor.DecryptionProvider.decrypt_ecb(key, encrypted)
        count = struct.unpack_from('<i', header, metadata.compressed_chunks_offset)[0]
        end = metadata.compressed_chunks_offset + 4 + count * 36
        if not 1 <= count <= 256 or not 0 <= size - end < 16:
            continue
        chunks, nonces = [], []
        for index in range(count):
            offset = metadata.compressed_chunks_offset + 4 + index * 36
            values = struct.unpack_from('<qiqi', header, offset)
            chunks.append(editor.FCompressedChunk(*values))
            nonces.append(header[offset+24:offset+36])
        try:
            editor.validate_rl_compressed_chunks(chunks, package_size=len(raw), expected_uncompressed_offset=summary.depends_offset)
        except ValueError:
            continue
        expanded_size = chunks[-1].uncompressed_offset + chunks[-1].uncompressed_size
        if not 0 < expanded_size <= 128 * 1024 * 1024:
            raise ValueError('Thumbnail decompression exceeds the read-only limit')
        output = bytearray(expanded_size)
        output[:summary.name_offset] = raw[:summary.name_offset]
        output[summary.name_offset:summary.name_offset+size] = header
        for chunk, chunk_nonce in zip(chunks, nonces):
            payload = raw[chunk.compressed_offset:chunk.compressed_offset+chunk.compressed_size]
            if extra:
                payload = AES.new(key, AES.MODE_CTR, nonce=chunk_nonce, initial_value=0).decrypt(payload)
            decompressed = editor.decompress_chunk_payload(payload, chunk.uncompressed_size)
            output[chunk.uncompressed_offset:chunk.uncompressed_offset+chunk.uncompressed_size] = decompressed
        struct.pack_into('<I', output, summary.package_flags_flags_offset, summary.package_flags & ~editor.PKG_COOKED)
        struct.pack_into('<I', output, summary.compression_flags_offset, editor.COMPRESS_NONE)
        work.mkdir(parents=True, exist_ok=True)
        temporary = work / (source.stem + '-read-only.upk')
        temporary.write_bytes(output)
        return editor.parse_decrypted_package(temporary)
    raise ValueError('No matching key for this newer thumbnail package')
