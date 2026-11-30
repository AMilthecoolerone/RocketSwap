"""Integration test using a separate package copy; never writes the installed game."""
from pathlib import Path
import argparse
import tempfile
import hashlib
import subprocess
import rocketswap_car_colors_patcher as p

parser = argparse.ArgumentParser()
parser.add_argument("source", type=Path)
parser.add_argument("--helper", type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
keys = root / "assets/tools/custom-textures"

def apply(source, output, colors, backup, restore):
    if not args.helper:
        return p.apply_arena_colors(source, output, [p.parse_color(c) for c in colors], keys, backup, restore)
    command = [str(args.helper.resolve()), "--input", str(source), "--output", str(output),
               "--keys-dir", str(keys), "--arena-backup", str(backup)]
    command += ["--arena-restore-stock"] if restore else ["--arena-blue", colors[0], "--arena-orange", colors[1]]
    subprocess.run(command, check=True, timeout=120, capture_output=True)

def snapshot(source, work):
    _, package, _, _, _ = p.editor.resolve_input_package(source, work, keys)
    return {package.resolve_object_path(e.table_index + 1):
            hashlib.sha256(package.object_data(e)).hexdigest() for e in package.exports}

with tempfile.TemporaryDirectory(prefix="RS-arena-roundtrip-") as directory:
    temp = Path(directory)
    before = snapshot(args.source, temp / "before")
    backup = temp / "original.json"
    first, second, restored = [temp / name for name in ("first.upk", "second.upk", "restored.upk")]
    apply(args.source, first, ["ff00ff", "00ffff"], backup, False)
    apply(first, second, ["ffff00"] * 2, backup, False)
    changed = snapshot(second, temp / "changed")
    expected = set(p.ARENA_TARGETS + p.ARENA_LOOKUP_TARGETS + p.ARENA_CAR_COLOR_TARGETS)
    actual = {name for name in before if before[name] != changed[name]}
    assert actual == expected, actual
    apply(second, restored, [], backup, True)
    after = snapshot(restored, temp / "after")
    differences = [name for name in before if before[name] != after[name]]
    assert not differences, differences
    print(f"PASS: two color changes; exact restoration of all {len(before)} export payloads; unrelated exports untouched.")
