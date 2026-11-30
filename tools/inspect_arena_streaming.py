import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

source, keys = Path(sys.argv[1]), Path(sys.argv[2])
with tempfile.TemporaryDirectory(prefix="rs_streaming_") as folder:
    _plain, package, _provider, _key, _encrypted = editor.resolve_input_package(source, Path(folder), keys)
    result = []
    for index, export in enumerate(package.exports):
        path = package.resolve_object_path(index + 1)
        cls = package.resolve_object_path(export.class_index)
        if "LevelStreaming" not in cls and path not in ("TheWorld", "TheWorld.PersistentLevel", "TheWorld.PersistentLevel.WorldInfo"):
            continue
        props = []
        try:
            props = [{"name": prop.name, "type": prop.tag_type, "value": prop.value,
                      "size": prop.size, "offset": prop.value_offset}
                     for prop in editor.parse_serialized_properties(package, export, None)]
        except Exception as exc:
            props = [{"error": str(exc)}]
        result.append({"index": index + 1, "path": path, "class": cls,
                       "serial_size": export.serial_size, "properties": props})
    print(json.dumps(result, indent=2))
