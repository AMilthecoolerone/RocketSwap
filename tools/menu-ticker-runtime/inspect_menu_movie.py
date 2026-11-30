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
    parser = argparse.ArgumentParser()
    parser.add_argument("packages", nargs="+", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--all", action="store_true", help="Extract every SwfMovie export")
    parser.add_argument(
        "--keys",
        default=ROOT / "assets" / "tools" / "custom-textures" / "keys.txt",
        type=Path,
    )
    args = parser.parse_args()
    editor = load_editor()
    provider = editor.DecryptionProvider(str(args.keys))
    args.output.mkdir(parents=True, exist_ok=True)

    for index, source in enumerate(args.packages):
        stem = f"{index}-{source.stem}"
        decrypted = args.output / f"{stem}.decrypted.upk"
        editor.unpack_package(str(source), str(decrypted), provider)
        package = editor.parse_decrypted_package(decrypted)
        exports = [
            item
            for item in package.exports
            if package.export_class_name(item) == "SwfMovie"
            and (args.all or package.resolve_name(item.object_name) == "MainMenu")
        ]
        if not exports:
            raise ValueError(f"{source}: no matching SwfMovie exports")
        for export in exports:
            object_name = package.resolve_name(export.object_name)
            props = editor.parse_serialized_properties(package, export, None)
            prop = next((item for item in props if item.name == "RawData"), None)
            if prop is None:
                print(f"{source}\n  object={object_name}\n  skipped=no RawData property")
                continue
            start = export.serial_offset + prop.value_offset
            raw = package.file_bytes[start : start + prop.size]
            count = struct.unpack_from("<i", raw)[0]
            movie = raw[4:]
            if count != len(movie):
                raise ValueError(f"{source}:{object_name}: RawData count mismatch")
            safe_name = "".join(char if char.isalnum() or char in "-_" else "_" for char in object_name)
            output = args.output / f"{stem}-{safe_name}.gfx"
            output.write_bytes(movie)
            print(f"{source}\n  object={object_name}\n  package={source.stat().st_size}\n  movie={len(movie)}\n  signature={movie[:8]!r}\n  output={output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
