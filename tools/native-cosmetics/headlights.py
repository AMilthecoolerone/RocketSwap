"""Per-local-car lamp parameters; original callback and remote cars stay intact."""
import struct
from underglow_package import Script,bytes_code,ref,number,call,native,context,value

def build_changes(p,color):
    symbols={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    symbols.update({p.resolve_object_path(-i):-i for i in range(1,len(p.imports)+1)})
    def sym(n):return symbols[n]
    null=bytes_code(b'\x2a')
    mesh=ref(0x2e,sym('Engine.MeshComponent'))+ref(0x2b,sym('CarMeshComponentBase_TA.ApplyAttributes.Target'))
    asset=ref(0x2e,sym('ProductAsset_Body_TA'))+ref(0x2b,sym('CarMeshComponentBase_TA.ApplyAttributes.Asset'))
    script=Script()
    script.unless(bytes_code(b'\x2d')+ref(1,sym('CarMeshComponentBase_TA.bLocalPlayer')),'done')
    script.unless(native(0xce,asset,null),'done');script.unless(native(0xce,mesh,null),'done')
    rgb=[int(color[i:i+2],16)/255 for i in (0,2,4)]
    rgb=[x/12.92 if x<=.04045 else ((x+.055)/1.055)**2.4 for x in rgb]
    name=bytes_code(b'\x38\x60\x1fHeadlightColor\0')
    linear=call(sym('Core.Object.MakeLinearColor'),*[number(x) for x in (*rgb,1.)])
    script.add(value(context(mesh,call(sym('Engine.MeshComponent.SetLinearColorParameter'),name,linear))))
    script.add(native(0xe7,bytes_code(b'\x1fRSHeadlights: local headlight color applied\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
    script.mark('done');script.add(bytes_code(b'\x04\x0b\x4c'))
    index=sym('CarMeshComponentBase_TA.ApplyAttributes');raw=p.object_data(p.exports[index-1])
    memory,size=struct.unpack_from('<II',raw,40);stock=raw[48:48+size]
    if not stock.endswith(b'\x04\x0b\x4c') or b'RSHeadlights:' in raw:raise ValueError('Unsupported headlight callback.')
    extra=script.finish(memory-3)
    result=bytearray(raw[:48]+stock[:-3]+extra.data+raw[48+size:])
    struct.pack_into('<II',result,40,memory-3+extra.memory,size-3+len(extra.data))
    return {index:bytes(result)}


def material_config(color,period=6.):
    # Paint and chassis use different shaders. Only the authored chassis
    # shader may receive a brightness override; never amplify paint RGB.
    return dict(mode="solid",color=color,period=period,
                scalarParameters={"HeadlightBrightness":64.},
                brightnessMaterialParent="MasterChassis_MAT")


def build(source,target,keys,work,color):
    # Create material instances before assigning the headlamp curve; a mesh
    # parameter write alone does not create instances on stock body materials.
    import wheel_trim
    config=dict(material_config(color),channels=["HeadlightColor"],copyTemplate=True,
                assetType="ProductAsset_Body_TA",extraAssetType="ProductAsset_Skin_TA",marker="RSHeadlightCurve")
    return wheel_trim.build(source,target,keys,config,work)
