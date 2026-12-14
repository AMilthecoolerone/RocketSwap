"""Prepare zero-angle, marked suspension controls for local-instance camber."""
import json
import math
from pathlib import Path
import struct


def normalize_camber(value=0.0):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError('Wheel camber must be a finite number of degrees')
    return min(60.0, max(-60.0, float(value)))


def supported_bodies():
    return json.loads(Path(__file__).with_name('WheelCamberBodies.json').read_text('utf-8'))


def legacy_bodies():
    path = Path(__file__).with_name('WheelCamberBodiesLegacy.json')
    if not path.is_file():
        return {}
    return json.loads(path.read_text('utf-8'))


def selected_bodies(config, cooked, manifest):
    all_cars=config.get('camberAllCars',False)
    if not isinstance(all_cars,bool):raise ValueError('Choose selected car or all supported cars for camber')
    if all_cars:return {name:expected for name,expected in manifest.items() if (Path(cooked)/name).is_file()}
    name=config.get('camberBody','Body_Octane_SF.upk')
    if not isinstance(name,str) or name not in manifest:
        raise ValueError('Choose a supported car in Miscellaneous > Wheel Camber')
    if not (Path(cooked)/name).is_file():raise ValueError('The selected camber car package is missing: '+name)
    return {name:manifest[name]}


def private_tree_data(package, source_name, data):
    # Cooked bodies reuse Body_AT.Body_AT across files. Give this copy its own
    # root name while preserving all local object indices and header sizes.
    names=sorted(supported_bodies())
    private='RSC%04X' % names.index(source_name)
    encoded=b'Body_AT\x00'
    start=package.summary.name_offset;end=package.summary.import_offset
    blob=bytes(data[start:end])
    needle=struct.pack('<i',len(encoded))+encoded
    if blob.count(needle)==0:return data  # Body-specific namespaces are already isolated.
    if blob.count(needle)!=1:raise ValueError('Unsupported shared car animation namespace')
    at=start+blob.index(needle)+4
    data[at:at+len(encoded)]=private.encode('ascii')+b'\x00'
    return data


def build_changes(package, degrees):
    import rl_upk_editor as editor
    degrees=normalize_camber(degrees)
    if degrees==0:return {}
    names={n.name:i for i,n in enumerate(package.names)}
    def fname(name):return struct.pack('<ii',names[name],0)
    def boolean(name):return fname(name)+fname('BoolProperty')+struct.pack('<iiB',0,0,1)
    def space():return (fname('BoneRotationSpace')+fname('ByteProperty')+struct.pack('<ii',8,0)
                       +fname('EBoneControlSpace')+fname('BCS_ComponentSpace'))
    def rotation(angle):
        from local_wheel_camber import MARKER_ROTATION
        return (fname('BoneRotation')+fname('StructProperty')+struct.pack('<ii',12,0)
                +fname('Rotator')+struct.pack('<iii',*MARKER_ROTATION,angle))
    corners={'FLWheelTranslateControl':1,'FRWheelTranslateControl':-1,
             'BLWheelTranslateControl':1,'BRWheelTranslateControl':-1}
    changes={};found=set()
    for i,item in enumerate(package.exports,1):
        if package.export_class_name(item)!='SkelControlSingleBone':continue
        raw=package.object_data(item)
        end,fields,valid=editor._try_parse_property_stream(package,raw,4)
        if not valid or end!=len(raw):continue
        fields={f.name:f for f in fields}
        control=fields.get('ControlName')
        if not control or control.value not in corners:continue
        if control.value in found:raise ValueError('Ambiguous wheel parent animation control')
        if not fields.get('bApplyTranslation') or not fields['bApplyTranslation'].bool_value:
            raise ValueError('Wheel parent is not a suspension translation controller')
        added={'bApplyRotation':boolean('bApplyRotation'),'bAddRotation':boolean('bAddRotation'),
               'BoneRotationSpace':space(),'BoneRotation':rotation(0)}
        if any(name in fields for name in added):
            raise ValueError('The car already has a customized suspension rotation')
        changes[i]=raw[:-8]+b''.join(added.values())+raw[-8:]
        found.add(control.value)
    if found!=set(corners):raise ValueError('This car does not have four supported wheel parent controls')
    return changes


def build_body(source, target, keys, degrees, work):
    # Output changes here require bumping CAMBER_IMPLEMENTATION in appearance_cache.
    import native_avatar as avatar
    import rl_upk_editor as editor
    source=Path(source);target=Path(target);work=Path(work)
    expected=supported_bodies().get(source.name)
    if expected is None or avatar.digest(source)!=expected:
        raise ValueError('Unsupported or customized car package: '+source.name)
    provider=editor.DecryptionProvider(str(keys))
    plain=work/(source.stem+'.plain');checked=work/(source.stem+'.check')
    editor.unpack_package(str(source),str(plain),provider)
    package=editor.parse_decrypted_package(plain)
    changes=build_changes(package,degrees);data=bytearray(package.file_bytes)
    for i,raw in changes.items():
        item=package.exports[i-1]
        item.serial_offset=len(data);item.serial_size=len(raw);data+=raw
    table=b''.join(editor.serialize_export_entry(x,package.summary) for x in package.exports)
    if len(table)!=package.summary.depends_offset-package.summary.export_offset:
        raise ValueError('Car animation export layout changed')
    data[package.summary.export_offset:package.summary.depends_offset]=table
    data=private_tree_data(package,source.name,data)
    avatar.write_package(source,target,data,provider)
    editor.unpack_package(str(target),str(checked),provider)
    if checked.read_bytes()!=bytes(data):raise ValueError('Car animation package roundtrip failed')
    plain.unlink();checked.unlink()
    return dict(original=expected,applied=avatar.digest(target),modifiedExports=list(changes))
