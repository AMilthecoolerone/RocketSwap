from __future__ import annotations

import argparse
import hashlib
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


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def replace_export_property(editor, package, export, prop, value: bytes) -> bytes:
    if prop.tag_type != "ArrayProperty":
        raise ValueError(f"Expected RawData to be ArrayProperty, got {prop.tag_type}")

    old_size = prop.size
    new_size = len(value)
    delta = new_size - old_size
    value_start = export.serial_offset + prop.value_offset
    value_end = value_start + old_size

    data = bytearray()
    data += package.file_bytes[:value_start]
    data += value
    data += package.file_bytes[value_end:]

    export_entries = editor.get_export_entry_offsets(package)
    export_entry = export_entries[export.table_index]
    editor.patch_i32_le(data, export.serial_offset + prop.tag_offset + 16, new_size)
    editor.patch_i32_le(data, export_entry + 32, export.serial_size + delta)

    for index, other in enumerate(package.exports):
        if index != export.table_index and other.serial_offset > export.serial_offset:
            editor.patch_i64_le(data, export_entries[index] + 36, other.serial_offset + delta)
    return bytes(data)


def main() -> int:
    parser = argparse.ArgumentParser(description="Build a RocketSwap main-menu ticker package.")
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--gfx", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--keys", default=ROOT / "assets" / "tools" / "custom-textures" / "keys.txt", type=Path)
    parser.add_argument("--work", default=Path(__file__).resolve().parent / "work" / "package", type=Path)
    args = parser.parse_args()

    editor = load_editor()
    args.work.mkdir(parents=True, exist_ok=True)
    decrypted = args.work / "GFX_MainMenu_SF.decrypted.upk"
    editor.unpack_package(str(args.input), str(decrypted), editor.DecryptionProvider(str(args.keys)))
    package = editor.parse_decrypted_package(decrypted)

    candidates = [
        exp for exp in package.exports
        if package.resolve_name(exp.object_name) == "MainMenu" and package.export_class_name(exp) == "SwfMovie"
    ]
    if len(candidates) != 1:
        raise ValueError(f"Expected one MainMenu SwfMovie export, found {len(candidates)}")
    export = candidates[0]
    properties = editor.parse_serialized_properties(package, export, None)
    raw_data = [prop for prop in properties if prop.name == "RawData"]
    if len(raw_data) != 1:
        raise ValueError(f"Expected one RawData property, found {len(raw_data)}")

    gfx = args.gfx.read_bytes()
    if gfx[:3] not in (b"GFX", b"FWS", b"CWS", b"ZWS"):
        raise ValueError("Replacement is not a recognizable GFX/SWF file")
    value = struct.pack("<i", len(gfx)) + gfx
    modified = replace_export_property(editor, package, export, raw_data[0], value)
    parsed_modified = editor.parse_decrypted_package_bytes(decrypted, modified)
    original_errors = {
        message for level, message in editor.verify_package(package) if level == "ERROR"
    }
    modified_errors = {
        message for level, message in editor.verify_package(parsed_modified) if level == "ERROR"
    }
    new_errors = modified_errors - original_errors
    if new_errors:
        raise ValueError("Modified package verification failed: " + "; ".join(sorted(new_errors)))

    args.output.parent.mkdir(parents=True, exist_ok=True)
    provider = editor.DecryptionProvider(str(args.keys))
    editor.build_reencrypted_package(args.input, modified, provider, args.output)

    verify_decrypted = args.work / "GFX_MainMenu_SF.verify.upk"
    editor.unpack_package(str(args.output), str(verify_decrypted), provider)
    verified = editor.parse_decrypted_package(verify_decrypted)
    verify_export = next(
        exp for exp in verified.exports
        if verified.resolve_name(exp.object_name) == "MainMenu" and verified.export_class_name(exp) == "SwfMovie"
    )
    verify_prop = next(prop for prop in editor.parse_serialized_properties(verified, verify_export, None) if prop.name == "RawData")
    stored = verified.file_bytes[
        verify_export.serial_offset + verify_prop.value_offset:
        verify_export.serial_offset + verify_prop.value_offset + verify_prop.size
    ]
    stored_count = struct.unpack("<i", stored[:4])[0]
    if stored_count != len(gfx) or stored[4:] != gfx:
        raise ValueError("Re-encrypted package did not preserve the patched GFX bytes")

    print(f"input_sha256={sha256(args.input)}")
    print(f"output_sha256={sha256(args.output)}")
    print(f"gfx_bytes={len(gfx)}")
    print(f"package={args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
