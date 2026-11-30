"""Experimental Fennec default-material texture isolation.

Unlike the failed shader-graph embedding route, this keeps the stock body
material and shader byte-for-byte. A private Texture2D export/cache is wired
only to MIC_Body_Grain's Skin parameter; the shared BlankSkin is untouched.
This is staged-package research, not a verified in-game renderer.
"""
import dataclasses
import json
import os
import shutil
import struct
from pathlib import Path


BODY = 'body_grain_SF.upk'
ORIGINAL = 'Body_Grain_BlankSkin'
PRIVATE_TEXTURE = 'Body_Grain_RSNoDecalSkin'
PRIVATE_CACHE = 'RSDecal07'


def _private_names(u, package, data):
    names = [dataclasses.replace(entry) for entry in package.names]
    used = set()
    for export in package.exports:
        used.add(export.object_name.name_index)
        for pos in range(max(0, export.serial_size - 7)):
            index, number = struct.unpack_from('<ii', data, export.serial_offset + pos)
            if 0 <= index < len(names) and 0 <= number <= 255:
                used.add(index)
    for entry in package.imports:
        used.update((entry.object_name.name_index, entry.class_name.name_index,
                     entry.class_package.name_index))
    free = sorted((entry for entry in names if entry.index not in used),
                  key=lambda entry: len(u.serialize_name_entry(entry)), reverse=True)
    if len(free) < 3:
        raise ValueError('No safe name slots for a private body texture')
    selected = free[:3]
    replacements = [PRIVATE_TEXTURE, PRIVATE_CACHE]
    budget = sum(len(u.serialize_name_entry(entry)) for entry in selected)
    filler_length = budget - sum(len(name) + 13 for name in replacements) - 13
    if filler_length < 12:
        raise ValueError('Insufficient name-table space for private texture')
    replacements.append('RSReserved__' + '_' * (filler_length - 12))
    lookup = {}
    for entry, name in zip(selected, replacements):
        names[entry.index] = u.NameEntry(entry.index, name, entry.flags)
        lookup[name] = entry.index
    encoded = b''.join(u.serialize_name_entry(entry) for entry in names)
    original = b''.join(u.serialize_name_entry(entry) for entry in package.names)
    if len(encoded) != len(original):
        raise ValueError('Private texture changed the name-table size')
    data[package.summary.name_offset:package.summary.name_offset + len(original)] = encoded
    return lookup


def _skin_reference_offset(u, package, material):
    raw = package.object_data(material)
    parameter = next((item for item in u.parse_serialized_properties(package, material, None)
                      if item.name == 'TextureParameterValues'), None)
    if parameter is None:
        raise ValueError('Fennec body material has no texture parameter array')
    cursor = parameter.value_offset
    count = struct.unpack_from('<i', raw, cursor)[0]
    cursor += 4
    found = None
    for _ in range(count):
        parameter_name = None
        value_offset = None
        while cursor + 8 <= len(raw):
            name_index = struct.unpack_from('<i', raw, cursor)[0]
            if package.names[name_index].name == 'None':
                cursor += 8
                break
            kind_index, size = struct.unpack_from('<ii', raw, cursor + 8)[0], struct.unpack_from('<i', raw, cursor + 16)[0]
            name = package.names[name_index].name
            kind = package.names[kind_index].name
            start = cursor + 24
            if kind in ('StructProperty', 'ByteProperty'):
                start += 8
            elif kind == 'BoolProperty':
                start += 1
            if size < 0 or start + size > len(raw):
                raise ValueError('Invalid Fennec material parameter')
            if name == 'ParameterName' and kind == 'NameProperty':
                parameter_name = package.names[struct.unpack_from('<i', raw, start)[0]].name
            elif name == 'ParameterValue' and kind == 'ObjectProperty':
                value_offset = start
            cursor = start + size
        if parameter_name == 'Skin':
            if found is not None or value_offset is None:
                raise ValueError('Ambiguous Fennec Skin parameter')
            found = value_offset
    if found is None:
        raise ValueError('Fennec Skin parameter not found')
    return found


def _native_skin_references(runtime, package, material, original_index):
    """Locate the default MIC's two cooked quality-resource texture lists."""
    raw = package.object_data(material)
    _, properties_end = runtime.property_map(package, material)
    candidates = []
    for start in range(properties_end + 4, len(raw) - 96, 4):
        if struct.unpack_from('<iii', raw, start) != (0, 0, 3):
            continue
        count = struct.unpack_from('<i', raw, start + 32)[0]
        if count != 14 or start + 36 + count * 4 > len(raw):
            continue
        refs = struct.unpack_from('<' + 'i' * count, raw, start + 36)
        if refs.count(original_index) != 1:
            continue
        candidates.append(start + 36 + refs.index(original_index) * 4)
    if candidates != [1266, 2170]:
        raise ValueError('Unexpected Fennec cooked Skin resource layout')
    return candidates


def make_dark_mask(source, destination):
    """Experimental mask conversion for the stock Fennec body shader.

    The uploaded Shinjuku image assumes a different material: its opaque red
    regions became dark and its transparent background became white in the
    default body material. Invert that paint-mask relationship without touching
    the original image or any shared game texture.
    """
    from PIL import Image
    import numpy as np

    with Image.open(source) as image:
        pixels = np.array(image.convert('RGBA'), dtype=np.uint8)
    red = pixels[:, :, 0].copy()
    alpha = pixels[:, :, 3]
    background = alpha == 0
    cloud = (alpha >= 128) & (red >= 240) & (pixels[:, :, 1] < 40) & (pixels[:, :, 2] < 40)
    pixels[:, :, 0] = 255 - red
    pixels[:, :, 0][background] = 255
    pixels[:, :, 0][cloud] = 0
    pixels[:, :, 3] = 255
    Image.fromarray(pixels, 'RGBA').save(destination)
    return destination


def prepare(runtime, image, cooked, stage, keys, texconv, dark_variant=False):
    u = runtime.upk
    source = Path(cooked) / BODY
    _, package, provider, _, encrypted = u.resolve_input_package(source, stage / 'decode-body', keys.parent)
    if not encrypted or provider is None:
        raise ValueError('Unsupported Fennec package encryption')
    data = bytearray(package.file_bytes)
    if dark_variant:
        image = make_dark_mask(image, stage / 'dark-mask.png')
    names = _private_names(u, package, data)
    original = runtime.parse_texture(package, ORIGINAL)
    texture_index = original.export.table_index + 1
    material_index = u.resolve_object_index_by_text(package, 'body_grain.MIC_Body_Grain')
    if not material_index:
        raise ValueError('Fennec default material not found')
    material = package.exports[material_index - 1]
    skin_offset = _skin_reference_offset(u, package, material)
    if struct.unpack_from('<i', data, material.serial_offset + skin_offset)[0] != texture_index:
        raise ValueError('Fennec default Skin no longer references BlankSkin')
    native_offsets = _native_skin_references(runtime, package, material, texture_index)
    free = next((export for export in package.exports if export.class_index == 0 and
                 export.serial_size == 0 and export.outer_index == 0 and
                 package.resolve_name(export.object_name) == 'None' and not export.net_objects), None)
    if free is None:
        raise ValueError('No empty export slot for a private texture')
    private_index = free.table_index + 1
    cache = bytearray()
    raw = bytearray(package.object_data(original.export))
    props, _ = runtime.property_map(package, original.export)
    tfc = props.get('TextureFileCacheName')
    if tfc is None or str(tfc.value) != 'Textures7':
        raise ValueError('Unexpected Fennec BlankSkin cache')
    struct.pack_into('<i', raw, tfc.value_offset, names[PRIVATE_CACHE])
    for mip in original.mips:
        encoded = runtime.encode_texture_mip(image, mip.width, mip.height,
                                             original.format_name, stage, texconv)
        if len(encoded) != mip.element_count:
            raise ValueError('Private Skin mip size mismatch')
        if mip.offset64 is not None:
            payload = runtime.build_tfc_payload(encoded)
            struct.pack_into('<Q', raw, mip.offset64_offset, len(cache))
            struct.pack_into('<I', raw, mip.disk_size_offset, len(payload))
            cache.extend(payload)
        else:
            if mip.data_offset is None or mip.disk_size != len(encoded):
                raise ValueError('Unsupported inline Fennec Skin mip')
            raw[mip.data_offset:mip.data_offset + len(encoded)] = encoded
    struct.pack_into('<i', data, material.serial_offset + skin_offset, private_index)
    for offset in native_offsets:
        struct.pack_into('<i', data, material.serial_offset + offset, private_index)
    new_export = dataclasses.replace(original.export, table_index=free.table_index,
        object_name=u.FNameRef(names[PRIVATE_TEXTURE], 0),
        serial_offset=len(data), serial_size=len(raw))
    encoded_entry = u.serialize_export_entry(new_export, package.summary)
    old_entries = [u.serialize_export_entry(entry, package.summary) for entry in package.exports]
    if len(encoded_entry) != len(old_entries[free.table_index]):
        raise ValueError('Private texture changed the export-table size')
    entry_offset = package.summary.export_offset + sum(map(len, old_entries[:free.table_index]))
    data[entry_offset:entry_offset + len(encoded_entry)] = encoded_entry
    data.extend(raw)
    output = stage / BODY
    cache_output = stage / (PRIVATE_CACHE + '.tfc')
    cache_output.write_bytes(cache)
    u.build_reencrypted_package(source, bytes(data), provider, output)
    _, checked, _, _, _ = u.resolve_input_package(output, stage / 'verify-body', keys.parent)
    if checked.resolve_object_path(private_index) != 'body_grain.' + PRIVATE_TEXTURE:
        raise ValueError('Private texture export did not survive package rebuild')
    if struct.unpack_from('<i', checked.object_data(checked.exports[material_index - 1]), skin_offset)[0] != private_index:
        raise ValueError('Default material did not select the private texture')
    if any(struct.unpack_from('<i', checked.object_data(checked.exports[material_index - 1]), offset)[0] != private_index
           for offset in native_offsets):
        raise ValueError('Cooked material resources did not select the private texture')
    for index, export in enumerate(package.exports, 1):
        if not export.serial_size or index == material_index:
            continue
        if package.object_data(export) != checked.object_data(checked.exports[index - 1]):
            raise ValueError('An unrelated Fennec object changed')
    return output, cache_output


def apply(runtime, config):
    if int(config.get('bodyId', 0)) != 4284 or int(config.get('skinId', 0)) != 8913:
        return runtime.result(False, 'This private No Decal texture currently supports Fennec Shinjuku only.')
    fields = config.get('decalFields', {})
    if len(fields) != 1 or next(iter(fields)).lower() not in ('skin', '1_diffuse_skin'):
        return runtime.result(False, 'The Fennec pack must contain exactly one Skin image.')
    image = Path(next(iter(fields.values())))
    if not image.is_file():
        return runtime.result(False, 'The custom Skin image is missing.')
    cooked, backup, work, keys, texconv = runtime.common_paths(config)
    record_path = backup / 'fennec_none_material.json'
    live = cooked / BODY
    private_cache = cooked / (PRIVATE_CACHE + '.tfc')
    if record_path.exists() or private_cache.exists():
        return runtime.result(False, 'Restore the previous No Decal patch before applying another.')
    stage = work / 'private-no-decal-texture'
    stage.mkdir(parents=True, exist_ok=True)
    backup.mkdir(parents=True, exist_ok=True)
    vanilla = backup / 'body_grain_SF.none-material.vanilla.upk'
    try:
        output, cache = prepare(runtime, image, cooked, stage, keys, texconv,
                                bool(config.get('darkVariant', False)))
        shutil.copy2(live, vanilla)
        record = dict(filePath=str(live), backupFile=str(vanilla),
                      vanillaSha256=runtime.sha256_bytes(vanilla.read_bytes()),
                      patchedSha256=runtime.sha256_bytes(output.read_bytes()),
                      generatedFiles=[dict(name=private_cache.name,
                                           sha256=runtime.sha256_bytes(cache.read_bytes()))])
        record_path.write_text(json.dumps(record), encoding='utf-8')
        with cache.open('rb') as source_cache, private_cache.open('xb') as destination:
            shutil.copyfileobj(source_cache, destination)
        pending = live.with_suffix('.rocketswap-new')
        shutil.copy2(output, pending)
        os.replace(pending, live)
        return runtime.result(True, 'Private texture installed only on Fennec No Decal. In-game appearance is not yet verified.')
    except Exception as error:
        try:
            if record_path.exists():
                current_hash = runtime.sha256_bytes(live.read_bytes()) if live.exists() else ''
                if current_hash == record.get('patchedSha256'):
                    shutil.copy2(vanilla, live)
                elif current_hash != record.get('vanillaSha256'):
                    raise ValueError('The body package changed during rollback; recovery record retained')
                if private_cache.exists():
                    if runtime.sha256_bytes(private_cache.read_bytes()) != record['generatedFiles'][0]['sha256']:
                        raise ValueError('The private cache changed during rollback; recovery record retained')
                    private_cache.unlink()
                record_path.unlink()
        except Exception as recovery_error:
            return runtime.result(False, f'{error}; rollback requires attention: {recovery_error}')
        return runtime.result(False, str(error))
