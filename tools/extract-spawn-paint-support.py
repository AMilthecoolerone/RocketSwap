"""Read metallic spawn paints and per-product support from installed Rocket League assets.

Read-only for the game installation. A paint is listed only when an item's
asset explicitly includes its numeric PaintID.
"""

from __future__ import annotations

import csv
import json
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "CarColorsRuntime"))
import rl_upk_editor as editor  # noqa: E402

GAME = Path(r"C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole")
KEYS = ROOT / "assets" / "tools" / "custom-textures"
CATALOG = ROOT / "assets" / "catalog" / "items.tsv"
PAINTABILITY = ROOT / "assets" / "catalog" / "paintability.json"
OUTPUT = ROOT / "assets" / "catalog" / "spawn-paint-support.json"


def int_array(parsed, export, property_name: str) -> set[int]:
    for prop in editor.parse_serialized_properties(parsed, export, None):
        if prop.name != property_name or prop.tag_type != "ArrayProperty":
            continue
        raw = parsed.object_data(export)[prop.value_offset:prop.value_offset + prop.size]
        if len(raw) < 4:
            return set()
        count = struct.unpack_from("<i", raw)[0]
        if count < 0 or 4 + count * 4 != len(raw):
            return set()
        return set(struct.unpack_from(f"<{count}i", raw, 4))
    return set()


def main() -> None:
    installed = {path.name.casefold(): path for path in GAME.glob("*.upk")}
    paintable = json.loads(PAINTABILITY.read_text(encoding="utf-8"))["products"]
    rows = list(csv.reader(CATALOG.open(encoding="utf-8"), delimiter="\t"))
    by_package: dict[str, list[tuple[int, str]]] = {}
    for row in rows:
        if len(row) < 6 or not paintable.get(row[0]) or not row[4] or not row[5]:
            continue
        by_package.setdefault(row[4].casefold(), []).append((int(row[0]), row[5].casefold()))

    paint_db = installed.get("tagame.upk")
    if paint_db is None:
        raise FileNotFoundError("Installed TAGame.upk was not found")
    with tempfile.TemporaryDirectory(prefix="rs-paint-database-") as tmp:
        _, parsed, _, _, _ = editor.resolve_input_package(paint_db, Path(tmp), KEYS)
        database = next(e for e in parsed.exports if parsed.resolve_name(e.object_name) == "PaintDB"
                        and parsed.export_class_name(e) == "PaintDatabase_TA")
        props = editor.parse_serialized_properties(parsed, database, None)
        array = next(prop for prop in props if prop.name == "Paints")
        raw = parsed.object_data(database)[array.value_offset:array.value_offset + array.size]
        count = struct.unpack_from("<i", raw)[0]
        if count != 30:
            raise ValueError(f"Expected 30 game paint slots, found {count}")
        paints = []
        for paint_id in range(14, 19):
            reference = struct.unpack_from("<i", raw, 4 + paint_id * 4)[0]
            export = parsed.exports[reference - 1]
            properties = editor.parse_serialized_properties(parsed, export, None)
            label = next(prop.value for prop in properties if prop.name == "Label")
            color = next(prop for prop in properties if prop.name == "Colors")
            red, green, blue = struct.unpack_from("<fff", bytes.fromhex(color.raw_hex))
            rgb = "#" + "".join(f"{max(0, min(255, round(channel * 255))):02X}"
                                for channel in (red, green, blue))
            paints.append({"id": paint_id, "key": parsed.resolve_name(export.object_name),
                           "name": label, "rgb": rgb})

    products: dict[str, list[int]] = {}
    scanned = 0
    missing = 0
    for filename, entries in by_package.items():
        path = installed.get(filename)
        if path is None:
            missing += 1
            continue
        try:
            with tempfile.TemporaryDirectory(prefix="rs-item-paint-") as tmp:
                _, parsed, _, _, _ = editor.resolve_input_package(path, Path(tmp), KEYS)
                settings = []
                for index, export in enumerate(parsed.exports, 1):
                    export_class = parsed.export_class_name(export)
                    if export_class == "ProductAttribute_PaintSettings_TA":
                        support = int_array(parsed, export, "IncludePaintIDs")
                        support -= int_array(parsed, export, "UnsupportedPaints")
                        support &= set(range(14, 19))
                        settings.append((parsed.resolve_object_path(index).casefold(), support))
                for product_id, asset_path in entries:
                    matching = [(object_path, support) for object_path, support in settings
                                if object_path.startswith(asset_path + ".")]
                    if not matching:
                        continue
                    allowed = set.intersection(*(support for _, support in matching))
                    if allowed:
                        products[str(product_id)] = sorted(allowed)
        except Exception as exc:
            print(f"Skipped {path.name}: {exc}", file=sys.stderr)
        scanned += 1
        if scanned % 200 == 0:
            print(f"Scanned {scanned}/{len(by_package)} item packages", flush=True)

    output = {"source": "Installed Rocket League ProductPaint database and item PaintSettings",
              "paintCount": count, "paints": paints, "products": products}
    OUTPUT.write_text(json.dumps(output, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {len(paints)} paints and {len(products)} supported products; "
          f"scanned {scanned} packages, {missing} missing", flush=True)


if __name__ == "__main__":
    main()
