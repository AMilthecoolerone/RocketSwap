"""Embed the private cooked material in unused body-package table slots.

Keep all existing offsets, export IDs and shared textures unchanged. Reject
unknown serialized layouts rather than heuristically rewriting object indices.
"""
import dataclasses
import struct


def embed(r, body_path, donor_path, output, stage, keys):
    u = r.upk
    _, body, provider, _, _ = u.resolve_input_package(body_path, stage / 'embed-body', keys.parent)
    _, donor, _, _, _ = u.resolve_input_package(donor_path, stage / 'embed-donor', keys.parent)
    data = bytearray(body.file_bytes)
    names = [dataclasses.replace(n) for n in body.names]
    used = {e.object_name.name_index for e in body.exports}
    for e in body.imports:
        used.update((e.object_name.name_index, e.class_name.name_index, e.class_package.name_index))
    # Scan native data and unaligned tags across the package's observed object
    # instance-number range; export and import FNames are also reserved above.
    instance_limit = max(255, max(e.object_name.instance_number + 1 for e in body.exports))
    for e in body.exports:
        raw = body.object_data(e)
        for pos in range(max(0, len(raw) - 7)):
            index, number = struct.unpack_from('<ii', raw, pos)
            if 0 <= index < len(names) and 0 <= number <= instance_limit:
                used.add(index)
    available = sorted((n.index for n in names if n.index not in used), key=lambda i: len(names[i].name), reverse=True)
    existing_names = {n.name: n.index for n in names}
    missing = [n for n in donor.names if n.name not in existing_names]
    if len(available) < len(missing) + 1:
        raise ValueError('Insufficient unused name slots for embedded material')
    selected = available[:len(missing) + 1]
    budget = sum(len(u.serialize_name_entry(names[i])) for i in selected)
    for old, slot in zip(missing, selected):
        names[slot] = u.NameEntry(slot, old.name, old.flags)
        existing_names[old.name] = slot
    consumed = sum(len(u.serialize_name_entry(names[i])) for i in selected[:-1])
    padding = budget - consumed - 13  # FString length + terminator + name flags.
    if padding < 12:
        raise ValueError('Insufficient unused name-table bytes')
    slot = selected[-1]
    names[slot] = u.NameEntry(slot, 'RSReserved__' + '_' * (padding - 12), names[slot].flags)
    name_map = {n.index: existing_names[n.name] for n in donor.names}
    name_blob = b''.join(u.serialize_name_entry(n) for n in names)
    original_names = b''.join(u.serialize_name_entry(n) for n in body.names)
    if len(name_blob) != len(original_names):
        raise ValueError('Embedded material changed the body header size')
    data[body.summary.name_offset:body.summary.name_offset + len(name_blob)] = name_blob
    def fname(ref):
        return u.FNameRef(name_map[ref.name_index], ref.instance_number)

    imports = [dataclasses.replace(e) for e in body.imports]
    exports = [dataclasses.replace(e) for e in body.exports]
    free_imports = [i for i, e in enumerate(imports) if e.outer_index == 0 and
                    body.resolve_name(e.object_name) == 'None' and body.resolve_name(e.class_name) == 'None']
    free_exports = [i for i, e in enumerate(exports) if e.class_index == 0 and e.serial_size == 0 and
                    e.outer_index == 0 and body.resolve_name(e.object_name) == 'None' and not e.net_objects]
    paths = {body.resolve_object_path(i): i for i, e in enumerate(exports, 1) if e.class_index}
    paths.update({body.resolve_object_path(-i): -i for i, e in enumerate(imports, 1)
                  if body.resolve_name(e.object_name) != 'None'})
    objects = {0: 0}
    new_exports = []
    new_imports = []
    for index, e in enumerate(donor.exports, 1):
        path = donor.resolve_object_path(index)
        if path in paths:
            objects[index] = paths[path]
        else:
            cls = donor.resolve_object_path(e.class_index).split('.')[-1]
            if cls not in ('Material', 'MaterialInstanceConstant', 'Texture2D', 'Package') and not cls.startswith('MaterialExpression'):
                continue
            if not free_exports:
                raise ValueError('Insufficient unused export slots')
            slot = free_exports.pop(0)
            objects[index] = slot + 1
            paths[path] = slot + 1
            new_exports.append((index, slot))
    def obj(index):
        if index in objects:
            return objects[index]
        if index > 0:
            raise ValueError('Unmapped donor export')
        e = donor.imports[-index - 1]
        path = donor.resolve_object_path(index)
        if path in paths:
            objects[index] = paths[path]
            return paths[path]
        outer = obj(e.outer_index)
        if not free_imports:
            raise ValueError('Insufficient unused import slots')
        slot = free_imports.pop(0)
        imports[slot] = u.ImportEntry(slot, fname(e.class_package), fname(e.class_name), outer, fname(e.object_name))
        objects[index] = -slot - 1
        paths[path] = -slot - 1
        new_imports.append(slot)
        return -slot - 1

    def remap_serial(export):
        raw = bytearray(donor.object_data(export))
        def i32(pos):
            return struct.unpack_from('<i', raw, pos)[0]
        def put(pos, value):
            struct.pack_into('<i', raw, pos, value)
        def patch_name(pos):
            old = i32(pos)
            if old not in name_map:
                raise ValueError('Invalid serialized FName')
            put(pos, name_map[old])
        def tags(pos, limit):
            while pos + 8 <= limit:
                name = donor.names[i32(pos)].name
                patch_name(pos)
                if name == 'None':
                    return pos + 8
                kind = donor.names[i32(pos + 8)].name
                patch_name(pos + 8)
                size = i32(pos + 16)
                start = pos + 24
                struct_name = None
                if kind in ('StructProperty', 'ByteProperty'):
                    struct_name = donor.names[i32(start)].name
                    patch_name(start)
                    start += 8
                elif kind == 'BoolProperty':
                    start += 1
                end = start + size
                if size < 0 or end > limit:
                    raise ValueError('Invalid property bounds')
                if kind == 'ObjectProperty':
                    put(start, obj(i32(start)))
                elif kind == 'NameProperty' or (kind == 'ByteProperty' and size == 8):
                    patch_name(start)
                elif kind == 'StructProperty':
                    if struct_name not in ('Guid', 'LinearColor', 'Vector', 'Vector2D', 'Rotator', 'Color'):
                        if tags(start, end) != end:
                            raise ValueError('Unsupported struct: ' + str(struct_name))
                elif kind == 'ArrayProperty':
                    count = i32(start)
                    if name == 'Expressions':
                        if size != 4 + count * 4:
                            raise ValueError('Invalid expression array')
                        for at in range(start + 4, end, 4):
                            put(at, obj(i32(at)))
                    elif name in ('ScalarParameterValues', 'VectorParameterValues', 'TextureParameterValues', 'MaterialFunctionInfos'):
                        cursor = start + 4
                        for _ in range(count):
                            cursor = tags(cursor, end)
                        if cursor != end:
                            raise ValueError('Unsupported parameter array')
                    elif count != 0:
                        raise ValueError('Unsupported nonempty array: ' + name)
                elif kind not in ('IntProperty', 'FloatProperty', 'BoolProperty', 'ByteProperty', 'StrProperty'):
                    raise ValueError('Unsupported property: ' + kind)
                pos = end
            raise ValueError('Unterminated properties')
        end = tags(4, len(raw))
        cls = donor.resolve_object_path(export.class_index).split('.')[-1]
        if cls in ('Material', 'MaterialInstanceConstant'):
            # Supported cooked Shinjuku layout: two quality resources, each
            # retaining its shader GUID, with explicit texture references.
            if i32(end) != 3:
                raise ValueError('Unsupported material quality mask')
            cursor = end + 4
            for _ in range(2):
                if (i32(cursor), i32(cursor + 4), i32(cursor + 32)) != (0, 0, 9):
                    raise ValueError('Unsupported cooked material resource')
                for at in range(cursor + 36, cursor + 72, 4):
                    put(at, obj(i32(at)))
                cursor += 196
                if cls == 'MaterialInstanceConstant':
                    count = i32(cursor + 16)
                    if count != 13:
                        raise ValueError('Unsupported static switch layout')
                    for at in range(cursor + 20, cursor + 20 + 32 * count, 32):
                        patch_name(at)
                    cursor += 20 + 32 * count
                    if raw[cursor:cursor + 12] != bytes(12):
                        raise ValueError('Unsupported additional static parameters')
                    cursor += 12
            if cursor != len(raw):
                raise ValueError('Unexpected material native tail')
        elif cls != 'Texture2D' and raw[end:] not in (b'', bytes(4)):
            raise ValueError('Unsupported native tail: ' + cls)
        return raw

    # Only the isolated material graph is embedded; stock duplicate objects
    # resolve to existing body exports/imports and are never rewritten.
    for donor_index, slot in new_exports:
        old = donor.exports[donor_index - 1]
        raw = remap_serial(old)
        if old.net_objects:
            raise ValueError('Unsupported networked donor export')
        exports[slot] = dataclasses.replace(old, table_index=slot,
            class_index=obj(old.class_index), super_index=obj(old.super_index),
            outer_index=obj(old.outer_index), object_name=fname(old.object_name),
            archetype_index=obj(old.archetype_index), serial_offset=len(data), serial_size=len(raw))
        data.extend(raw)
    for table, original, offset, encode in [
        (imports, body.imports, body.summary.import_offset, u.serialize_import_entry),
        (exports, body.exports, body.summary.export_offset, u.serialize_export_entry)]:
        encoded = b''.join(encode(e, body.summary) for e in table)
        old = b''.join(encode(e, body.summary) for e in original)
        if len(encoded) != len(old):
            raise ValueError('Embedding changed a table size')
        data[offset:offset + len(old)] = encoded
    mesh_index = u.resolve_object_index_by_text(body, 'body_grain.Body_Grain_SK')
    mesh = body.exports[mesh_index - 1]
    if struct.unpack_from('<iii', body.object_data(mesh), 0x354) != (2, 158, 157):
        raise ValueError('Unsupported original mesh material list')
    mic = paths['skin_grain_rs00_A.MIC_Grain_Mono_A']
    struct.pack_into('<i', data, mesh.serial_offset + 0x35c, mic)
    u.build_reencrypted_package(body_path, bytes(data), provider, output)
    _, checked, _, _, _ = u.resolve_input_package(output, stage / 'embed-verify', keys.parent)
    if checked.resolve_object_path(mic) != 'skin_grain_rs00_A.MIC_Grain_Mono_A':
        raise ValueError('Embedded material reference verification failed')
    for i, old in enumerate(body.exports, 1):
        if old.serial_size and i != mesh_index and body.object_data(old) != checked.object_data(checked.exports[i - 1]):
            raise ValueError('Embedding modified an existing body object')
        if old.serial_size:
            before_props = [(p.name, p.value, p.struct_name) for p in u.parse_serialized_properties(body, old, None)]
            after_props = [(p.name, p.value, p.struct_name) for p in u.parse_serialized_properties(checked, checked.exports[i - 1], None)]
            if before_props != after_props:
                raise ValueError('Embedding changed an existing property reference: ' + body.resolve_object_path(i))
    return dict(materialExport=mic, addedExports=len(new_exports), addedImports=len(new_imports))
