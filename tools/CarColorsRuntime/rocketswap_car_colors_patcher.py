from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import struct
import tempfile
from pathlib import Path

import rl_upk_editor as editor

TARGETS = ("CarColors.BlueTeamV3", "CarColors.OrangeTeamV3", "CarColors.Accent")
ARENA_TARGETS = ("Archetypes.Teams.Team0", "Archetypes.Teams.Team1")
ARENA_LOOKUP_TARGETS = ("CustomColors.Team1_ColorLookup", "CustomColors.Team2_ColorLookup")
ARENA_CAR_COLOR_TARGETS = ("CarColors.BlueTeamV3", "CarColors.OrangeTeamV3")


def parse_colors(text: str, width: int):
    values = [x.strip().lstrip("#") for x in text.split(",") if x.strip()]
    if not values or len(values) % width:
        raise ValueError(f"Expected one or more complete {width}-color rows, received {len(values)} colors")
    result = []
    for value in values:
        if not re.fullmatch(r"[0-9a-fA-F]{6}", value):
            raise ValueError(f"Invalid color: {value}")
        result.append(tuple(int(value[i:i + 2], 16) / 255.0 for i in (0, 2, 4)))
    return result


def parse_color(text: str):
    values = parse_colors(text, 1)
    return values[0]


def find_export(package, path):
    for export in package.exports:
        if package.resolve_object_path(export.table_index + 1) == path:
            return export
    raise ValueError(f"This Rocket League build does not contain {path}")


def array_data(raw, prop):
    count = struct.unpack_from("<i", raw, prop.value_offset)[0]
    return count, raw[prop.value_offset + 4:prop.value_offset + prop.size]


def debug_entries(package, raw, prop):
    count, _ = array_data(raw, prop)
    result, offset = [], prop.value_offset + 4
    for _ in range(count):
        start = offset
        while True:
            item, offset, ended = editor._parse_property_tag_at(package, raw, offset, 0)
            if ended:
                break
            if item is None:
                raise ValueError("Could not read the palette debug data")
        result.append(raw[start:offset])
    return result


def recolor_debug(package, entry, color):
    data, offset = bytearray(entry), 0
    while True:
        item, next_offset, ended = editor._parse_property_tag_at(package, data, offset, 0)
        if ended:
            break
        if item is None:
            raise ValueError("Could not read a palette debug entry")
        if item.name == "Color" and item.tag_type == "StructProperty" and item.size == 16:
            struct.pack_into("<ffff", data, item.value_offset, *rgba(color))
            return bytes(data)
        offset = next_offset
    raise ValueError("Palette debug entry has no color")


def replace_array(raw, prop, payload):
    struct.pack_into("<i", raw, prop.tag_offset + 16, len(payload))
    raw[prop.value_offset:prop.value_offset + prop.size] = payload


def patch_export(package, export, colors, overrides=None):
    raw = package.object_data(export)
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"DebugColors", "ValueCount", "Colors"}.issubset(props):
        raise ValueError("Unexpected Rocket League palette format")
    old_count, old_colors = array_data(raw, props["Colors"])
    old_debug = debug_entries(package, raw, props["DebugColors"])
    width = 15 if package.resolve_object_path(export.table_index + 1).endswith("Accent") else 10
    if colors is None:
        colors = []
    if len(colors) % width:
        raise ValueError(f"The custom palette must contain complete {width}-color rows")
    custom_rows = len(colors) // width
    # Idempotence: discard only previously appended rows, preserving all stock
    # palette entries byte-for-byte before writing the configured custom rows.
    rows = struct.unpack_from("<i", raw, props["ValueCount"].value_offset)[0]
    expected_stock = 105 if width == 15 else 70
    if old_count >= expected_stock and rows >= 7:
        appended = old_count - expected_stock
        keep_count = expected_stock
        keep_colors = old_colors if appended == 0 else old_colors[:-appended * 16]
        keep_debug = old_debug if appended == 0 else old_debug[:-appended]
        new_rows = 7 + custom_rows
    else:
        raise ValueError(f"Unexpected {width}-column palette size ({old_count} colors, {rows} rows)")
    if overrides:
        keep_colors = bytearray(keep_colors)
        keep_debug = list(keep_debug)
        for index, color in overrides.items():
            if type(index) is not int or not 0 <= index < keep_count or len(color) != 3:
                raise ValueError("Invalid color-box override")
            alpha = struct.unpack_from("<ffff", keep_colors, index * 16)[3]
            value = tuple(color) + (alpha,)
            struct.pack_into("<ffff", keep_colors, index * 16, *value)
            keep_debug[index] = recolor_debug(package, keep_debug[index], value)
        keep_colors = bytes(keep_colors)
    added = b"".join(struct.pack("<ffff", *c, 1.0) for c in colors)
    template = keep_debug[-1]
    added_debug = b"".join(recolor_debug(package, template, c) for c in colors)
    new_count = keep_count + len(colors)
    color_payload = struct.pack("<i", new_count) + keep_colors + added
    debug_payload = struct.pack("<i", new_count) + b"".join(keep_debug) + added_debug
    mutable = bytearray(raw)
    struct.pack_into("<i", mutable, props["ValueCount"].value_offset, new_rows)
    for prop, payload in sorted(((props["Colors"], color_payload), (props["DebugColors"], debug_payload)), key=lambda x: x[0].value_offset, reverse=True):
        replace_array(mutable, prop, payload)
    return bytes(mutable)


def rgba(color):
    return tuple(color) if len(color) == 4 else tuple(color) + (1.0,)


def read_arena_colors(package, export):
    raw = package.object_data(export)
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"DefaultColorList", "FontColor"}.issubset(props):
        raise ValueError("Unexpected Rocket League team archetype format")
    palette = props["DefaultColorList"]
    count = struct.unpack_from("<i", raw, palette.value_offset)[0]
    if count != 3 or palette.size != 52:
        raise ValueError(f"Unexpected arena team color list ({count} colors, {palette.size} bytes)")
    colors = [struct.unpack_from("<ffff", raw, palette.value_offset + 4 + i * 16) for i in range(3)]
    font = struct.unpack_from("<ffff", raw, props["FontColor"].value_offset)
    return colors, font


def read_arena_colorblind_colors(package, export):
    raw = package.object_data(export)
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"ColorBlindColorList", "ColorBlindFontColor"}.issubset(props):
        raise ValueError("Unexpected Rocket League colorblind team-archetype format")
    palette = props["ColorBlindColorList"]
    count = struct.unpack_from("<i", raw, palette.value_offset)[0]
    if count != 3 or palette.size != 52:
        raise ValueError(f"Unexpected colorblind arena color list ({count} colors, {palette.size} bytes)")
    colors = [struct.unpack_from("<ffff", raw, palette.value_offset + 4 + i * 16) for i in range(3)]
    font = struct.unpack_from("<ffff", raw, props["ColorBlindFontColor"].value_offset)
    return colors, font


def patch_arena_export(package, export, colors, font=None,
                       colorblind_colors=None, colorblind_font=None):
    raw = bytearray(package.object_data(export))
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"DefaultColorList", "FontColor"}.issubset(props):
        raise ValueError("Unexpected Rocket League team archetype format")
    palette = props["DefaultColorList"]
    count = struct.unpack_from("<i", raw, palette.value_offset)[0]
    if count != 3 or palette.size != 52:
        raise ValueError(f"Unexpected arena team color list ({count} colors, {palette.size} bytes)")
    if len(colors) == 3 and isinstance(colors[0], (tuple, list)):
        palette_colors = colors
    else:
        palette_colors = [colors, colors, colors]
    for i in range(3):
        value = rgba(palette_colors[i])
        struct.pack_into("<ffff", raw, palette.value_offset + 4 + i * 16, *value)
    font_value = rgba(font if font is not None else palette_colors[0])
    struct.pack_into("<ffff", raw, props["FontColor"].value_offset, *font_value)
    if colorblind_colors is not None:
        if not {"ColorBlindColorList", "ColorBlindFontColor"}.issubset(props):
            raise ValueError("Unexpected Rocket League colorblind team-archetype format")
        colorblind_palette = props["ColorBlindColorList"]
        count = struct.unpack_from("<i", raw, colorblind_palette.value_offset)[0]
        if count != 3 or colorblind_palette.size != 52:
            raise ValueError(f"Unexpected colorblind arena color list ({count} colors, {colorblind_palette.size} bytes)")
        values = colorblind_colors if len(colorblind_colors) == 3 and isinstance(colorblind_colors[0], (tuple, list)) else [colorblind_colors] * 3
        for i in range(3):
            struct.pack_into("<ffff", raw, colorblind_palette.value_offset + 4 + i * 16,
                             *rgba(values[i]))
        value = rgba(colorblind_font if colorblind_font is not None else values[0])
        struct.pack_into("<ffff", raw, props["ColorBlindFontColor"].value_offset, *value)
    return bytes(raw)


def read_arena_lookup(package, export):
    raw = package.object_data(export)
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if "PixelColorList" not in props:
        raise ValueError("Unexpected Rocket League team-color lookup format")
    palette = props["PixelColorList"]
    count = struct.unpack_from("<i", raw, palette.value_offset)[0]
    if count != 3 or palette.size != 52:
        raise ValueError(f"Unexpected scripted team-color list ({count} colors, {palette.size} bytes)")
    return [struct.unpack_from("<ffff", raw, palette.value_offset + 4 + i * 16) for i in range(3)]


def patch_arena_lookup(package, export, color):
    raw = bytearray(package.object_data(export))
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if "PixelColorList" not in props:
        raise ValueError("Unexpected Rocket League team-color lookup format")
    palette = props["PixelColorList"]
    count = struct.unpack_from("<i", raw, palette.value_offset)[0]
    if count != 3 or palette.size != 52:
        raise ValueError(f"Unexpected scripted team-color list ({count} colors, {palette.size} bytes)")
    palette_colors = color if len(color) == 3 and isinstance(color[0], (tuple, list)) else [color] * 3
    for i in range(3):
        struct.pack_into("<ffff", raw, palette.value_offset + 4 + i * 16,
                         *rgba(palette_colors[i]))
    return bytes(raw)


def read_arena_car_default(package, export):
    raw = package.object_data(export)
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"DebugColors", "DefaultId", "Colors"}.issubset(props):
        raise ValueError("Unexpected Rocket League team car-color format")
    default_id = struct.unpack_from("<i", raw, props["DefaultId"].value_offset)[0]
    count, _ = array_data(raw, props["Colors"])
    if default_id < 0 or default_id >= count:
        raise ValueError(f"Invalid team car-color default index {default_id}/{count}")
    color = struct.unpack_from("<ffff", raw, props["Colors"].value_offset + 4 + default_id * 16)
    return default_id, color


def patch_arena_car_default(package, export, color):
    raw = bytearray(package.object_data(export))
    props = {p.name: p for p in editor.parse_serialized_properties(package, export, None)}
    if not {"DebugColors", "DefaultId", "Colors"}.issubset(props):
        raise ValueError("Unexpected Rocket League team car-color format")
    default_id = struct.unpack_from("<i", raw, props["DefaultId"].value_offset)[0]
    color_count, _ = array_data(raw, props["Colors"])
    entries = debug_entries(package, raw, props["DebugColors"])
    if default_id < 0 or default_id >= color_count or len(entries) != color_count:
        raise ValueError(f"Invalid team car-color default index {default_id}/{color_count}")
    value = rgba(color)
    struct.pack_into("<ffff", raw, props["Colors"].value_offset + 4 + default_id * 16, *value)
    entries[default_id] = recolor_debug(package, entries[default_id], color)
    debug_payload = struct.pack("<i", color_count) + b"".join(entries)
    if len(debug_payload) != props["DebugColors"].size:
        raise ValueError("Team car-color debug table changed size unexpectedly")
    raw[props["DebugColors"].value_offset:props["DebugColors"].value_offset + props["DebugColors"].size] = debug_payload
    return bytes(raw)


def append_export(package, export, replacement):
    offset = len(package.file_bytes)
    data = bytearray(package.file_bytes) + replacement
    entry = editor.get_export_entry_offsets(package)[export.table_index]
    editor.patch_i32_le(data, entry + 32, len(replacement))
    editor.patch_i64_le(data, entry + 36, offset)
    return bytes(data)


def repair_alignment(original, rebuilt, provider):
    original_summary, original_meta, original_enc, original_key = editor.find_valid_key(original, provider)
    rebuilt_summary, rebuilt_meta, rebuilt_enc, rebuilt_key = editor.find_valid_key(rebuilt, provider)
    original_plain = bytearray(editor.DecryptionProvider.decrypt_ecb(original_key, original_enc))
    rebuilt_plain = bytearray(editor.DecryptionProvider.decrypt_ecb(rebuilt_key, rebuilt_enc))
    original_chunks, entry_size = editor.parse_rl_compressed_chunks(bytes(original_plain), original_meta.compressed_chunks_offset, package_size=original.stat().st_size, expected_uncompressed_offset=original_summary.depends_offset, return_entry_size=True)
    rebuilt_chunks, rebuilt_entry_size = editor.parse_rl_compressed_chunks(bytes(rebuilt_plain), rebuilt_meta.compressed_chunks_offset, package_size=rebuilt.stat().st_size, expected_uncompressed_offset=rebuilt_summary.depends_offset, return_entry_size=True)
    if entry_size != rebuilt_entry_size or len(original_chunks) != len(rebuilt_chunks):
        raise ValueError("Rebuilt package layout changed unexpectedly")
    delta = rebuilt_chunks[0].compressed_offset - original_chunks[0].compressed_offset
    if delta:
        if delta < 0 or delta > 64:
            raise ValueError(f"Unexpected encrypted header alignment delta {delta}")
        fixed = [editor.FCompressedChunk(c.uncompressed_offset, c.uncompressed_size, c.compressed_offset - delta, c.compressed_size) for c in rebuilt_chunks]
        table = editor.serialize_rl_chunk_table(fixed, rebuilt_entry_size)
        start = rebuilt_meta.compressed_chunks_offset
        rebuilt_plain[start:start + len(table)] = table
        encrypted = editor.DecryptionProvider.encrypt_ecb(rebuilt_key, bytes(rebuilt_plain))
        output = bytearray(rebuilt.read_bytes())
        enc_start = rebuilt_summary.name_offset
        output[enc_start:enc_start + len(rebuilt_enc)] = encrypted
        del output[enc_start + len(rebuilt_enc):enc_start + len(rebuilt_enc) + delta]
        offsets = editor._find_summary_offsets(bytes(output))
        editor.patch_i32_le(output, offsets["total_header_size_offset"], original_summary.total_header_size)
        output[:original_summary.name_offset] = original.read_bytes()[:original_summary.name_offset]
        rebuilt.write_bytes(output)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def package_network_identity(package):
    summary = package.summary
    return (
        summary.file_version,
        summary.licensee_version,
        tuple(summary.guid),
    )


def _arena_boost_actors(package):
    actors = {}
    for export in package.exports:
        path = package.resolve_object_path(export.table_index + 1)
        cls = package.resolve_object_path(export.class_index)
        if not (cls.endswith("VehiclePickup_Boost_TA") and
                path.startswith("TheWorld.PersistentLevel.")):
            continue
        archetype = package.resolve_object_path(export.archetype_index)
        if not archetype:
            raise ValueError(f"Boost actor has no archetype: {path}")
        actors[archetype] = (export.table_index, path.rsplit(".", 1)[-1])
    return actors


def _arena_audio_banks(package):
    banks = {}
    for export in package.exports:
        if package.export_class_name(export) != "AkBank":
            continue
        path = package.resolve_object_path(export.table_index + 1)
        root = path.split(".", 1)[0]
        banks[root] = export.table_index
    return banks


def _bank_role(name):
    lowered = name.lower()
    if lowered.startswith("mx_") and "stinger" in lowered:
        return "music_stingers"
    if lowered.startswith("sfx_amb_"):
        return "arena_ambience"
    return None


def _clear_required_bank_references(package, bank_indices, scratch):
    """Disable all cues whose external banks have no server-map counterpart."""
    bank_refs = {index + 1 for index in bank_indices}
    if not bank_refs:
        return package
    data = bytearray(package.file_bytes)
    changed = False
    for export in package.exports:
        for prop in editor.parse_serialized_properties(package, export, None):
            if prop.name != "RequiredBank" or prop.tag_type != "ObjectProperty":
                continue
            raw = package.object_data(export)
            if struct.unpack_from("<i", raw, prop.value_offset)[0] not in bank_refs:
                continue
            struct.pack_into("<i", data, export.serial_offset + prop.value_offset, 0)
            changed = True
            break
    if not changed:
        return package
    scratch.write_bytes(data)
    return editor.parse_decrypted_package(scratch)


def build_network_safe_arena_alias(source, donor, output, keys_dir):
    """Keep the donor scenery, but give every boost actor the server map's path."""
    temp = Path(tempfile.mkdtemp(prefix="rocketswap_arena_alias_"))
    try:
        _, source_package, _, _, source_encrypted = editor.resolve_input_package(
            source, temp / "source", keys_dir)
        _, donor_package, provider, _, donor_encrypted = editor.resolve_input_package(
            donor, temp / "donor", keys_dir)
        if not source_encrypted or not donor_encrypted or provider is None:
            raise ValueError("Arena aliases require supported encrypted Rocket League packages")
        source_actors = _arena_boost_actors(source_package)
        donor_actors = _arena_boost_actors(donor_package)
        if len(source_actors) != 34 or set(source_actors) != set(donor_actors):
            raise ValueError("The arenas do not share the standard 34-pad online layout")
        current = donor_package
        donor_indices = {key: value[0] for key, value in donor_actors.items()}
        for archetype in sorted(source_actors):
            wanted = source_actors[archetype][1]
            index = donor_indices[archetype]
            if current.resolve_name(current.exports[index].object_name) != wanted:
                current = editor.rename_export_fname(current, current.exports[index], wanted)
        # AkBank exports are embedded in the persistent map but use package-like
        # root names. After the map is aliased, a donor-only root can make UE3
        # request a nonexistent .upk (for example MX_TrainStation_Stingers).
        # Give arena-specific banks the corresponding server-map identity.
        source_banks = _arena_audio_banks(source_package)
        donor_banks = _arena_audio_banks(donor_package)
        scratch = temp / "arena-alias.upk"
        disabled_banks = sorted(set(donor_banks) - set(source_banks))
        current = _clear_required_bank_references(
            current, [donor_banks[name] for name in disabled_banks], scratch)
        editor.build_reencrypted_package(donor, current.file_bytes, provider, output)
        repair_alignment(donor, output, provider)
        # The package GUID is the server-selected map identity. It is outside the
        # encrypted payload, so copy it only after the donor has been rebuilt.
        rebuilt = bytearray(output.read_bytes())
        original = source.read_bytes()
        def guid_offset(data):
            if len(data) < 80 or struct.unpack_from("<I", data, 0)[0] != 0x9E2A83C1:
                raise ValueError("Invalid Unreal package header")
            length = struct.unpack_from("<i", data, 12)[0]
            return 16 + (length if length >= 0 else -length * 2) + 12 * 4
        out_offset, source_offset = guid_offset(rebuilt), guid_offset(original)
        rebuilt[out_offset:out_offset + 16] = original[source_offset:source_offset + 16]
        output.write_bytes(rebuilt)
        _, verified, _, _, encrypted = editor.resolve_input_package(
            output, temp / "verify", keys_dir)
        expected = {key: value[1] for key, value in source_actors.items()}
        actual = {key: value[1] for key, value in _arena_boost_actors(verified).items()}
        if not encrypted or tuple(verified.summary.guid) != tuple(source_package.summary.guid):
            raise ValueError("Arena alias verification changed the server package identity")
        if actual != expected:
            raise ValueError("Arena alias verification changed the server boost actor paths")
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def apply_palette(source, output, primary, accent, keys_dir, stock_overrides=None):
    stock_overrides = stock_overrides or [{}, {}]
    temp = Path(tempfile.mkdtemp(prefix="rocketswap_car_colors_"))
    try:
        _, package, provider, _, encrypted = editor.resolve_input_package(source, temp, keys_dir)
        if not encrypted or provider is None:
            raise ValueError("TAGame.upk is not a supported encrypted Rocket League package")
        original_identity = package_network_identity(package)
        current = package
        scratch = temp / "palette.upk"
        for target in TARGETS:
            export = find_export(current, target)
            colors = accent if target.endswith("Accent") else primary
            replacement = patch_export(current, export, colors, stock_overrides[1 if target.endswith("Accent") else 0])
            data = append_export(current, export, replacement)
            scratch.write_bytes(data)
            current = editor.parse_decrypted_package(scratch)
        editor.build_reencrypted_package(source, current.file_bytes, provider, output)
        repair_alignment(source, output, provider)
        # Palette edits change only existing export payloads. The writer's
        # "last_block_size" assignment changes opaque loader metadata (zero in
        # current stock TAGame) which our decoder does not consume. Preserve
        # the entire original loader prefix, not just when alignment changed.
        original_summary, _, _, _ = editor.find_valid_key(source, provider)
        rebuilt_summary, _, _, _ = editor.find_valid_key(output, provider)
        if (rebuilt_summary.name_offset != original_summary.name_offset or
                rebuilt_summary.depends_offset != original_summary.depends_offset or
                rebuilt_summary.total_header_size != original_summary.total_header_size):
            raise ValueError("Palette rebuild unexpectedly changed the loader layout")
        rebuilt_bytes = bytearray(output.read_bytes())
        rebuilt_bytes[:original_summary.name_offset] = source.read_bytes()[:original_summary.name_offset]
        output.write_bytes(rebuilt_bytes)
        _, verified, _, _, verified_encrypted = editor.resolve_input_package(
            output,
            temp / "verify",
            keys_dir,
        )
        if not verified_encrypted:
            raise ValueError("The rebuilt TAGame.upk is not encrypted")
        if package_network_identity(verified) != original_identity:
            raise ValueError(
                "The rebuilt TAGame.upk changed its Rocket League network package identity"
            )
        expected_payloads = {
            target: patch_export(package, find_export(package, target),
                                 accent if target.endswith("Accent") else primary,
                                 stock_overrides[1 if target.endswith("Accent") else 0])
            for target in TARGETS
        }
        if len(package.exports) != len(verified.exports):
            raise ValueError("Palette rebuild changed the export count")
        for original_export, rebuilt_export in zip(package.exports, verified.exports):
            path = package.resolve_object_path(original_export.table_index + 1)
            if verified.resolve_object_path(rebuilt_export.table_index + 1) != path:
                raise ValueError("Palette rebuild changed an export path")
            expected = expected_payloads.get(path, package.object_data(original_export))
            if verified.object_data(rebuilt_export) != expected:
                raise ValueError(f"Palette rebuild changed unexpected data: {path}")
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def _identity_json(identity):
    return [identity[0], identity[1], list(identity[2])]


def apply_arena_colors(source, output, colors, keys_dir, backup_path, restore):
    temp = Path(tempfile.mkdtemp(prefix="rocketswap_arena_colors_"))
    try:
        _, package, provider, _, encrypted = editor.resolve_input_package(source, temp, keys_dir)
        if not encrypted or provider is None:
            raise ValueError("TAGame.upk is not a supported encrypted Rocket League package")
        identity = package_network_identity(package)
        saved = None
        if backup_path.is_file():
            try:
                candidate = json.loads(backup_path.read_text(encoding="utf-8"))
                if candidate.get("identity") == _identity_json(identity):
                    saved = candidate
            except (OSError, ValueError, TypeError):
                saved = None

        if restore:
            if saved is None:
                raise ValueError("No matching original arena-color backup exists for this Rocket League build")
            colors = [[tuple(float(x) for x in entry) for entry in team["palette"]] for team in saved["teams"]]
        elif saved is None:
            teams = []
            for index, target in enumerate(ARENA_TARGETS):
                palette, font = read_arena_colors(package, find_export(package, target))
                colorblind_palette, colorblind_font = read_arena_colorblind_colors(package, find_export(package, target))
                lookup = read_arena_lookup(package, find_export(package, ARENA_LOOKUP_TARGETS[index]))
                _, car_default = read_arena_car_default(package, find_export(package, ARENA_CAR_COLOR_TARGETS[index]))
                teams.append({"palette": palette, "font": font,
                              "colorblind_palette": colorblind_palette,
                              "colorblind_font": colorblind_font,
                              "lookup": lookup, "car_default": car_default})
            backup_path.parent.mkdir(parents=True, exist_ok=True)
            backup_path.write_text(json.dumps({"identity": _identity_json(identity), "teams": teams}), encoding="utf-8")
        elif not restore and any("car_default" not in team or "colorblind_palette" not in team
                                 for team in saved["teams"]):
            # Upgrade older backups before changing newly-supported sources.
            for index, team in enumerate(saved["teams"]):
                if "car_default" not in team:
                    _, car_default = read_arena_car_default(package, find_export(package, ARENA_CAR_COLOR_TARGETS[index]))
                    team["car_default"] = car_default
                if "colorblind_palette" not in team:
                    palette, font = read_arena_colorblind_colors(package, find_export(package, ARENA_TARGETS[index]))
                    team["colorblind_palette"] = palette
                    team["colorblind_font"] = font
            backup_path.write_text(json.dumps(saved), encoding="utf-8")

        current = package
        scratch = temp / "arena-colors.upk"
        for team_index, (target, color) in enumerate(zip(ARENA_TARGETS, colors)):
            export = find_export(current, target)
            saved_font = saved["teams"][team_index]["font"] if restore else None
            colorblind_color = saved["teams"][team_index].get("colorblind_palette") if restore else color
            colorblind_font = saved["teams"][team_index].get("colorblind_font") if restore else None
            replacement = patch_arena_export(current, export, color, saved_font,
                                             colorblind_color, colorblind_font)
            scratch.write_bytes(append_export(current, export, replacement))
            current = editor.parse_decrypted_package(scratch)
            lookup_export = find_export(current, ARENA_LOOKUP_TARGETS[team_index])
            lookup_color = saved["teams"][team_index].get("lookup", color) if restore else color
            lookup_replacement = patch_arena_lookup(current, lookup_export, lookup_color)
            scratch.write_bytes(append_export(current, lookup_export, lookup_replacement))
            current = editor.parse_decrypted_package(scratch)
            car_export = find_export(current, ARENA_CAR_COLOR_TARGETS[team_index])
            car_color = saved["teams"][team_index]["car_default"] if restore else color
            car_replacement = patch_arena_car_default(current, car_export, car_color)
            scratch.write_bytes(append_export(current, car_export, car_replacement))
            current = editor.parse_decrypted_package(scratch)
        editor.build_reencrypted_package(source, current.file_bytes, provider, output)
        repair_alignment(source, output, provider)
        _, verified, _, _, verified_encrypted = editor.resolve_input_package(output, temp / "verify", keys_dir)
        if not verified_encrypted or package_network_identity(verified) != identity:
            raise ValueError("The rebuilt TAGame.upk did not preserve its Rocket League network identity")
        for index, (target, expected) in enumerate(zip(ARENA_TARGETS, colors)):
            palette, font = read_arena_colors(verified, find_export(verified, target))
            expected_palette = expected if len(expected) == 3 and isinstance(expected[0], (tuple, list)) else [expected] * 3
            if any(any(abs(actual[i] - wanted[i]) > 0.0001 for i in range(3)) for actual, wanted in zip(palette, expected_palette)):
                raise ValueError(f"Arena color verification failed for {target}")
            colorblind, colorblind_font = read_arena_colorblind_colors(verified, find_export(verified, target))
            original_colorblind, _ = read_arena_colorblind_colors(package, find_export(package, target))
            expected_colorblind = saved["teams"][index].get("colorblind_palette", original_colorblind) if restore else expected_palette
            if any(any(abs(actual[i] - wanted[i]) > 0.0001 for i in range(3)) for actual, wanted in zip(colorblind, expected_colorblind)):
                raise ValueError(f"Colorblind arena verification failed for {target}")
            lookup = read_arena_lookup(verified, find_export(verified, ARENA_LOOKUP_TARGETS[index]))
            expected_lookup = saved["teams"][index].get("lookup", expected_palette) if restore else expected_palette
            if any(any(abs(actual[i] - wanted[i]) > 0.0001 for i in range(3)) for actual, wanted in zip(lookup, expected_lookup)):
                raise ValueError(f"Scripted arena color verification failed for {ARENA_LOOKUP_TARGETS[index]}")
            _, car_default = read_arena_car_default(verified, find_export(verified, ARENA_CAR_COLOR_TARGETS[index]))
            expected_car = saved["teams"][index]["car_default"] if restore else expected_palette[0]
            if any(abs(car_default[i] - expected_car[i]) > 0.0001 for i in range(3)):
                raise ValueError(f"Post-login arena color verification failed for {ARENA_CAR_COLOR_TARGETS[index]}")
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def main():
    import sys
    if "--read-palette" in sys.argv:
        from car_color_reader import main as reader_main
        return reader_main()
    if "--session-apply" in sys.argv or "--session-restore" in sys.argv:
        from car_color_session import main as session_main
        return session_main()
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--primary")
    parser.add_argument("--accent")
    parser.add_argument("--restore-stock", action="store_true")
    parser.add_argument("--arena-blue")
    parser.add_argument("--arena-orange")
    parser.add_argument("--arena-restore-stock", action="store_true")
    parser.add_argument("--arena-backup", type=Path)
    parser.add_argument("--keys-dir", type=Path, default=Path.cwd())
    parser.add_argument("--arena-alias-donor", type=Path)
    args = parser.parse_args()
    if args.arena_alias_donor is not None:
        if any(value is not None for value in (args.primary, args.accent, args.arena_blue,
                                               args.arena_orange, args.arena_backup)) or \
                args.restore_stock or args.arena_restore_stock:
            parser.error("arena alias generation cannot be combined with palette options")
        build_network_safe_arena_alias(args.input, args.arena_alias_donor,
                                       args.output, args.keys_dir)
        print(f"Arena Alias: Verified online boost synchronization. SHA256 {sha256(args.output)}")
        return 0
    arena_mode = args.arena_blue is not None or args.arena_orange is not None or args.arena_restore_stock
    if arena_mode:
        if args.primary is not None or args.accent is not None or args.restore_stock:
            parser.error("arena colors cannot be combined with garage palette options")
        if args.arena_backup is None:
            parser.error("--arena-backup is required for arena colors")
        if args.arena_restore_stock:
            if args.arena_blue is not None or args.arena_orange is not None:
                parser.error("--arena-restore-stock cannot be combined with arena colors")
            colors = None
        else:
            if args.arena_blue is None or args.arena_orange is None:
                parser.error("--arena-blue and --arena-orange are both required")
            colors = [parse_color(args.arena_blue), parse_color(args.arena_orange)]
        apply_arena_colors(args.input, args.output, colors, args.keys_dir, args.arena_backup, args.arena_restore_stock)
        action = "restored" if args.arena_restore_stock else "updated"
        print(f"Arena Team Colors: Verified and {action}. SHA256 {sha256(args.output)}")
        return 0
    if args.restore_stock:
        if args.primary is not None or args.accent is not None:
            parser.error("--restore-stock cannot be combined with --primary or --accent")
        primary = []
        accent = []
    else:
        if args.primary is None or args.accent is None:
            parser.error("--primary and --accent are required unless --restore-stock is used")
        primary = parse_colors(args.primary, 10)
        accent = parse_colors(args.accent, 15)

    apply_palette(args.input, args.output, primary, accent, args.keys_dir)
    if args.restore_stock:
        print(f"Car Colors: Verified current-package stock palette restore. SHA256 {sha256(args.output)}")
    else:
        print(f"Car Colors: Verified {len(primary) // 10} custom row(s). SHA256 {sha256(args.output)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
