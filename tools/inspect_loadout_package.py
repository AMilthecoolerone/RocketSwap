#!/usr/bin/env python3
"""Read-only inventory/loadout symbol inventory for an installed RL UPK."""

import json
import shutil
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor


source = Path(sys.argv[1])
keys = Path(sys.argv[2])
terms = tuple(value.lower() for value in (
    "staticdataloadoutoverride", "overrideloadout", "onloadoutssetinternal",
    "updateassetloadout", "refreshloadoutforplayer", "handlecarrespawned",
    "updateteamloadout", "productsloadoutget", "productsdebugaddproducts",
    "correctloadoutdata", "validateloadout", "productequipprofile"
))

with tempfile.TemporaryDirectory(prefix="rs_loadout_inspect_") as folder:
    plain, package, _provider, _key, encrypted = editor.resolve_input_package(
        source, Path(folder), keys
    )
    if len(sys.argv) > 3:
        output = Path(sys.argv[3])
        output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(plain, output)
    names = sorted({entry.name for entry in package.names
                    if any(term in entry.name.lower() for term in terms)})
    imports = sorted({package.resolve_object_path(-(index + 1))
                      for index in range(len(package.imports))
                      if any(term in package.resolve_object_path(-(index + 1)).lower()
                             for term in terms)})
    exports = []
    for index, entry in enumerate(package.exports):
        path = package.resolve_object_path(index + 1)
        class_path = package.resolve_object_path(entry.class_index)
        if any(term in (path + " " + class_path).lower() for term in terms):
            exports.append({"index": index + 1, "path": path, "class": class_path,
                            "size": entry.serial_size, "offset": entry.serial_offset})
    references = []
    for name_entry in package.names:
        if not any(term in name_entry.name.lower() for term in terms):
            continue
        needle = struct.pack("<ii", name_entry.index, 0)
        for index, entry in enumerate(package.exports):
            raw = package.object_data(entry)
            start = 0
            while True:
                found = raw.find(needle, start)
                if found < 0:
                    break
                references.append({"name": name_entry.name, "export": index + 1,
                                   "path": package.resolve_object_path(index + 1),
                                   "class": package.resolve_object_path(entry.class_index),
                                   "relativeOffset": found})
                start = found + len(needle)
    print(json.dumps({"file": source.name, "encrypted": encrypted,
                      "names": names, "imports": imports, "exports": exports,
                      "references": references}, indent=2))
