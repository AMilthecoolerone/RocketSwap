import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

keys = Path(sys.argv[1])
for raw_source in sys.argv[2:]:
    source = Path(raw_source)
    with tempfile.TemporaryDirectory(prefix="rs_boosts_") as folder:
        _plain, package, _provider, _key, _encrypted = editor.resolve_input_package(source, Path(folder), keys)
        actors = []
        for index, export in enumerate(package.exports):
            path = package.resolve_object_path(index + 1)
            cls = package.resolve_object_path(export.class_index)
            if cls.endswith("VehiclePickup_Boost_TA") and path.startswith("TheWorld.PersistentLevel."):
                props = []
                try:
                    props = [{"name": p.name, "type": p.tag_type, "value": p.value}
                             for p in editor.parse_serialized_properties(package, export, None)]
                except Exception:
                    pass
                actors.append({"index": index + 1, "path": path, "size": export.serial_size,
                               "props": props})
        print(json.dumps({"file": source.name, "count": len(actors), "actors": actors}, indent=2))
