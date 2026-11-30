from __future__ import annotations

import argparse
import importlib.util
import struct
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
EDITOR_PATH = ROOT / "tools" / "custom-texture-runtime" / "Backend" / "rl_upk_editor.py"


def load_editor():
    spec = importlib.util.spec_from_file_location("rl_upk_editor", EDITOR_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {EDITOR_PATH}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Patch the menu movie while preserving the original encrypted UPK container and chunk table."
    )
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--gfx", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--object", default="MainMenu")
    parser.add_argument(
        "--keys",
        default=ROOT / "assets" / "tools" / "custom-textures" / "keys.txt",
        type=Path,
    )
    parser.add_argument(
        "--work",
        default=Path(__file__).resolve().parent / "work" / "inplace",
        type=Path,
    )
    args = parser.parse_args()

    editor = load_editor()
    provider = editor.DecryptionProvider(str(args.keys))
    args.work.mkdir(parents=True, exist_ok=True)
    decrypted_path = args.work / f"{args.input.stem}.decrypted.upk"
    editor.unpack_package(str(args.input), str(decrypted_path), provider)
    package = editor.parse_decrypted_package(decrypted_path)

    export = next(
        item
        for item in package.exports
        if package.resolve_name(item.object_name) == args.object
        and package.export_class_name(item) == "SwfMovie"
    )
    prop = next(
        item
        for item in editor.parse_serialized_properties(package, export, None)
        if item.name == "RawData"
    )
    value_start = export.serial_offset + prop.value_offset
    stored_size = struct.unpack_from("<i", package.file_bytes, value_start)[0]
    gfx = args.gfx.read_bytes()
    if len(gfx) != stored_size or prop.size != stored_size + 4:
        raise ValueError(
            f"In-place patch requires the movie to stay exactly {stored_size} bytes; got {len(gfx)}"
        )

    modified = bytearray(package.file_bytes)
    movie_start = value_start + 4
    movie_end = movie_start + stored_size
    modified[movie_start:movie_end] = gfx

    summary, meta, encrypted_header, key = editor.find_valid_key(args.input, provider)
    plain_header = editor.DecryptionProvider.decrypt_ecb(key, encrypted_header)
    chunks = editor.parse_rl_compressed_chunks(
        plain_header,
        meta.compressed_chunks_offset,
        package_size=args.input.stat().st_size,
        expected_uncompressed_offset=summary.depends_offset,
    )

    output = bytearray(args.input.read_bytes())
    changed_chunks = 0
    for index, chunk in enumerate(chunks):
        start = chunk.uncompressed_offset
        end = start + chunk.uncompressed_size
        original_plain = package.file_bytes[start:end]
        changed_plain = bytes(modified[start:end])
        if original_plain == changed_plain:
            continue
        changed_chunks += 1
        candidates = [
            editor.compress_chunk_payload(changed_plain, level=level)
            for level in range(1, 10)
        ]
        payload = min(candidates, key=len)
        if len(payload) > chunk.compressed_size:
            raise ValueError(
                f"Changed chunk {index} needs {len(payload)} bytes but the original slot has "
                f"only {chunk.compressed_size}"
            )
        payload += bytes(chunk.compressed_size - len(payload))
        output[chunk.compressed_offset : chunk.compressed_offset + chunk.compressed_size] = payload
        print(
            f"chunk={index} uncompressed={chunk.uncompressed_size} "
            f"compressed={len(payload.rstrip(bytes(1)))} slot={chunk.compressed_size}"
        )

    if changed_chunks == 0:
        raise ValueError("The replacement movie is identical to the original")
    if len(output) != args.input.stat().st_size:
        raise AssertionError("In-place patch changed package length")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(output)

    verify_decrypted = args.work / f"{args.input.stem}.verify.upk"
    editor.unpack_package(str(args.output), str(verify_decrypted), provider)
    verified = editor.parse_decrypted_package(verify_decrypted)
    verify_export = next(
        item
        for item in verified.exports
        if verified.resolve_name(item.object_name) == args.object
        and verified.export_class_name(item) == "SwfMovie"
    )
    verify_prop = next(
        item
        for item in editor.parse_serialized_properties(verified, verify_export, None)
        if item.name == "RawData"
    )
    verify_start = verify_export.serial_offset + verify_prop.value_offset
    verify_size = struct.unpack_from("<i", verified.file_bytes, verify_start)[0]
    if verify_size != len(gfx) or verified.file_bytes[verify_start + 4 : verify_start + 4 + verify_size] != gfx:
        raise ValueError("Final package verification did not recover the replacement movie")
    print(f"changed_chunks={changed_chunks}")
    print(f"package_bytes={len(output)}")
    print(f"output={args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
