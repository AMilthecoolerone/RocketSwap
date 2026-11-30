"""Offline probe: import Fennec's stock Shinjuku material into No Decal.

This makes no texture changes and is never called by the shipped Apply path.
It distinguishes external material loading from custom texture handling.
"""
import json
import os
import shutil
import struct
from pathlib import Path


def prepare(runtime, cooked, stage, keys):
    u = runtime.upk
    body_path = Path(cooked) / 'body_grain_SF.upk'
    donor_path = Path(cooked) / 'skin_grain_mono_A_SF.upk'
    _, body, provider, _, encrypted = u.resolve_input_package(
        body_path, stage / 'body', keys.parent)
    _, donor, _, _, _ = u.resolve_input_package(
        donor_path, stage / 'donor', keys.parent)
    if not encrypted or provider is None:
        raise ValueError('Unsupported body package encryption')
    donor_index = u.resolve_object_index_by_text(donor,
        'skin_grain_mono_A.MIC_Grain_Mono_A')
    if not donor_index:
        raise ValueError('Stock Shinjuku material not found')
    rebuilt, material_import = runtime._import_one_donor_object(
        body, donor, donor_index, 'skin_grain_mono_A_SF')
    if material_import >= 0:
        raise ValueError('Stock Shinjuku material was not imported')
    if rebuilt.resolve_object_path(material_import) != (
            'skin_grain_mono_A_SF.skin_grain_mono_A.MIC_Grain_Mono_A'):
        raise ValueError('Unexpected stock material import path')
    mesh_index = u.resolve_object_index_by_text(rebuilt, 'body_grain.Body_Grain_SK')
    mesh = rebuilt.exports[mesh_index - 1]
    if struct.unpack_from('<iii', rebuilt.object_data(mesh), 0x354) != (2, 158, 157):
        raise ValueError('Unexpected Fennec material slots')
    data = bytearray(rebuilt.file_bytes)
    struct.pack_into('<i', data, mesh.serial_offset + 0x35c, material_import)
    output = stage / 'body_grain_SF.upk'
    u.build_reencrypted_package(body_path, bytes(data), provider, output)
    _, checked, _, _, _ = u.resolve_input_package(output, stage / 'checked', keys.parent)
    actual = struct.unpack_from('<i', checked.object_data(checked.exports[mesh_index - 1]), 0x35c)[0]
    if actual != material_import:
        raise ValueError('Stock material import was not retained')
    return output, material_import


def apply_test(runtime, config):
    """Install the stock Shinjuku visual temporarily with the normal restore record."""
    cooked, backup, work, keys, _texconv = runtime.common_paths(config)
    record_path = backup / 'fennec_none_material.json'
    if record_path.exists():
        return runtime.result(False, 'Restore the current No Decal test before this probe.')
    backup.mkdir(parents=True, exist_ok=True)
    stage = work / 'stock-material-probe'
    stage.mkdir(parents=True, exist_ok=True)
    live = cooked / 'body_grain_SF.upk'
    vanilla = backup / 'body_grain_SF.none-material.vanilla.upk'
    try:
        output, _index = prepare(runtime, cooked, stage, keys)
        shutil.copy2(live, vanilla)
        record = dict(filePath=str(live), backupFile=str(vanilla),
                      vanillaSha256=runtime.sha256_bytes(vanilla.read_bytes()),
                      patchedSha256=runtime.sha256_bytes(output.read_bytes()),
                      generatedFiles=[])
        record_path.write_text(json.dumps(record), encoding='utf-8')
        pending = live.with_suffix('.rocketswap-new')
        shutil.copy2(output, pending)
        os.replace(pending, live)
        return runtime.result(True, 'Temporary stock Shinjuku material probe installed. This is not the custom decal.')
    except Exception as error:
        try:
            if record_path.exists():
                current = runtime.sha256_bytes(live.read_bytes())
                if current == record['patchedSha256']:
                    shutil.copy2(vanilla, live)
                elif current != record['vanillaSha256']:
                    raise ValueError('The body file changed during rollback; recovery record retained')
                record_path.unlink()
        except Exception as rollback_error:
            return runtime.result(False, f'{error}; rollback requires attention: {rollback_error}')
        return runtime.result(False, str(error))
