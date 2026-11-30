import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

source = Path(sys.argv[1])
keys = Path(sys.argv[2])
with tempfile.TemporaryDirectory(prefix="rs_arena_inspect_") as folder:
    _plain, package, _provider, _key, encrypted = editor.resolve_input_package(
        source, Path(folder), keys
    )
    terms = ("boost", "pickup", "stream", "stinger", "world", "level", "persistent")
    names = [entry.name for entry in package.names
             if any(term in entry.name.lower() for term in terms)]
    imports = []
    for index, _entry in enumerate(package.imports):
        path = package.resolve_object_path(-(index + 1))
        if any(term in path.lower() for term in terms):
            imports.append(path)
    exports = []
    for index, entry in enumerate(package.exports):
        path = package.resolve_object_path(index + 1)
        class_path = package.resolve_object_path(entry.class_index)
        if any(term in (path + " " + class_path).lower() for term in terms):
            exports.append({"index": index + 1, "path": path, "class": class_path,
                            "size": entry.serial_size})
    print(json.dumps({"file": source.name, "encrypted": encrypted,
                      "names": names, "imports": imports, "exports": exports}, indent=2))
