"""Guarded game-thread loading from the stock body-initialization callback.

Stock body asset and mesh references remain untouched. A failed load does not
call SetSkeletalMesh, so the already-initialized stock car remains visible.
"""
import struct
from underglow_package import bytes_code, ref, call, native, context, value, integer, Script


def build_changes(package, mesh_path):
    paths={package.resolve_object_path(i):i for i in range(1,len(package.exports)+1)}
    paths.update({package.resolve_object_path(-i):-i for i in range(1,len(package.imports)+1)})
    def symbol(name):
        if name not in paths: raise ValueError('Missing model-loader symbol: '+name)
        return paths[name]
    def string(text): return bytes_code(b'\x1f'+text.encode('ascii')+b'\0')
    def log(text): return native(0xe7,string('RSCarModel: '+text),bytes_code(b'\x48'),bytes_code(b'\x48'))
    def member(obj,name):
        i=symbol(name)
        return value(context(obj,ref(0x01,i),i))
    null=bytes_code(b'\x2a')
    asset=ref(0x01,symbol('CarMeshComponentBase_TA.BodyAsset'))
    product=value(context(asset,call(symbol('ProductAsset_TA.GetProduct')),symbol('ProductAsset_TA.GetProduct.ReturnValue')))
    product_id=value(context(product,call(symbol('Product_TA.GetID')),symbol('Product_TA.GetID.ReturnValue')))
    cls=ref(0x20,symbol('Engine.SkeletalMesh'))
    dynamic=ref(0x2e,symbol('Engine.SkeletalMesh'))+call(symbol('Core.Object.DynamicLoadObject'),string(mesh_path),cls,bytes_code(b'\x27'))
    seekfree=ref(0x2e,symbol('Engine.SkeletalMesh'))+call(symbol('Core.Object.LoadSeekFreeObject'),cls,string(mesh_path))
    i=symbol('CarMeshComponentBase_TA.InitBodyAsset')
    raw=package.object_data(package.exports[i-1]);memory,size=struct.unpack_from('<II',raw,40)
    stock=raw[48:48+size]
    if not stock.endswith(b'\x04\x0b\x4c') or b'RSCarModel:' in raw:
        raise ValueError('Unsupported or already-patched car initialization callback.')
    script=Script()
    script.add(log('callback '+mesh_path))
    local=bytes_code(b'\x2d')+ref(0x01,symbol('CarMeshComponentBase_TA.bLocalPlayer'))
    script.unless(local,'done')
    script.unless(native(0xce,asset,null),'done')
    script.unless(native(0xce,product,null),'done')
    script.unless(native(0x9a,product_id,integer(23)),'done')
    script.add(log('attempt '+mesh_path))
    script.unless(native(0xce,dynamic,null),'seek')
    script.add(call(symbol('Engine.SkeletalMeshComponent.SetSkeletalMesh'),dynamic,bytes_code(b'\x28')))
    script.add(log('dynamic applied '+mesh_path))
    # An unconditional jump represented by a jump-if-not of literal false.
    script.unless(bytes_code(b'\x28'),'done')
    script.mark('seek')
    script.unless(native(0xce,seekfree,null),'failed')
    script.add(call(symbol('Engine.SkeletalMeshComponent.SetSkeletalMesh'),seekfree,bytes_code(b'\x28')))
    script.add(log('seekfree applied '+mesh_path))
    script.unless(bytes_code(b'\x28'),'done')
    script.mark('failed');script.add(log('load failed; stock retained '+mesh_path))
    script.mark('done');script.add(bytes_code(b'\x04\x0b\x4c'))
    appended=script.finish(memory-3)
    changed=bytearray(raw[:48]+stock[:-3]+appended.data+raw[48+size:])
    struct.pack_into('<II',changed,40,memory-3+appended.memory,size-3+len(appended.data))
    return {i:bytes(changed)}


def finish_visuals(package, engine, mesh_path, spec):
    """Restore mesh-authored materials and honor HideWheels after stock updates.

    Append-only callbacks keep stock branch targets and non-custom cars intact.
    Import descriptors are copied from the shipped Engine package.
    """
    import rl_upk_editor as u
    from wheel_trim import array_element
    names=list(package.names); imports=list(package.imports)
    paths={package.resolve_object_path(-i):-i for i in range(1,len(imports)+1)}
    paths.update({package.resolve_object_path(i):i for i in range(1,len(package.exports)+1)
                  if package.export_class_name(package.exports[i-1])=='Package'})
    engine_paths={engine.resolve_object_path(i):i for i in range(1,len(engine.exports)+1)}
    def external(path):
        scoped='Engine.'+path if path else 'Engine'
        if scoped in paths:return paths[scoped]
        if path:
            e=engine.exports[engine_paths[path]-1]
            outer=external(engine.resolve_object_path(e.outer_index)) if e.outer_index else external('')
            cls=engine.export_class_name(e); name=engine.resolve_name(e.object_name)
            cp='Engine' if e.class_index>0 else u._class_package_and_name_for_ref(engine,e.class_index)[0]
        else:outer=0;cls='Package';name='Engine';cp='Core'
        def fname(text):return u.FNameRef(u._ensure_name_entry(names,text).name_index,-1)
        imports.append(u.ImportEntry(len(imports),fname(cp),fname(cls),outer,fname(name)))
        paths[scoped]=-len(imports);return -len(imports)
    for path in ['SkeletalMesh.Materials','PrimitiveComponent.SetHidden','PrimitiveComponent.SetScale','StaticMeshComponent','StaticMeshComponent.SetStaticMesh','MeshComponent.SetMaterial']:external(path)
    merged=u.parse_decrypted_package_bytes(package.file_path,u._replace_header_tables(package,names,imports))
    symbols={merged.resolve_object_path(i):i for i in range(1,len(merged.exports)+1)}
    symbols.update({merged.resolve_object_path(-i):-i for i in range(1,len(merged.imports)+1)})
    def sym(n):return symbols[n]
    mesh=ref(0x01,sym('Engine.SkeletalMeshComponent.SkeletalMesh'))
    null=bytes_code(b'\x2a')
    def guard(script):
        script.unless(bytes_code(b'\x2d')+ref(0x01,sym('CarMeshComponentBase_TA.bLocalPlayer')),'done')
        script.unless(native(0xce,mesh,null),'done')
        # Compare actual loaded mesh path through the loader, so failed loads and
        # all other bodies retain their complete original appearance.
        cls=ref(0x20,sym('Engine.SkeletalMesh'))
        expected=ref(0x2e,sym('Engine.SkeletalMesh'))+call(sym('Core.Object.DynamicLoadObject'),bytes_code(b'\x1f'+mesh_path.encode('ascii')+b'\0'),cls,bytes_code(b'\x27'))
        script.unless(native(0xcf,mesh,expected),'done')
    changes={}
    callbacks=['CarMeshComponentBase_TA.ApplyPaintSettings']
    if spec.get('hidewheels',False):callbacks.append('CarMeshComponentBase_TA.CreateWheelMeshes')
    for name in callbacks:
        i=sym(name);raw=merged.object_data(merged.exports[i-1]);memory,size=struct.unpack_from('<II',raw,40);stock=raw[48:48+size]
        if not stock.endswith(b'\x04\x0b\x4c'):raise ValueError('Unsupported custom-car appearance callback.')
        script=Script();guard(script)
        message='RSCarVisual: matched '+name+' '+mesh_path
        script.add(native(0xe7,bytes_code(b'\x1f'+message.encode('ascii')+b'\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
        if name.endswith('ApplyPaintSettings'):
            # Reset the component's override array to the mesh's authored slots.
            # Reusing Octane MIDs here paints imported characters orange/black.
            authored=value(context(mesh,ref(0x01,sym('Engine.SkeletalMesh.Materials')),sym('Engine.SkeletalMesh.Materials')))
            for slot in range(32):
                # SetMaterial notifies the renderer; writing Materials directly
                # would leave a stale render proxy until a later refresh.
                script.unless(native(0x9a,bytes_code(b'\x57\x01')+authored,integer(slot)),'material'+str(slot))
                script.unless(bytes_code(b'\x28'),'materialsDone')
                script.mark('material'+str(slot))
                script.add(call(sym('Engine.MeshComponent.SetMaterial'),integer(slot),array_element(integer(slot),authored)))
            script.mark('materialsDone')

        if spec.get('hidewheels',False):
            wheels=ref(0x01,sym('CarMeshComponentBase_TA.WheelMeshes'))
            # Do not assume four entries: the game may include extra visual
            # wheel components. Bound the traversal and test length before indexing.
            for index in range(32):
                script.unless(native(0x9a,bytes_code(b'\x57\x01')+wheels,integer(index)),'wheelPresent'+str(index))
                script.unless(bytes_code(b'\x28'),'done')
                script.mark('wheelPresent'+str(index))
                wheel=array_element(integer(index),wheels)
                script.unless(native(0xce,wheel,null),'next'+str(index))
                static=ref(0x2e,sym('Engine.StaticMeshComponent'))+wheel
                script.unless(native(0xce,static,null),'nonstatic'+str(index))
                # Match the custom-model loader's removal semantics: an empty
                # wheel render resource cannot be re-shown by later updates.
                script.add(value(context(static,call(sym('Engine.StaticMeshComponent.SetStaticMesh'),null,bytes_code(b'\x28')))))
                msg='RSCarVisual: removed wheel mesh '+str(index)
                script.add(native(0xe7,bytes_code(b'\x1f'+msg.encode('ascii')+b'\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
                script.mark('nonstatic'+str(index))
                script.add(value(context(wheel,call(sym('Engine.PrimitiveComponent.SetHidden'),bytes_code(b'\x27')))))
                # Hidden wheel meshes can still leave independently rendered hub
                # attachments. Collapse the visual parent so inherited child
                # geometry also disappears; vehicle collision/handling is untouched.
                script.add(value(context(wheel,call(sym('Engine.PrimitiveComponent.SetScale'),bytes_code(b'\x1e\x00\x00\x00\x00')))))
                script.mark('next'+str(index))
        script.mark('done');script.add(bytes_code(b'\x04\x0b\x4c'));code=script.finish(memory-3)
        changed=bytearray(raw[:48]+stock[:-3]+code.data+raw[48+size:])
        struct.pack_into('<II',changed,40,memory-3+code.memory,size-3+len(code.data));changes[i]=bytes(changed)
    return merged,changes


def build(source,output,keys,mesh_path,work,spec=None):
    import rl_upk_editor as u
    import native_avatar as avatar
    from pathlib import Path
    provider=u.DecryptionProvider(str(keys));work=Path(work)
    plain=work/'runtime.plain';check=work/'runtime.check'
    u.unpack_package(str(source),str(plain),provider)
    p=u.parse_decrypted_package(plain)
    engine_plain=work/'engine.plain'
    u.unpack_package(str(Path(source).with_name('Engine.upk')),str(engine_plain),provider)
    p,visuals=finish_visuals(p,u.parse_decrypted_package(engine_plain),mesh_path,spec or {})
    data=bytearray(p.file_bytes)
    changes=build_changes(p,mesh_path)
    changes.update(visuals)
    for i,raw in changes.items():
        e=p.exports[i-1];e.serial_offset=len(data);e.serial_size=len(raw);data+=raw
    table=b''.join(u.serialize_export_entry(e,p.summary) for e in p.exports)
    if len(table)!=p.summary.depends_offset-p.summary.export_offset:
        raise ValueError('Car runtime export table size changed.')
    data[p.summary.export_offset:p.summary.depends_offset]=table
    # Visual cleanup adds Engine imports, so the export-only writer cannot
    # restore the old header. Preserve only the opaque loader block field.
    import io
    u.build_reencrypted_package(Path(source),bytes(data),provider,Path(output))
    original=Path(source).read_bytes();rebuilt=bytearray(Path(output).read_bytes())
    at=u._find_file_compression_metadata_offsets(io.BytesIO(original))['last_block_size_offset']
    rebuilt[at:at+4]=original[at:at+4];Path(output).write_bytes(rebuilt)
    u.unpack_package(str(output),str(check),provider)
    if check.read_bytes()[p.summary.name_offset:]!=data[p.summary.name_offset:]: raise ValueError('Car runtime byte roundtrip failed.')
    return dict(applied=avatar.digest(output),original=avatar.digest(source))
