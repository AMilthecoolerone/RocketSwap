"""Check offered lobby choices against actual menu graph links, not enum names.

Reads installed packages and writes research copies only inside build/.
"""
import argparse
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/menu-ticker-runtime"))
from inspect_menu_movie import load_editor


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--prepared-menu", type=Path)
    args = parser.parse_args()
    cooked = args.game / "TAGame/CookedPCConsole"
    work = ROOT / "build/lobby-research/verified"
    work.mkdir(parents=True, exist_ok=True)
    editor = load_editor()
    provider = editor.DecryptionProvider(str(ROOT / "assets/tools/custom-textures/keys.txt"))
    packages = {}
    for name in ("TAGame", "MENU_Main_p"):
        path = work / (name + ".upk")
        editor.unpack_package(str(args.prepared_menu if name == "MENU_Main_p" and args.prepared_menu else cooked / path.name), str(path), provider)
        packages[name] = editor.parse_decrypted_package(path)
    game = packages["TAGame"]
    enum = next(x for x in game.exports if game.resolve_name(x.object_name) == "EMainMenuBackground")
    raw = game.object_data(enum)
    count = struct.unpack_from("<i", raw, 16)[0]
    assert count > 1 and len(raw) == 20 + count * 8, "Unexpected menu enum layout"
    ids = [game.resolve_name(editor.FNameRef(*struct.unpack_from("<ii", raw, 20 + i * 8))) for i in range(count)]
    menu = packages["MENU_Main_p"]

    def properties(raw, offset=4):
        end, values, done = editor._try_parse_property_stream(menu, raw, offset)
        assert done, "Unexpected menu property stream"
        return end, {v.name: v for v in values}

    def array(raw, prop):
        data = raw[prop.value_offset:prop.value_offset + prop.size]
        count = struct.unpack_from("<i", data)[0]
        offset = 4
        result = []
        for _ in range(count):
            offset, values = properties(data, offset)
            result.append((data, values))
        assert offset == len(data), "Unexpected array layout"
        return result

    def integer(raw, prop):
        return struct.unpack_from("<i", raw, prop.value_offset)[0]

    linked = {"scene": set(), "stream": set()}
    requirements = {}
    switches = [x for x in menu.exports if menu.export_class_name(x) == "SeqAct_MainMenuSwitch_TA"]
    assert len(switches) == 2, "Menu switch graph changed; review before offering arenas"
    for switch in switches:
        raw = menu.object_data(switch)
        _, props = properties(raw)
        outputs = array(raw, props["OutputLinks"])
        # This revision added Paris Snowy to the enum before adding a menu output.
        expected = count - 1
        if ids[-2:] == ["MMBG_ParisSnowy", "MMBG_MAX"] and len(outputs) == expected - 1:
            expected -= 1
        assert len(outputs) == expected, "Menu output order differs from the game enum"
        for index, (data, values) in enumerate(outputs):
            if ids[index] == "MMBG_Paris":
                assert values["LinkDesc"].value == "Paris", "Paris menu output moved"
            if ids[index] == "MMBG_FuturaNight":
                assert values["LinkDesc"].value == "Futura Night", "Futura menu output moved"
            for link_data, link in array(data, values["Links"]):
                target = menu.exports[integer(link_data, link["LinkedOp"]) - 1]
                cls = menu.export_class_name(target)
                if cls == "SeqAct_SetInt":
                    linked["scene"].add(ids[index])
                elif cls == "SeqAct_MultiLevelStreaming":
                    linked["stream"].add(ids[index])
                    target_raw = menu.object_data(target)
                    _, props = properties(target_raw)
                    levels = []
                    for level_data, level in array(target_raw, props["Levels"]):
                        prop = level["LevelName"]
                        ref = editor.FNameRef(*struct.unpack_from("<ii", level_data, prop.value_offset))
                        name = menu.resolve_name(ref)
                        assert (cooked / (name + ".upk")).is_file(), "Missing menu dependency: " + name
                        levels.append(name)
                    requirements[ids[index]] = levels
    supported = linked["scene"] & linked["stream"] - {"MMBG_Default"}
    header = (ROOT / "src/backend/LobbyBackgrounds.h").read_text()
    enabled, unavailable = header.split("UnavailableLobbyBackgrounds", 1)
    offered = set(re.findall(r'\{"(MMBG_[^"]+)"', enabled))
    unavailable_ids = set(re.findall(r'\{"(MMBG_[^"]+)"', unavailable))
    assert supported == offered, f"Menu support changed: graph={sorted(supported)}, offered={sorted(offered)}"
    assert unavailable_ids == set(ids) - supported - {"MMBG_Default", "MMBG_MAX"}, "Unavailable maps differ"
    proxy = (ROOT / "tools/TitleProxyHost/TitleCatalogProxy.cs").read_text()
    block = proxy.split("private static int RewriteMainMenuBackground", 1)[1].split("if (string.IsNullOrWhiteSpace", 1)[0]
    base = block.split("if (extra)", 1)[0]
    assert set(re.findall(r'"(MMBG_[^"]+)"', base)) == offered, "Proxy/UI choices differ"
    report = {"menuSha256": hashlib.sha256((cooked / "MENU_Main_p.upk").read_bytes()).hexdigest(),
              "supported": {key: requirements[key] for key in sorted(supported)},
              "disconnected": sorted(set(ids) - supported - {"MMBG_Default", "MMBG_MAX"})}
    (work / "report.json").write_text(json.dumps(report, indent=2))
    print(f"PASS: {len(supported)} offered arenas have connected scene setup, streaming and installed dependencies.")
    print("PASS: native selector and catalog proxy reject disconnected legacy choices.")


if __name__ == "__main__":
    main()
