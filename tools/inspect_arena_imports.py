import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / "CarColorsRuntime"))
import rl_upk_editor as editor

keys, cooked = Path(sys.argv[1]), Path(sys.argv[2])
available = {path.stem.lower() for path in cooked.glob("*.upk")}
for filename in sys.argv[3:]:
    source = Path(filename)
    with tempfile.TemporaryDirectory(prefix="rs_arena_imports_") as folder:
        _, package, _, _, _ = editor.resolve_input_package(source, Path(folder), keys)
        roots = set()
        for imp in package.imports:
            path = package.resolve_object_path(-imp.table_index - 1)
            roots.add(path.split(".", 1)[0])
        print(json.dumps({"file": source.name, "roots": sorted(roots),
                          "missing_upk": sorted(root for root in roots if root.lower() not in available)}, indent=2))
