"""Read installed packages without changing them; inventory native cosmetic hooks."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/custom-texture-runtime/Backend"))
import rl_upk_editor as editor

PACKAGES = ("TAGame.upk", "GFxShell_SF.upk", "Startup.upk",
            "GFX_StartMenu_SF.upk", "GFX_PlayMenuV4_SF.upk")
TERMS = re.compile(r"avatar|profilepic|underglow|pointlight|carcomponent.*light|light.*car", re.I)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, required=True, help="CookedPCConsole folder")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    report = {"readOnly": True, "packages": []}
    for name in PACKAGES:
        source = args.game / name
        before = hashlib.sha256(source.read_bytes()).hexdigest()
        with tempfile.TemporaryDirectory(prefix="rs-cosmetics-", dir=args.output) as folder:
            plain, package, _, _, encrypted = editor.resolve_input_package(
                source, Path(folder), ROOT / "assets/tools/custom-textures")
            entry = {"file": name, "sha256": before, "encrypted": encrypted,
                     "names": [n.name for n in package.names if TERMS.search(n.name)],
                     "exports": [], "movies": []}
            for i, item in enumerate(package.exports, 1):
                path = package.resolve_object_path(i)
                kind = package.export_class_name(item)
                if TERMS.search(path):
                    entry["exports"].append({"index": i, "path": path,
                                             "class": kind, "size": item.serial_size})
                if kind != "SwfMovie":
                    continue
                properties = editor.parse_serialized_properties(package, item, None)
                rawdata = next((p for p in properties if p.name == "RawData"), None)
                if rawdata is None:
                    continue
                start = item.serial_offset + rawdata.value_offset
                raw = package.file_bytes[start:start + rawdata.size]
                count = struct.unpack_from("<i", raw)[0]
                movie = raw[4:]
                if count != len(movie):
                    raise ValueError(f"{name}:{path}: movie length mismatch")
                safe = re.sub(r"[^a-zA-Z0-9_-]", "_", path)
                target = args.output / (source.stem + "-" + safe + ".gfx")
                target.write_bytes(movie)
                body = zlib.decompress(movie[8:]) if movie[:3] in (b"CFX", b"CWS") else movie[8:]
                strings = [m.decode("ascii") for m in re.findall(rb"[\x20-\x7e]{4,}", body)]
                entry["movies"].append({"path": path, "file": target.name,
                                         "symbols": [s for s in strings if TERMS.search(s)]})
            report["packages"].append(entry)
        if hashlib.sha256(source.read_bytes()).hexdigest() != before:
            raise RuntimeError(f"The installed {name} changed during inspection")
        (args.output / "inventory.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(f"{name}: {len(entry['exports'])} matching exports, {len(entry['movies'])} movies", flush=True)


if __name__ == "__main__":
    main()
