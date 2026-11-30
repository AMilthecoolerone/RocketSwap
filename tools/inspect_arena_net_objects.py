import json
import sys
import tempfile
import struct
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

keys = Path(sys.argv[1])
for filename in sys.argv[2:]:
    source = Path(filename)
    with tempfile.TemporaryDirectory(prefix="rs_arena_net_") as folder:
        _, package, _, _, _ = editor.resolve_input_package(source, Path(folder), keys)
        actors = []
        for export in package.exports:
            path = package.resolve_object_path(export.table_index + 1)
            cls = package.resolve_object_path(export.class_index)
            if cls.endswith("VehiclePickup_Boost_TA") and path.startswith("TheWorld.PersistentLevel."):
                actors.append({"index": export.table_index + 1, "name": path.rsplit(".", 1)[-1],
                               "archetype": package.resolve_object_path(export.archetype_index).rsplit("Arc", 1)[-1],
                               "net_objects": export.net_objects})
        level = next(export for export in package.exports
                     if package.resolve_object_path(export.table_index + 1) == "TheWorld.PersistentLevel")
        raw = package.object_data(level)
        actor_count = struct.unpack_from("<i", raw, 32)[0]
        actor_slots = []
        for slot in range(actor_count):
            ref = struct.unpack_from("<i", raw, 36 + slot * 4)[0]
            if ref <= 0 or ref > len(package.exports):
                continue
            actor = package.exports[ref - 1]
            cls = package.resolve_object_path(actor.class_index)
            if cls.endswith("VehiclePickup_Boost_TA"):
                actor_slots.append({"slot": slot, "name": package.resolve_name(actor.object_name),
                                    "archetype": package.resolve_object_path(actor.archetype_index).rsplit("Arc", 1)[-1]})
        words = [{"offset": offset, "i32": struct.unpack_from("<i", raw, offset)[0],
                  "ref": package.resolve_object_ref(struct.unpack_from("<i", raw, offset)[0])}
                 for offset in range(32, min(len(raw), 160), 4)]
        print(json.dumps({"file": source.name, "level_net_objects": level.net_objects,
                          "level_words": words,
                          "boost_actor_slots": actor_slots,
                          "actors": actors}, indent=2))
