"""Per-instance wheel rotation using existing game symbols and local ownership.

No new imports, properties, functions, native hooks or class layouts. Body
templates have full-turn rotations, equivalent to zero; only those controls may
be changed. Stock suspension, steering, wheel spin and physics remain intact.
"""
import struct
from underglow_package import Code,Script,bytes_code,ref,integer,call,native,context,value

# UE rotators use 65536 units per full turn. Unlike object names/archetypes,
# these copied property values survive Rocket League's native AnimTree rebuild.
# Keep both full-turn components when writing camber so later callbacks can
# recognize and reset an instance without changing any unprepared body.
MARKER_ROTATION=(17*65536,29*65536)
CORNERS=('FL','FR','BL','BR')


def build_changes(p,degrees):
    from wheel_camber import normalize_camber
    degrees=normalize_camber(degrees)
    if degrees==0:return {}
    paths={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    paths.update({p.resolve_object_path(-i):-i for i in range(1,len(p.imports)+1)})
    def symbol(name):
        if name not in paths:raise ValueError('Missing local wheel appearance symbol: '+name)
        return paths[name]
    null=bytes_code(b'\x2a');self_=bytes_code(b'\x17')
    def member(obj,name):
        field=symbol(name);return value(context(obj,ref(0x01,field),field))
    def control(mesh,corner):
        # Same StringToName cast and FindSkelControl used by InitWheelControl.
        name=bytes_code(b'\x38\x60\x1f'+(corner+'WheelTranslateControl').encode()+b'\0')
        return ref(0x2e,symbol('Engine.SkelControlSingleBone'))+value(context(mesh,
            call(symbol('Engine.SkeletalMeshComponent.FindSkelControl'),name),
            symbol('Engine.SkeletalMeshComponent.FindSkelControl.ReturnValue')))
    roll=round(degrees*65536/360)
    result={}
    for target in ('CarMeshComponent_TA.InitWheelControls','Car_TA.OnControllerChanged',
                   'CarPreviewActor_TA.PostInitAnimTree'):
        index=symbol(target);raw=p.object_data(p.exports[index-1])
        memory,size=struct.unpack_from('<II',raw,40);stock=raw[48:48+size]
        if not stock.endswith(b'\x04\x0b\x4c'):raise ValueError('Unsupported local wheel callback return')
        if target.startswith('CarMesh'):
            mesh=self_;owner=ref(0x01,symbol('Engine.ActorComponent.Owner'))
            car=ref(0x2e,symbol('Car_TA'))+owner
            preview=ref(0x2e,symbol('CarPreviewActor_TA'))+owner
        elif target.startswith('CarPreview'):
            car=null;mesh=ref(0x01,symbol('CarPreviewActor_TA.CarMesh'));preview=self_
        else:
            car=self_;mesh=member(car,'Engine.Pawn.Mesh');preview=null
        script=Script()
        def log_value(message):return native(0xe7,message,bytes_code(b'\x48'),bytes_code(b'\x48'))
        def log(message):return log_value(bytes_code(b'\x1fRSWheelCamber: '+message.encode()+b'\0'))
        script.add(log(target));script.unless(native(0xce,mesh,null),'done')
        def rotations(local):
            for i,corner in enumerate(CORNERS):
                ctl=control(mesh,corner);label=('local' if local else 'reset')+corner
                script.unless(native(0xce,ctl,null),label)
                for component,marker in zip(('Pitch','Yaw'),MARKER_ROTATION):
                    # Stock StructMember encoding: property, owning struct,
                    # copy/modification flags, then the struct expression.
                    field=(ref(0x35,symbol('Core.Object.Rotator.'+component))+
                           Code(struct.pack('<i',symbol('Core.Object.Rotator')),8))
                    field+=bytes_code(b'\x00\x00')+member(ctl,'Engine.SkelControlSingleBone.BoneRotation')
                    script.unless(native(0x9a,field,integer(marker)),label)
                angle=(roll if i%2==0 else -roll) if local else 0
                rotation=bytes_code(b'\x22'+struct.pack('<iii',*MARKER_ROTATION,angle))
                # Let must surround the contextual lvalue. An assignment
                # INSIDE Context evaluates its InstanceVariable destination
                # against the callback's Stack.Object (mesh/car), corrupting
                # that object's unrelated field at BoneRotation's offset.
                # Stock scripts use: Let(Context(receiver, field), value).
                script.add(bytes_code(b'\x0f')+
                           member(ctl,'Engine.SkelControlSingleBone.BoneRotation')+rotation)
                if i==0:script.add(log('local owner applied' if local else 'marked instance reset'))
                script.mark(label)
        rotations(False)
        # Preview actors have no controller. Gameplay cars must have an actual
        # local player controller; locally simulated bots do not qualify.
        script.unless(native(0xcf,preview,null),'owned')
        script.unless(native(0xce,car,null),'done')
        controller=member(car,'Vehicle_TA.PlayerController')
        script.unless(native(0xce,controller,null),'done')
        is_local=value(context(controller,call(symbol('Engine.Controller.IsLocalPlayerController')),
            symbol('Engine.Controller.IsLocalPlayerController.ReturnValue')))
        script.unless(is_local,'done');script.mark('owned');rotations(True)
        script.mark('done');script.add(bytes_code(b'\x04\x0b\x4c'))
        appended=script.finish(memory-3)
        changed=bytearray(raw[:48]+stock[:-3]+appended.data+raw[48+size:])
        struct.pack_into('<II',changed,40,memory-3+appended.memory,size-3+len(appended.data))
        result[index]=bytes(changed)
    return result
