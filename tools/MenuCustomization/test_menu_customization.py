"""Use disposable game packages; never modifies the actual installation."""
from pathlib import Path
import json
import shutil
import struct
import sys
import menu_customization as m

ROOT = Path(__file__).resolve().parents[2]
REAL = Path("C:/Program Files/Epic Games/rocketleague/TAGame/CookedPCConsole")
WORK = ROOT / "build/menu-customization-tests"
GAME = WORK / "game"
COOKED = GAME / "TAGame/CookedPCConsole"
STATE = WORK / "test-state"
KEYS = ROOT / "assets/tools/custom-textures/keys.txt"


def switch_targets(package):
    result = []
    for export in package.exports:
        if package.export_class_name(export) != "SeqAct_MainMenuSwitch_TA":
            continue
        raw = package.object_data(export)
        _, props = m.properties(package, raw)
        data, outputs = m.elements(package, raw, props["OutputLinks"])
        targets = []
        for start, end, output in outputs:
            links = output["Links"]
            b = data[links.value_offset:links.value_offset + links.size]
            count = struct.unpack_from("<i", b)[0]
            if count:
                _, fields = m.properties(package, b, 4)
                targets.append(struct.unpack_from("<i", b, fields["LinkedOp"].value_offset)[0])
            else:
                targets.append(None)
        result.append(targets)
    return result


def main():
    COOKED.mkdir(parents=True, exist_ok=True)
    if STATE.exists():
        # Exact disposable test state only.
        assert STATE.resolve().is_relative_to((ROOT / "build").resolve())
        shutil.rmtree(STATE)
    actual = {name: (REAL / name).read_bytes() for name in m.BASES}
    originals = dict(actual)
    import os
    backup_root = Path(os.environ["LOCALAPPDATA"]) / "RocketSwapRS/menu-customization"
    for name in originals:
        if m.digest(originals[name]) not in m.BASES[name]:
            backup = next(backup_root.glob(name + ".*.backup"))
            originals[name] = backup.read_bytes()
    for name, data in originals.items():
        assert m.digest(data) in m.BASES[name], "Test against a supported original game/menu package"
        (COOKED / name).write_bytes(data)
    print(m.apply(GAME, STATE, KEYS, "lobby"))
    provider = m.editor.DecryptionProvider(str(KEYS))
    (WORK / "baseline-menu.upk").write_bytes(originals["MENU_Main_p.upk"])
    packages = []
    for label, source in (("old", WORK / "baseline-menu.upk"), ("new", COOKED / "MENU_Main_p.upk")):
        file = WORK / (label + ".decrypted")
        m.editor.unpack_package(str(source), str(file), provider)
        packages.append(m.editor.parse_decrypted_package(file))
    before, after = map(switch_targets, packages)
    differences = [(i, j) for i in range(2) for j in range(32) if before[i][j] != after[i][j]]
    assert differences == [(1, 25)], differences
    assert m.editor is not None
    node = packages[1].exports[after[1][25] - 1]
    assert packages[1].resolve_name(node.object_name) == "SeqAct_MultiLevelStreaming_4"
    assert [(x.serial_offset, x.serial_size) for x in packages[0].exports] == [(x.serial_offset, x.serial_size) for x in packages[1].exports]
    first = (COOKED / "MENU_Main_p.upk").read_bytes()
    m.apply(GAME, STATE, KEYS, "lobby")
    assert (COOKED / "MENU_Main_p.upk").read_bytes() == first, "Reapply must be deterministic"
    m.apply(GAME, STATE, KEYS, "lobby", restore=True)
    assert (COOKED / "MENU_Main_p.upk").read_bytes() == originals["MENU_Main_p.upk"]
    print("PASS: only missing night streaming link changes; both switches, all other routes, export offsets and original restore preserved.")
    for font in ("original", *m.FONT_NAMES):
        m.apply(GAME, STATE, KEYS, "text", font, bytes.fromhex("00C8FF"))
        for name in ("GFX_MainMenu_SF.upk", "GFxShell_SF.upk"):
            assert (COOKED / name).read_bytes() != originals[name]
            base = STATE / "work" / (name + ".decrypted")
            package = m.editor.parse_decrypted_package(base)
            modified, stats = m.text_patch(package, font, bytes.fromhex("00C8FF"))
            assert stats["colors"] > 0
            resized = m.editor.parse_decrypted_package_bytes(base, modified)
            assert len(resized.exports) == len(package.exports)
            assert len(modified) == len(package.file_bytes)
            assert [(e.serial_offset,e.serial_size) for e in resized.exports] == [(e.serial_offset,e.serial_size) for e in package.exports], "Cooked exports must never move"
            assert stats["buttons"] >= 1
            for old, new in zip(package.exports, resized.exports):
                if package.resolve_name(old.object_name) not in ("MainMenu", "UIShell", "CodeLibrary"):
                    assert package.object_data(old) == resized.object_data(new), "Unrelated exports must survive resizing"
            if font != "original": assert stats["fonts"] > 0
        hashes = {name: m.digest((COOKED / name).read_bytes()) for name in m.BASES}
        m.apply(GAME, STATE, KEYS, "text", font, bytes.fromhex("00C8FF"))
        assert hashes == {name: m.digest((COOKED / name).read_bytes()) for name in m.BASES}
        m.apply(GAME, STATE, KEYS, "text", restore=True)
        assert all((COOKED / name).read_bytes() == originals[name] for name in m.BASES)
    print("PASS: all font choices, neutral label colors, deterministic reapply, exact original restore and ticker preservation.")
    # Do not replace either package if one has an unrecognized external change.
    foreign = bytearray(originals["GFxShell_SF.upk"]); foreign[0] ^= 1
    (COOKED / "GFxShell_SF.upk").write_bytes(foreign)
    try: m.apply(GAME, STATE, KEYS, "text", "normal", b"\xff\x00\x00")
    except ValueError: pass
    else: raise AssertionError("Foreign file should be rejected")
    assert (COOKED / "GFxShell_SF.upk").read_bytes() == foreign
    assert (COOKED / "GFX_MainMenu_SF.upk").read_bytes() == originals["GFX_MainMenu_SF.upk"]
    (COOKED / "GFxShell_SF.upk").write_bytes(originals["GFxShell_SF.upk"])
    try: m.apply(GAME, STATE, KEYS, "text", "header", b"\xff\x00\x00", check_running=lambda: True)
    except ValueError: pass
    else: raise AssertionError("Game reopening must cancel replacement")
    assert all((COOKED / name).read_bytes() == originals[name] for name in m.BASES)
    assert all((REAL / name).read_bytes() == actual[name] for name in m.BASES)
    print("PASS: foreign modifications and game-open cancellation preserve files; actual installation untouched.")


if __name__ == "__main__":
    main()
