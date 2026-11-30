"""Build an isolated native-light experiment. Never installs or enables it.

This is a renderer probe, not a completed underglow feature. It appends an
Active-state point-light attachment to the common car FX archetype. A successful
package roundtrip does not establish that the game instantiates that attachment.
"""
from pathlib import Path
import hashlib
import json
import struct
import tempfile

import native_avatar as avatar
import rl_upk_editor as editor

ROOT = Path(__file__).resolve().parents[2]
SOURCE = Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole\Startup.upk')


def props(package, raw, offset):
    end, fields, valid = editor._try_parse_property_stream(package, raw, offset)
    if not valid:
        raise ValueError('Unsupported serialized attachment')
    return end, {field.name: field for field in fields}


def build():
    before = avatar.digest(SOURCE)
    if before != avatar.STOCK['Startup.upk']:
        raise ValueError('Restore the supported stock Startup package first')
    output = ROOT / 'diagnostics/native-cosmetics/underglow-probe'
    output.mkdir(parents=True, exist_ok=True)
    keys = ROOT / 'assets/tools/custom-textures/keys.txt'
    provider = editor.DecryptionProvider(str(keys))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder = Path(folder)
        plain = folder / 'Startup.plain'
        editor.unpack_package(str(SOURCE), str(plain), provider)
        package = editor.parse_decrypted_package(plain)
        paths = {package.resolve_object_path(i): i for i in range(1, len(package.exports)+1)}
        car_index = paths['Buff_Supersonic.Prototype.Car_FXActor_Proto']
        fx_index = paths['Buff_Supersonic.FXActors.Supersonic_FXActor']
        light_index = paths['Buff_Supersonic.FXActors.Supersonic_FXActor.PointLightComponent_X_11']
        car = package.exports[car_index-1]
        original_car = package.object_data(car)
        _, car_props = props(package, original_car, 4)
        donor = package.object_data(package.exports[fx_index-1])
        _, fx_props = props(package, donor, 4)
        cursor = fx_props['Attachments'].value_offset + 4
        cursor, _ = props(package, donor, cursor)
        end, fields = props(package, donor, cursor)
        component = struct.unpack_from('<i', donor, fields['Component'].value_offset)[0]
        if component != light_index:
            raise ValueError('The donor attachment is not the expected point light')
        attachment = bytearray(donor[cursor:end])
        active = next(-i for i in range(1, len(package.imports)+1)
                      if package.resolve_object_path(-i) == 'FXActorEvents.Active')
        state_offset = fields['AttachAny'].value_offset - cursor
        if struct.unpack_from('<i', attachment, state_offset)[0] != 1:
            raise ValueError('Unexpected point-light activation state count')
        struct.pack_into('<i', attachment, state_offset + 4, active)
        # Keep every existing attachment intact, append the probe and relocate
        # only this non-bulk-data export. All existing export offsets stay fixed.
        array = car_props['Attachments']
        insertion = array.value_offset + array.size
        modified_car = bytearray(original_car[:insertion] + attachment + original_car[insertion:])
        struct.pack_into('<i', modified_car, array.tag_offset+16, array.size+len(attachment))
        count = struct.unpack_from('<i', modified_car, array.value_offset)[0]
        struct.pack_into('<i', modified_car, array.value_offset, count+1)
        data = bytearray(package.file_bytes)
        car.serial_offset = len(data)
        car.serial_size = len(modified_car)
        data += modified_car
        light = package.exports[light_index-1]
        _, light_props = props(package, package.object_data(light), 8)
        for name, raw in [('BrightnessOverTime', struct.pack('<i', 0)),
                          ('Radius', struct.pack('<f', 230)),
                          ('Brightness', struct.pack('<f', 2)),
                          ('LightColor', bytes((255, 220, 0, 255)))]:
            field = light_props[name]
            at = light.serial_offset + field.value_offset
            data[at:at+field.size] = raw
        table = b''.join(editor.serialize_export_entry(x, package.summary) for x in package.exports)
        if len(table) != package.summary.depends_offset-package.summary.export_offset:
            raise ValueError('Unexpected export table layout')
        data[package.summary.export_offset:package.summary.depends_offset] = table
        result = output / 'Startup.upk'
        avatar.write_package(SOURCE, result, data, provider)
        verified = folder / 'verified.upk'
        editor.unpack_package(str(result), str(verified), provider)
        check = editor.parse_decrypted_package(verified)
        if check.object_data(check.exports[car_index-1]) != modified_car:
            raise ValueError('Car attachment roundtrip failed')
        for i, item in enumerate(check.exports):
            if i not in (car_index-1, light_index-1):
                if check.object_data(item) != package.object_data(package.exports[i]):
                    raise ValueError('An unrelated export changed')
        assert avatar.digest(SOURCE) == before
        report = {'status': 'offline-probe-only', 'installed': False,
                  'sourceSha256': before, 'outputSha256': avatar.digest(result),
                  'attachmentsBefore': count, 'attachmentsAfter': count+1,
                  'unchangedOtherExports': len(package.exports)-2,
                  'unverified': ['visible light in game', 'local player scope',
                                 'garage section', 'independent team colors', 'equip and persistence']}
        (output/'verification.json').write_text(json.dumps(report, indent=2))
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    build()
