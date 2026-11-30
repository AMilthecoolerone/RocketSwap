"""Embedded Shinjuku material/private cache for Fennec's default material.

Never patch a stock texture cache: stock decals may reference any body texture.
The mask stays a mask; its original compiled shader interprets its channels.
"""
import json
import os
import shutil
import struct
from pathlib import Path

DONOR = 'skin_grain_mono_A_SF.upk'
ROOT = 'skin_grain_rs00_A'
PRIVATE = ROOT + '.upk'
TEXTURE = 'Fennec_Mono_a_Body_Paintable_Mat_BaseColor'
PRELOAD_BLOCK = ('\r\n; RocketSwap isolated decal preload BEGIN\r\n'
                 '[Engine.StartupPackages]\r\n+Package=skin_grain_rs00_A\r\n'
                 '; RocketSwap isolated decal preload END\r\n')


def preload_path(config):
    if config.get('engineConfigPath'):
        return Path(config['engineConfigPath'])
    import ctypes
    documents = ctypes.create_unicode_buffer(32768)
    if ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, documents) != 0:
        raise ValueError('Cannot locate Rocket League Documents config')
    return Path(documents.value) / 'My Games/Rocket League/TAGame/Config/TAEngine.ini'


def preload_edit(config):
    path = preload_path(config)
    before = path.read_bytes() if path.exists() else b''
    encoding = 'utf-16-le' if before.startswith(b'\xff\xfe') else 'utf-8'
    if before.startswith(b'\xfe\xff'):
        encoding = 'utf-16-be'
    block = PRELOAD_BLOCK.encode(encoding)
    if 'RocketSwap isolated decal preload BEGIN'.encode(encoding) in before:
        raise ValueError('An earlier decal preload exists; restore it before applying')
    return path, before, block


def restore_preload(record):
    entry = record.get('preload')
    if not entry:
        return
    path = Path(entry['path'])
    if not path.exists():
        return
    block = bytes.fromhex(entry['blockHex'])
    current = path.read_bytes()
    if block not in current:
        # Refuse to silently leave a partly edited preload pointing at deleted files.
        if b'RocketSwap isolated decal preload BEGIN' in current or b'R\x00o\x00c\x00k\x00e\x00t\x00S\x00w\x00a\x00p\x00' in current:
            raise ValueError('The decal preload entry was edited; restore it manually first')
        return
    restored = current.replace(block, b'', 1)
    pending = path.with_suffix('.rocketswap-new')
    pending.write_bytes(restored)
    os.replace(pending, path)


def rename_slots(u, package, data, changes):
    offset = package.summary.name_offset
    for entry in package.names:
        original = u.serialize_name_entry(entry)
        if entry.index in changes:
            updated = u.serialize_name_entry(u.NameEntry(entry.index, changes[entry.index], entry.flags))
            if len(updated) != len(original):
                raise ValueError('Private material name must preserve the package layout')
            if data[offset:offset + len(original)] != original:
                raise ValueError('Unexpected name table layout')
            data[offset:offset + len(updated)] = updated
        offset += len(original)


def prepare(r, config, cooked, stage, keys, texconv):
    """Build only in staging. Caller owns commit/rollback of generated assets."""
    if int(config.get('bodyId', 0)) != 4284 or int(config.get('skinId', 0)) != 8913:
        raise ValueError('Isolated No Decal currently supports Fennec Shinjuku packs only')
    fields = config.get('decalFields', {})
    if len(fields) != 1 or next(iter(fields)).lower() not in ('skin', '1_diffuse_skin'):
        raise ValueError('This Shinjuku pack must contain exactly its original Skin mask')
    mask = Path(next(iter(fields.values())))
    if not mask.is_file():
        raise ValueError('The Shinjuku mask is missing')
    u = r.upk
    source = cooked / DONOR
    _, package, provider, _, encrypted = u.resolve_input_package(source, stage / 'donor', keys.parent)
    if not encrypted or provider is None:
        raise ValueError('Unsupported donor package encryption')
    data = bytearray(package.file_bytes)
    changes = {}
    caches = {}
    for entry in package.names:
        if entry.name.lower() == 'skin_grain_mono_a':
            changes[entry.index] = ROOT
        elif entry.name.lower() == 'skin_grain_mono_a_sf':
            changes[entry.index] = ROOT + '_SF'
    if ROOT not in changes.values():
        raise ValueError('Donor material root not found')
    found = False
    # Copy only referenced mip ranges, not multi-gigabyte stock cache files.
    for export in package.exports:
        if not package.resolve_object_path(export.class_index).endswith('.Texture2D'):
            continue
        name = package.resolve_name(export.object_name)
        info = r.parse_texture(package, name)
        selected = name == TEXTURE
        found |= selected
        if info.tfc_name:
            # Textures7 -> RSDecal07 keeps the original FName length.
            private_cache = 'RSDecal' + info.tfc_name[len('Textures'):].zfill(2)
            if len(private_cache) != len(info.tfc_name):
                raise ValueError('Unsupported donor cache name')
            caches.setdefault(private_cache, bytearray())
            for entry in package.names:
                if entry.name == info.tfc_name:
                    changes[entry.index] = private_cache
        for mip in info.mips:
            raw = None
            if selected:
                raw = r.encode_texture_mip(mask, mip.width, mip.height, info.format_name, stage, texconv)
                if len(raw) != mip.element_count:
                    raise ValueError('Mask mip size mismatch')
            if mip.offset64 is None:
                if selected:
                    if mip.data_offset is None or len(raw) != mip.disk_size:
                        raise ValueError('Unsupported inline mask layout')
                    start = export.serial_offset + mip.data_offset
                    data[start:start + len(raw)] = raw
                continue
            payload = r.build_tfc_payload(raw) if selected else r.read_file_range(
                cooked / (info.tfc_name + '.tfc'), mip.offset64, mip.disk_size)
            cache = caches[private_cache]
            struct.pack_into('<Q', data, export.serial_offset + mip.offset64_offset, len(cache))
            struct.pack_into('<I', data, export.serial_offset + mip.disk_size_offset, len(payload))
            cache.extend(payload)
    if not found:
        raise ValueError('Shinjuku mask texture not found')
    rename_slots(u, package, data, changes)
    output = stage / PRIVATE
    u.build_reencrypted_package(source, bytes(data), provider, output)
    generated = [output]
    for name, payload in caches.items():
        path = stage / (name + '.tfc')
        path.write_bytes(payload)
        generated.append(path)
    # Preserve all stock material/shader exports and all package table sizes.
    _, verified, _, _, _ = u.resolve_input_package(output, stage / 'verify-donor', keys.parent)
    for old, new in zip(package.exports, verified.exports):
        if not package.resolve_object_path(old.class_index).endswith('.Texture2D'):
            if package.object_data(old) != verified.object_data(new):
                raise ValueError('A donor shader/material changed unexpectedly')

    from embed_no_decal import embed
    body = cooked / 'body_grain_SF.upk'
    output_body = stage / body.name
    embed(r, body, output, output_body, stage, keys)
    return output_body, generated[1:]  # No external material package to load.


def _apply_unsafe_embedded_material(r, config):
    cooked, backup, work, keys, texconv = r.common_paths(config)
    stage = work / 'isolated-no-decal'
    stage.mkdir(parents=True, exist_ok=True)
    backup.mkdir(parents=True, exist_ok=True)
    record_path = backup / 'fennec_none_material.json'
    committed = []
    record = None
    try:
        if record_path.exists():
            raise ValueError('Restore the previous custom decal before applying')
        output, generated = prepare(r, config, cooked, stage, keys, texconv)
        if any((cooked / path.name).exists() for path in generated):
            raise ValueError('Private decal files already exist; restore before applying')
        live = cooked / output.name
        vanilla = backup / 'body_grain_SF.none-material.vanilla.upk'
        shutil.copy2(live, vanilla)
        record = dict(filePath=str(live), backupFile=str(vanilla),
                      vanillaSha256=r.sha256_bytes(vanilla.read_bytes()),
                      patchedSha256=r.sha256_bytes(output.read_bytes()),
                      generatedFiles=[dict(name=p.name, sha256=r.sha256_bytes(p.read_bytes())) for p in generated])
        record_path.write_text(json.dumps(record), encoding='utf-8')
        for path in generated:
            destination = cooked / path.name
            with destination.open('xb') as stream:
                committed.append(destination)
                stream.write(path.read_bytes())
        pending = live.with_suffix('.rocketswap-new')
        shutil.copy2(output, pending)
        os.replace(pending, live)
        return r.result(True, 'Embedded Fennec Shinjuku material installed in No Decal; in-game verification required.')
    except Exception as exc:
        # The body is committed last. Leave a recovery record if it was changed.
        try:
            if record:
                restore_preload(record)
        except Exception as restore_error:
            return r.result(False, f'{exc}; preload rollback failed: {restore_error}. Recovery record retained.')
        for path in committed:
            path.unlink(missing_ok=True)
        if committed and record_path.exists():
            record_path.unlink()
        return r.result(False, str(exc))


def apply(r, config):
    # Keep the direct helper safe too: its embedded cooked material caused a
    # reproducible Rocket League startup access violation. The experimental
    # implementation above remains for offline investigation only.
    return r.result(False, 'No Decal installation is disabled after a reproducible Rocket League startup crash. Original game files were not changed.')
