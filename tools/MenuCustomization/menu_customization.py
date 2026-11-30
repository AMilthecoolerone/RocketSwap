"""Reversible menu edits. Preserve encrypted containers and every export offset."""
from pathlib import Path
import argparse
import ctypes
import hashlib
import json
import os
import re
import struct
import sys
import zlib

if not getattr(sys, "frozen", False):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "CarColorsRuntime"))
import rl_upk_editor as editor

BASES = {
    "MENU_Main_p.upk": {"391894eb19637aaa2e134ee50ccbff58553ccb639472a1771b178ccd411c5493"},
    "GFX_MainMenu_SF.upk": {"a31db10e969b9a6fb750ba508e5c588fa0b54b6a2e5d0e3fd76f814f429acc0a"},
    "GFxShell_SF.upk": {"7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118",
                       "298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9"},
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def atomic(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    stage = path.with_name(path.name + ".rs-menu-stage")
    with stage.open("wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(stage, path)


def properties(package, data, offset=4):
    end, props, done = editor._try_parse_property_stream(package, data, offset)
    if not done:
        raise ValueError("The menu property layout changed. No game files were replaced.")
    return end, {p.name: p for p in props}


def elements(package, raw, prop):
    data = raw[prop.value_offset:prop.value_offset + prop.size]
    count = struct.unpack_from("<i", data)[0]
    offset = 4
    items = []
    for _ in range(count):
        end, props = properties(package, data, offset)
        items.append((offset, end, props))
        offset = end
    if offset != len(data):
        raise ValueError("The menu array layout changed.")
    return data, items


def lobby_patch(package):
    switches = [x for x in package.exports if package.export_class_name(x) == "SeqAct_MainMenuSwitch_TA"]
    if len(switches) != 2:
        raise ValueError("The lobby loading graph changed.")
    target = next(x for x in package.exports if package.resolve_name(x.object_name) == "SeqAct_MultiLevelStreaming_4")
    target_raw = package.object_data(target)
    _, target_props = properties(package, target_raw)
    level_data, levels = elements(package, target_raw, target_props["Levels"])
    names = {p["LevelName"].value for _, _, p in levels}
    if names != {"bg_woods_night_p", "woods_night_sfx"}:
        raise ValueError("The Forbidden Temple night loader changed.")
    modified = bytearray(package.file_bytes)
    changed = 0
    for export in switches:
        raw = package.object_data(export)
        _, props = properties(package, raw)
        prop = props["OutputLinks"]
        data, links = elements(package, raw, prop)
        if len(links) != 32:
            raise ValueError("The menu output order changed.")
        # Only the streaming switch points its existing outputs at streaming actions.
        existing = links[22][2]["Links"]
        template = data[existing.value_offset:existing.value_offset + existing.size]
        if struct.unpack_from("<i", template)[0] != 1:
            raise ValueError("The original streaming connection changed.")
        _, link_props = properties(package, template, 4)
        original_target = struct.unpack_from("<i", template, link_props["LinkedOp"].value_offset)[0]
        if package.export_class_name(package.exports[original_target - 1]) != "SeqAct_MultiLevelStreaming":
            continue
        night_links = links[25][2]["Links"]
        if night_links.size != 4 or struct.unpack_from("<i", data, night_links.value_offset)[0] != 0:
            raise ValueError("The night arena already has a different connection.")
        new_link = bytearray(template)
        struct.pack_into("<i", new_link, link_props["LinkedOp"].value_offset, target.table_index + 1)
        delta = len(new_link) - 4
        edits = [(night_links.value_offset, night_links.value_offset + 4, bytes(new_link)),
                 (night_links.tag_offset + 16, night_links.tag_offset + 20, struct.pack("<i", len(new_link)))]
        # Reclaim exactly the added bytes from UNUSED editor descriptions. No
        # runtime property, existing link, export size or bulk-data offset moves.
        remaining = delta
        for index in range(1, 21):
            label = links[index][2]["LinkDesc"]
            text = data[label.value_offset + 4:label.value_offset + label.size - 1]
            take = min(remaining, len(text))
            if not take:
                continue
            shortened = text[:len(text) - take] + b"\0"
            value = struct.pack("<i", len(shortened)) + shortened
            edits.extend([(label.value_offset, label.value_offset + label.size, value),
                          (label.tag_offset + 16, label.tag_offset + 20, struct.pack("<i", len(value)))])
            remaining -= take
            if not remaining:
                break
        if remaining:
            raise ValueError("The menu has no room for a safe connection repair.")
        rebuilt = bytearray(data)
        for start, end, value in sorted(edits, reverse=True):
            rebuilt[start:end] = value
        if len(rebuilt) != len(data):
            raise ValueError("Lobby repair would move package data.")
        start = export.serial_offset + prop.value_offset
        modified[start:start + prop.size] = rebuilt
        changed += 1
    if changed != 1:
        raise ValueError("Expected exactly one missing night streaming connection.")
    return bytes(modified)


class Bits:
    def __init__(self, data, bit):
        self.data, self.bit = data, bit

    def read(self, count):
        value = 0
        for _ in range(count):
            value = value * 2 + ((self.data[self.bit // 8] >> (7 - self.bit % 8)) & 1)
            self.bit += 1
        return value


FONT_NAMES = {"normal": b"Arial", "header": b"Bourgeois Medium", "thin": b"Bourgeois Thin",
              "narrow": b"Arial Narrow", "bold": b"Arial Narrow Bold"}
FONT_ALIASES = (b"$NormalFont", b"$HeaderFont", b"$HeaderThinFont")


def button_color_patch(abc, color):
    """Override only MenuButton's text transform, never shared Colors constants."""
    if color is None:
        return abc, 0
    import abclib
    info = abclib.locate(abc, "", "")
    target = next((method for cls, traits in info["instances"] if cls == "MenuButton"
                   for name, kind, method in traits if name == "setTextColorTransform" and kind == 1), None)
    if target is None:
        return abc, 0
    _, length, offset = info["bodies"][target]
    old = abc[offset:offset + length]
    # Verified original starts with getlocal0/pushscope/getlocal0/getlocal1/callsupervoid.
    if old[:5] != bytes.fromhex("d030d0d14e"):
        raise ValueError("The menu button text function changed.")
    r = abclib.R(old); r.i = 5; super_name = r.u30()
    if r.u30() != 1 or info["multinames"][super_name] != "setTextColorTransform":
        raise ValueError("Unexpected menu text super call.")
    transform = info["multinames"].index("ColorTransform")
    u = abclib.u30_bytes
    # new ColorTransform(0,0,0,1,R,G,B,0), passed to the existing superclass text setter.
    code = bytes.fromhex("d030d0") + b"\x5d" + u(transform)
    for value in (0, 0, 0, 1, *color, 0):
        code += b"\x25" + u(value)
    code += b"\x4a" + u(transform) + u(8) + b"\x4e" + u(super_name) + u(1)
    if len(code) + 1 > length:
        raise ValueError("The menu text function has insufficient space.")
    result = bytearray(abc)
    result[offset:offset + length] = code + b"\x02" * (length - len(code) - 1) + b"\x47"
    stack_offset = info["body_headers"][target]
    if abc[stack_offset] & 128:
        raise ValueError("Unexpected menu text stack metadata.")
    result[stack_offset] = 10
    return bytes(result), 1


def font_pool_patch(abc, font):
    if font == "original":
        return abc, 0
    import abclib
    r = abclib.R(abc); r.i = 4
    for _ in range(2):
        for _ in range(max(0, r.u30() - 1)): r.u30()
    r.i += max(0, r.u30() - 1) * 8
    count = r.u30(); start = r.i; rebuilt = bytearray(); changed = 0
    for _ in range(max(0, count - 1)):
        length = r.u30(); value = abc[r.i:r.i + length]; r.i += length
        if value in FONT_ALIASES:
            value = FONT_NAMES[font]; changed += 1
        rebuilt += abclib.u30_bytes(len(value)) + value
    return abc[:start] + rebuilt + abc[r.i:], changed


def text_movie(movie, font, color):
    if movie[:3] == b"CFX":
        plain = b"GFX" + movie[3:8] + zlib.decompress(movie[8:])
        styled, fonts, colors, buttons = text_movie(plain, font, color)
        return b"CFX" + styled[3:8] + zlib.compress(styled[8:], 9), fonts, colors, buttons
    if movie[:3] != b"GFX":
        raise ValueError("Expected an uncompressed menu movie.")
    bits = Bits(movie, 64); bits.read(4 * bits.read(5))
    offset = (bits.bit + 7) // 8 + 4
    result = bytearray(movie[:offset]); fonts = colors = buttons = 0
    while offset + 2 <= len(movie):
        header = struct.unpack_from("<H", movie, offset)[0]; offset += 2
        tag, length = header >> 6, header & 63
        if length == 63:
            length = struct.unpack_from("<I", movie, offset)[0]; offset += 4
        end = offset + length
        if end > len(movie): raise ValueError("Invalid menu movie tag.")
        payload = bytearray(movie[offset:end])
        if tag == 37:
            bits = Bits(payload, 16); bits.read(4 * bits.read(5))
            pos = (bits.bit + 7) // 8; flags = struct.unpack_from(">H", payload, pos)[0]; pos += 2
            if flags & 0x100: pos += 2
            font_range = None
            if flags & 0x80:
                stop = payload.index(0, pos); alias = bytes(payload[pos:stop])
                if alias in FONT_ALIASES and font != "original": font_range = (pos, stop)
                pos = stop + 1
            if flags & 0x180: pos += 2
            if flags & 0x400:
                rgba = payload[pos:pos + 4]
                if len(rgba) != 4: raise ValueError("Invalid menu text color.")
                if color and max(rgba[:3]) - min(rgba[:3]) <= 3 and min(rgba[:3]) >= 145:
                    payload[pos:pos + 3] = color; colors += 1
            if font_range:
                a, b = font_range; payload[a:b] = FONT_NAMES[font]; fonts += 1
        elif tag == 82:
            abc_start = payload.index(0, 4) + 1
            abc, changed = button_color_patch(bytes(payload[abc_start:]), color); buttons += changed
            abc, changed = font_pool_patch(abc, font); fonts += changed
            payload[abc_start:] = abc
        if (header & 63) == 63 or len(payload) >= 63:
            result += struct.pack("<H", (tag << 6) | 63) + struct.pack("<I", len(payload)) + payload
        else:
            result += struct.pack("<H", (tag << 6) | len(payload)) + payload
        offset = end
        if tag == 0: break
    struct.pack_into("<I", result, 4, len(result))
    return bytes(result), fonts, colors, buttons


def text_patch(package, font, color):
    fonts = colors = buttons = movies = 0
    names = [package.resolve_name(e.object_name) for e in package.exports if package.export_class_name(e) == "SwfMovie" and package.resolve_name(e.object_name) in ("MainMenu", "UIShell", "CodeLibrary")]
    for name in names:
        export = next(e for e in package.exports if package.resolve_name(e.object_name) == name and package.export_class_name(e) == "SwfMovie")
        prop = next(p for p in editor.parse_serialized_properties(package, export, None) if p.name == "RawData")
        start = export.serial_offset + prop.value_offset
        count = struct.unpack_from("<i", package.file_bytes, start)[0]
        if prop.size != count + 4: raise ValueError("The menu movie layout changed.")
        patched, f, c, b = text_movie(package.file_bytes[start + 4:start + 4 + count], font, color)
        # Never move exports: cooked native data can retain embedded file addresses.
        if len(patched) > count:
            if patched[:3] != b"GFX":
                raise ValueError("The compressed menu does not fit its original slot.")
            patched = b"CFX" + patched[3:8] + zlib.compress(patched[8:], 9)
        if len(patched) > count:
            raise ValueError("The chosen menu style cannot fit safely. No files were replaced.")
        patched += bytes(count - len(patched))
        # Valid SWF end/zlib end permits padding outside the movie's declared data.
        plain = patched if patched[:3] == b"GFX" else b"GFX" + patched[3:8] + zlib.decompress(patched[8:])
        declared = struct.unpack_from("<I", plain, 4)[0]
        if len(plain) < declared:
            raise ValueError("The menu movie did not round-trip.")
        replacement = struct.pack("<i", count) + patched
        result = bytearray(package.file_bytes)
        result[start:start + prop.size] = replacement
        package = editor.parse_decrypted_package_bytes(package.file_path, bytes(result))
        fonts += f; colors += c; buttons += b; movies += 1
    if not movies or (color and buttons != movies):
        raise ValueError("The expected menu movie/button function was not found.")
    return package.file_bytes, {"fonts": fonts, "colors": colors, "buttons": buttons}


def encrypted_patch(source, package, modified, provider, output, work):
    if len(modified) != len(package.file_bytes):
        raise ValueError("Menu editing cannot move package data.")
    summary, meta, header, key = editor.find_valid_key(source, provider)
    plain = editor.DecryptionProvider.decrypt_ecb(key, header)
    chunks = editor.parse_rl_compressed_chunks(plain, meta.compressed_chunks_offset,
        package_size=source.stat().st_size, expected_uncompressed_offset=summary.depends_offset)
    result = bytearray(source.read_bytes())
    for chunk in chunks:
        start, end = chunk.uncompressed_offset, chunk.uncompressed_offset + chunk.uncompressed_size
        if modified[start:end] == package.file_bytes[start:end]:
            continue
        payload = min((editor.compress_chunk_payload(modified[start:end], level=n) for n in range(1, 10)), key=len)
        if len(payload) > chunk.compressed_size:
            raise ValueError("This menu revision has no safe space for the chosen style. No files were replaced.")
        payload += bytes(chunk.compressed_size - len(payload))
        result[chunk.compressed_offset:chunk.compressed_offset + chunk.compressed_size] = payload
    atomic(output, result)
    verified = work / (source.stem + ".verify.upk")
    editor.unpack_package(str(output), str(verified), provider)
    if verified.read_bytes() != modified:
        raise ValueError("Prepared menu package failed verification.")


def apply(game, state_root, keys, mode, font="original", color=None, restore=False, check_running=None):
    cooked = game / "TAGame/CookedPCConsole"
    names = ["MENU_Main_p.upk"] if mode == "lobby" else ["GFX_MainMenu_SF.upk", "GFxShell_SF.upk"]
    state_path = state_root / (mode + ".json")
    state = json.loads(state_path.read_text()) if state_path.exists() else {"files": {}}
    if state.get("install") and Path(state["install"]).resolve() != game.resolve():
        raise ValueError("Restore the menu changes on the previous game installation first.")
    work = state_root / "work"
    work.mkdir(parents=True, exist_ok=True)
    provider = editor.DecryptionProvider(str(keys))
    prepared = []
    for name in names:
        live = cooked / name
        if live.is_symlink() or not live.is_file():
            raise ValueError("A required menu package is missing or redirected.")
        current = live.read_bytes()
        current_hash = digest(current)
        record = state.get("files", {}).get(name, {})
        if record:
            original = record.get("original", "")
            if (original not in BASES[name] or record.get("backup") != name + "." + original + ".backup"
                or Path(record.get("path", "")).resolve() != live.resolve()
                or not re.fullmatch(r"[0-9a-f]{64}", record.get("applied", ""))):
                raise ValueError("The menu recovery record is invalid. No files were replaced.")
        if record and current_hash not in (record.get("original"), record.get("applied"), record.get("previous")):
            if current_hash not in BASES[name]:
                raise ValueError("The game menu changed. Verify the game files before applying this style again.")
            record = {}  # Clean verified game reinstall/update of this supported revision.
        if restore and not record:
            continue
        if record:
            backup = state_root / record["backup"]
            baseline = backup.read_bytes()
            if digest(baseline) != record["original"]:
                raise ValueError("The original menu backup could not be verified.")
        else:
            if current_hash not in BASES[name]:
                raise ValueError("This game menu revision is not supported yet. No files were replaced.")
            baseline = current
            backup = state_root / (name + "." + current_hash + ".backup")
            atomic(backup, baseline)
        original = digest(baseline)
        if restore:
            replacement = baseline
        else:
            base_file = work / name
            atomic(base_file, baseline)
            decrypted = work / (name + ".decrypted")
            editor.unpack_package(str(base_file), str(decrypted), provider)
            package = editor.parse_decrypted_package(decrypted)
            modified = lobby_patch(package) if mode == "lobby" else text_patch(package, font, color)[0]
            staged = work / (name + ".prepared")
            encrypted_patch(base_file, package, modified, provider, staged, work)
            replacement = staged.read_bytes()
        prepared.append((live, current, replacement, {"path": str(live.resolve()), "original": original,
            "applied": digest(replacement), "previous": current_hash, "backup": backup.name}))
    if check_running and check_running():
        raise ValueError("Rocket League opened during preparation. Close it and retry.")
    # Journal all known hashes before replacement for interrupted-operation recovery.
    next_state = {"install": str(game.resolve()), "active": not restore, "files": dict(state.get("files", {}))}
    for live, _, _, record in prepared:
        next_state["files"][live.name] = record
    atomic(state_path, json.dumps(next_state).encode())
    replaced = []
    try:
        for live, current, replacement, record in prepared:
            if check_running and check_running():
                raise ValueError("Rocket League opened during preparation. Close it and retry.")
            if digest(live.read_bytes()) != digest(current):
                raise ValueError("A menu file changed during preparation. Close the game and retry.")
            atomic(live, replacement)
            replaced.append((live, current))
    except Exception:
        for live, previous in reversed(replaced):
            atomic(live, previous)
        atomic(state_path, json.dumps(state).encode())
        raise
    return "Original menu restored. Restart Rocket League." if restore else (
        "Forbidden Temple (Night) is ready. Restart Rocket League through RocketSwap." if mode == "lobby" else
        "Menu text style applied. Restart Rocket League. Main menu button colors are included.")


def running():
    # Independent game-process guard, including if it opens during preparation.
    import subprocess
    result = subprocess.run(["tasklist", "/FI", "IMAGENAME eq RocketLeague.exe", "/NH"],
        capture_output=True, creationflags=0x08000000, check=True)
    return b"rocketleague.exe" in result.stdout.lower()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--state", type=Path, required=True)
    parser.add_argument("--keys", type=Path, required=True)
    parser.add_argument("--mode", choices=["lobby", "text"], required=True)
    parser.add_argument("--font", choices=["original", *FONT_NAMES], default="original")
    parser.add_argument("--color", default="original")
    parser.add_argument("--restore", action="store_true")
    parser.add_argument("--result", type=Path, required=True)
    args = parser.parse_args()
    try:
        if not args.restore:
            raise ValueError("Menu font/color and testing-arena customization have been removed. Only original-file restoration is available.")
        if running():
            raise ValueError("Close Rocket League before changing its menu.")
        if args.color != "original" and not re.fullmatch(r"#[0-9A-Fa-f]{6}", args.color):
            raise ValueError("Enter a complete six-digit text color.")
        color = None if args.color == "original" else bytes.fromhex(args.color[1:])
        message = apply(args.game, args.state, args.keys, args.mode, args.font, color, args.restore, running)
        atomic(args.result, json.dumps({"success": True, "message": message}).encode())
        return 0
    except Exception as error:
        atomic(args.result, json.dumps({"success": False, "message": str(error)}).encode())
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
