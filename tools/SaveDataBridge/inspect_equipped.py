"""Read-only diagnostic for the equipped Rocket League loadouts."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "vendor" / "nixwrap" / "src"))

from nixwrap.save_file._file_io import parse_savedata  # noqa: E402


def instance_text(value: object) -> str:
    if not isinstance(value, dict):
        return ""
    upper = int(value.get("UpperBits", 0))
    lower = int(value.get("LowerBits", 0))
    return str((upper << 64) | lower)


def inspect(path: Path) -> dict:
    parsed = parse_savedata(path)
    profile = parsed["objects"][parsed["properties"]["Profiles"][0]]
    loadout_save = next(
        parsed["objects"][index]
        for index in profile["SaveObjects"]
        if parsed["objects"][index].get("__type") == "TAGame.ProfileLoadoutSave_TA"
    )
    loadout_set = parsed["objects"][loadout_save["EquippedLoadoutSet"]]
    inventory = {
        instance_text(product.get("InstanceID")): product.get("ProductID")
        for index in parsed["properties"].get("OnlineProducts", [])
        if (product := parsed["objects"][index]).get("InstanceID")
    }
    teams = []
    for team, index in enumerate(loadout_set["Loadouts"]):
        loadout = parsed["objects"][index]
        instances = [instance_text(value) for value in loadout.get("OnlineProducts128", [])]
        teams.append({
            "team": team,
            "products": loadout.get("Products", []),
            "online_instances": instances,
            "resolved_instance_products": [inventory.get(value) for value in instances],
        })
    return {"save": str(path), "teams": teams}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("save", type=Path)
    args = parser.parse_args()
    print(json.dumps(inspect(args.save), indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
