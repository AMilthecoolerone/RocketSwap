import json
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

keys = Path(sys.argv[1])
for raw_source in sys.argv[2:]:
    source = Path(raw_source)
    with tempfile.TemporaryDirectory(prefix="rs_boost_map_") as folder:
        _plain, package, _provider, _key, _encrypted = editor.resolve_input_package(source, Path(folder), keys)

        def own_location(export):
            raw = package.object_data(export)
            for prop in editor.parse_serialized_properties(package, export, None):
                if prop.name == "Location" and prop.tag_type == "StructProperty" and prop.size == 12:
                    return tuple(round(value, 2) for value in struct.unpack_from("<fff", raw, prop.value_offset))
            return None

        actors = []
        for index, export in enumerate(package.exports):
            path = package.resolve_object_path(index + 1)
            cls = package.resolve_object_path(export.class_index)
            if not (cls.endswith("VehiclePickup_Boost_TA") and path.startswith("TheWorld.PersistentLevel.")):
                continue
            location = own_location(export)
            archetype = export.archetype_index
            archetype_path = package.resolve_object_path(archetype)
            if location is None and archetype > 0:
                location = own_location(package.exports[archetype - 1])
            actors.append({"index": index + 1, "path": path, "archetype": archetype_path,
                           "location": location})
        print(json.dumps({"file": source.name, "actors": actors}, indent=2))
