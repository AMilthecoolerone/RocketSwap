import base64
import importlib.util
import struct
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
EDITOR_PATHS = (
    REPO_ROOT / "tools" / "custom-texture-runtime" / "Backend" / "rl_upk_editor.py",
    REPO_ROOT / "tools" / "CarColorsRuntime" / "rl_upk_editor.py",
)


def _load_editor(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def _make_synthetic_upk(editor, key: bytes, body: bytes):
    folder_name = b"None\x00"
    summary_prefix = bytearray()
    summary_prefix += struct.pack("<I", 0x9E2A83C1)
    summary_prefix += struct.pack("<HH", 868, 32)
    total_header_size_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    summary_prefix += struct.pack("<i", len(folder_name)) + folder_name
    summary_prefix += struct.pack("<I", editor.PKG_COOKED)
    name_count_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    name_offset_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    summary_prefix += struct.pack("<i", 0)
    export_offset_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    summary_prefix += struct.pack("<i", 0)
    import_offset_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    depends_offset_pos = len(summary_prefix)
    summary_prefix += struct.pack("<i", 0)
    summary_prefix += struct.pack("<iiii", 0, 0, 0, 0)
    summary_prefix += b"\x00" * 16
    summary_prefix += struct.pack("<i", 0)
    summary_prefix += struct.pack("<III", 0, 0, 1)
    summary_prefix += struct.pack("<iiii", 0, 0, 0, 0)
    meta_offset = len(summary_prefix)
    summary_prefix += struct.pack("<iii", 0, 0, 0)
    name_offset = len(summary_prefix)

    header_body = b"\x00" * 16
    depends_offset = name_offset + len(header_body)
    chunk_table_offset = depends_offset - name_offset

    payload = editor.compress_chunk_payload(body)
    uncompressed_image = bytearray(summary_prefix) + header_body + body
    struct.pack_into("<i", uncompressed_image, total_header_size_pos, depends_offset)
    struct.pack_into("<i", uncompressed_image, name_offset_pos, name_offset)
    struct.pack_into("<i", uncompressed_image, export_offset_pos, depends_offset)
    struct.pack_into("<i", uncompressed_image, import_offset_pos, depends_offset)
    struct.pack_into("<i", uncompressed_image, depends_offset_pos, depends_offset)

    chunk_entry = editor.FCompressedChunk(
        uncompressed_offset=depends_offset,
        uncompressed_size=len(body),
        compressed_offset=0,
        compressed_size=len(payload),
    )
    chunk_table = editor.serialize_rl_chunk_table([chunk_entry], 24)
    header_plain_len = ((chunk_table_offset + max(len(chunk_table), 32) + 15) // 16) * 16
    first_chunk_pos = name_offset + header_plain_len
    chunk_entry.compressed_offset = first_chunk_pos
    chunk_table = editor.serialize_rl_chunk_table([chunk_entry], 24)

    header_plain = bytearray(header_plain_len)
    header_plain[:len(header_body)] = header_body
    header_plain[chunk_table_offset:chunk_table_offset + len(chunk_table)] = chunk_table
    encrypted_header = editor.DecryptionProvider.encrypt_ecb(key, bytes(header_plain))

    encrypted_prefix = bytearray(uncompressed_image[:name_offset])
    struct.pack_into("<i", encrypted_prefix, total_header_size_pos, first_chunk_pos)
    struct.pack_into("<iii", encrypted_prefix, meta_offset, 0, chunk_table_offset, len(body))

    return bytes(encrypted_prefix + encrypted_header + payload), bytes(uncompressed_image)


class ReencryptOverrideKeyTests(unittest.TestCase):
    def test_override_key_decrypts_source_with_valid_key_and_encrypts_output_with_override_key(self):
        key_a = b"A" * 32
        key_b = b"B" * 32
        for idx, editor_path in enumerate(EDITOR_PATHS):
            with self.subTest(editor=str(editor_path.relative_to(REPO_ROOT))):
                editor = _load_editor(editor_path, f"rl_upk_editor_{idx}")
                with tempfile.TemporaryDirectory() as td:
                    root = Path(td)
                    keys_file = root / "keys.txt"
                    keys_file.write_text(
                        f"{base64.b64encode(key_a).decode()}\n{base64.b64encode(key_b).decode()}\n",
                        encoding="utf-8",
                    )
                    provider = editor.DecryptionProvider(str(keys_file))

                    orig_upk, plain_bytes = _make_synthetic_upk(editor, key_a, b"RocketSwapBodyPayload" * 8)
                    src = root / "source.upk"
                    dst = root / "reencrypted.upk"
                    src.write_bytes(orig_upk)

                    editor.build_reencrypted_package(src, plain_bytes, provider, dst, override_key=key_b)

                    _, _, _, detected_key = editor.find_valid_key(dst, provider)
                    self.assertEqual(detected_key, key_b)

                    unpacked = root / "unpacked.upk"
                    editor.unpack_package(str(dst), str(unpacked), provider)
                    self.assertTrue(unpacked.read_bytes().endswith(b"RocketSwapBodyPayload" * 8))


if __name__ == "__main__":
    unittest.main()
