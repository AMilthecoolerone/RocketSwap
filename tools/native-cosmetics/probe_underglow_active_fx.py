"""Stage an active-car light and native category for manual renderer inspection.

Experimental: the point-light template is shared with the thumbnail scene.
Do not ship this probe as the underglow feature.
"""
from pathlib import Path
import json
import struct
import tempfile
import native_avatar as avatar
import probe_underglow_tab as tab
import rl_upk_editor as editor

ROOT = Path(__file__).resolve().parents[2]


def build():
    source = tab.SOURCE
    if avatar.digest(source) != tab.STOCK_HASH:
        source = ROOT/'diagnostics/native-cosmetics/live-underglow-tab-session/backups'/(tab.STOCK_HASH+'.upk')
    if avatar.digest(source) != tab.STOCK_HASH:
        raise ValueError('No verified original TAGame package')
    output = ROOT/'diagnostics/native-cosmetics/underglow-active-fx-probe'
    output.mkdir(parents=True, exist_ok=True)
    provider = editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder = Path(folder)
        plain = folder/'original.upk'
        editor.unpack_package(str(source), str(plain), provider)
        p = editor.parse_decrypted_package(plain)
        paths = {p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
        names = {n.name:i for i,n in enumerate(p.names)}
        def fn(name): return struct.pack('<ii',names[name],0)
        def fields(raw, offset):
            end, values, ok = editor._try_parse_property_stream(p,raw,offset)
            if not ok: raise ValueError('Unsupported component properties')
            return end, {f.name:f for f in values}
        changes = {}
        index, function, _ = tab.patch_function(p)
        changes[index] = function
        car_index = paths['FXActors.Car.Car_FXActor']
        light_index = paths['ThumbnailRenderers.Body_Scene.Body_Scene_9Arc3.PointLightComponent0']
        raw = p.object_data(p.exports[car_index-1])
        _, props = fields(raw,4)
        array = props['Attachments']
        count = struct.unpack_from('<i',raw,array.value_offset)[0]
        cursor = array.value_offset+4
        for _ in range(count):
            start = cursor
            cursor, attachment_fields = fields(raw,cursor)
        if cursor != array.value_offset+array.size:
            raise ValueError('Invalid active car attachment allocation')
        if struct.unpack_from('<i',raw,attachment_fields['Component'].value_offset)[0] != 0:
            raise ValueError('The final attachment is not an empty template')
        attachment = bytearray(raw[start:cursor])
        replacements = {
            'Name':fn('Underglow'),
            'Component':struct.pack('<i',light_index),
            'AttachAny':struct.pack('<ii',1,paths['FXActorEvents.Active']),
            'SocketOrBoneName':fn('chassis_jnt'),
            'OverrideAttachLocationOffset':struct.pack('<fff',0,0,-25),
        }
        for name, value in replacements.items():
            f = attachment_fields[name]
            if f.size != len(value): raise ValueError('Unexpected attachment field size')
            at = f.value_offset-start
            attachment[at:at+f.size] = value
        car = bytearray(raw[:cursor]+attachment+raw[cursor:])
        struct.pack_into('<i',car,array.tag_offset+16,array.size+len(attachment))
        struct.pack_into('<i',car,array.value_offset,count+1)
        changes[car_index] = bytes(car)
        original_light = p.object_data(p.exports[light_index-1])
        end, props = fields(original_light,8)
        # Drop the cached world transform from the scene's template; the car
        # attachment computes the moving component transform at runtime.
        light = bytearray(original_light[:8])
        values = list(props.values())
        for i, f in enumerate(values):
            stop = values[i+1].tag_offset if i+1<len(values) else end-8
            if f.name in ('CachedParentToWorld','LightmassSettings'): continue
            field = bytearray(original_light[f.tag_offset:stop])
            if f.name=='LightColor':
                field[f.value_offset-f.tag_offset:][:]  # offsets checked below
                field[f.value_offset-f.tag_offset:f.value_offset-f.tag_offset+4] = bytes((255,220,0,255))
            if f.name=='bEnabled': field[24] = 1
            light += field
        for name,value in [('Radius',230.0),('Brightness',5.0)]:
            if name in props: raise ValueError('Unexpected explicit point light setting')
            light += fn(name)+fn('FloatProperty')+struct.pack('<iif',4,0,value)
        light += fn('None')+original_light[end:]
        changes[light_index] = bytes(light)
        data = bytearray(p.file_bytes)
        for index,value in changes.items():
            item = p.exports[index-1]
            item.serial_offset = len(data)
            item.serial_size = len(value)
            data += value
        table = b''.join(editor.serialize_export_entry(x,p.summary) for x in p.exports)
        if len(table)!=p.summary.depends_offset-p.summary.export_offset:
            raise ValueError('Export table layout changed')
        data[p.summary.export_offset:p.summary.depends_offset] = table
        target = output/'TAGame.upk'
        avatar.write_package(source,target,data,provider)
        checked = folder/'checked.upk'
        editor.unpack_package(str(target),str(checked),provider)
        if checked.read_bytes()!=bytes(data): raise ValueError('Active FX package roundtrip failed')
        verify = editor.parse_decrypted_package(checked)
        original = editor.parse_decrypted_package(plain)
        for i,item in enumerate(verify.exports,1):
            expected = changes.get(i,original.object_data(original.exports[i-1]))
            if verify.object_data(item)!=expected: raise ValueError('An export failed verification')
        report = dict(status='offline-active-fx-probe',installed=False,
                      sourceSha256=tab.STOCK_HASH,outputSha256=avatar.digest(target),
                      modifiedExports=list(changes),attachmentsBefore=count,attachmentsAfter=count+1,
                      unverified=['visible moving ground light','scope','color controls','persistence'])
        (output/'verification.json').write_text(json.dumps(report,indent=2))
        print(json.dumps(report,indent=2))


if __name__=='__main__': build()
