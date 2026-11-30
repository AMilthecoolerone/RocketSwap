"""Wheel-only material color override using the engine's native curve player."""
from pathlib import Path
import colorsys
import math
import struct
import re
import rl_upk_editor as u
from underglow_package import Code,bytes_code,ref,integer,number,call,context,value,native,Script


def settings(raw):
    enabled=raw.get('enabled',False)
    mode=raw.get('mode','solid')
    color=raw.get('color','A277FF').lstrip('#')
    period=raw.get('period',6.0)
    if type(enabled) is not bool or mode not in ('solid','rainbow'):
        raise ValueError('Invalid wheel-trim mode.')
    if len(color)!=6 or any(c not in '0123456789abcdefABCDEF' for c in color):
        raise ValueError('Enter a six-digit wheel color.')
    if isinstance(period,bool) or not isinstance(period,(float,int)) or not math.isfinite(period) or not 1<=period<=30:
        raise ValueError('Rainbow cycle must be between 1 and 30 seconds.')
    return dict(enabled=enabled,mode=mode,color=color.upper(),period=float(period))


def curve(config):
    if config['mode']=='rainbow':
        return [(config['period']*i/6,colorsys.hsv_to_rgb(((i%6)/6+config.get('phase',0.))%1.,1,1)) for i in range(7)]
    def linear(n): return n/12.92 if n<=.04045 else ((n+.055)/1.055)**2.4
    intensity=config.get('intensity',1.0)
    if isinstance(intensity,bool) or not isinstance(intensity,(int,float)) or not math.isfinite(intensity) or not 0<intensity<=32:
        raise ValueError('Invalid material color intensity.')
    rgb=tuple(linear(int(config['color'][i:i+2],16)/255)*intensity for i in (0,2,4))
    return [(0.0,rgb),(config['period'],rgb)]


def array_element(index,array):
    # Extended array operation 0, followed by RL's element-access flag.
    return bytes_code(b'\x57\x00\x00')+index+array


def build_changes(p,engine,config,phase='full'):
    """Add only the required Engine symbols and one private curve template."""
    channels=tuple(config.get('channels',('RimColor','CustomColor','PaintColor')))
    body_type=config.get('assetType','ProductAsset_Wheel_TA')
    marker=config.get('marker','RSWheelTrimCurve')
    names=list(p.names);imports=list(p.imports)
    paths={p.resolve_object_path(-i):-i for i in range(1,len(imports)+1)}
    # TAGame already contains its Engine package as an export. Reuse that same
    # package root rather than adding an unresolved duplicate import.
    paths.update({p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)
                  if p.export_class_name(p.exports[i-1])=='Package'})
    engine_paths={engine.resolve_object_path(i):i for i in range(1,len(engine.exports)+1)}
    def external(path):
        scoped='Engine.'+path if path else 'Engine'
        if scoped in paths:return paths[scoped]
        if path=='':outer=0;cls='Package';name='Engine';class_package='Core'
        else:
            index=engine_paths[path];e=engine.exports[index-1]
            outer=external(engine.resolve_object_path(e.outer_index)) if e.outer_index else external('')
            cls=engine.export_class_name(e);name=engine.resolve_name(e.object_name)
            class_package='Engine' if e.class_index>0 else u._class_package_and_name_for_ref(engine,e.class_index)[0]
        # FNameRef stores the number with a -1 bias; zero here would serialize
        # suffix _0. The editor's display resolver hides that distinction, so
        # path-only checks previously accepted imports the actual game rejected.
        def unsuffixed(text):return u.FNameRef(u._ensure_name_entry(names,text).name_index,-1)
        cp=unsuffixed(class_package)
        cn=unsuffixed(cls)
        on=unsuffixed(name)
        imports.append(u.ImportEntry(len(imports),cp,cn,outer,on));paths[scoped]=-len(imports)
        return -len(imports)
    required=['MaterialInstanceTimeVarying','Default__MaterialInstanceTimeVarying',
        'MeshComponent.CreateAndSetMaterialInstanceTimeVarying',
        'MeshComponent.CreateAndSetMaterialInstanceTimeVarying.ReturnValue',
        'MaterialInstanceTimeVarying.VectorParameterValues','MaterialInstanceTimeVarying.SetVectorCurveParameterValue',
        'MaterialInstanceTimeVarying.SetVectorStartTime',
        'MaterialInstanceTimeVarying.VectorParameterValueOverTime',
        'MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve']
    for path in required:external(path)
    scalars=config.get('scalarParameters',{})
    if scalars:external('MaterialInstanceTimeVarying.SetScalarParameterValue')
    material_parent=config.get('brightnessMaterialParent')
    if material_parent:
        external('MaterialInstance')
        external('MaterialInstance.Parent')
    for parameter,amount in scalars.items():
        if not re.fullmatch('[A-Za-z][A-Za-z0-9_]*',parameter) or isinstance(amount,bool) or not isinstance(amount,(int,float)) or not math.isfinite(amount) or not 0<=amount<=128:
            raise ValueError('Invalid material brightness parameter.')
    words=['RSWheelTrimCurve','VectorParameterValues','ArrayProperty','NameProperty','FloatProperty',
        'StructProperty','BoolProperty','ByteProperty','ParameterName','RimColor','CustomColor','PaintColor',
        'ParameterValueCurve','InterpCurveVector','Points','InterpCurvePointVector','InVal','OutVal',
        'Vector','ArriveTangent','LeaveTangent','InterpMode','EInterpCurveMode','CIM_Linear',
        'bLoop','bAutoActivate','CycleTime','StartTime','None']
    for word in words+list(channels)+list(scalars)+[marker]:u._ensure_name_entry(names,word)
    if material_parent:u._ensure_name_entry(names,material_parent)
    merged=u.parse_decrypted_package_bytes(p.file_path,u._replace_header_tables(p,names,imports))
    symbols={merged.resolve_object_path(i):i for i in range(1,len(merged.exports)+1)}
    symbols.update({merged.resolve_object_path(-i):-i for i in range(1,len(merged.imports)+1)})
    def sym(n):
        if n not in symbols:raise ValueError('Wheel trim symbol missing: '+n)
        return symbols[n]
    ni={n.name:n.index for n in merged.names}
    def fn(n):return struct.pack('<ii',ni[n],0)
    def prop(n,t,data,extra=b''):return fn(n)+fn(t)+struct.pack('<ii',len(data),0)+extra+data
    def boolean(n):return fn(n)+fn('BoolProperty')+struct.pack('<iiB',0,0,1)
    def curve_data_for(phase,channel_config):
        points=[]
        for time,rgb in curve(dict(channel_config,phase=phase)):
            point=prop('InVal','FloatProperty',struct.pack('<f',time))
            point+=prop('OutVal','StructProperty',struct.pack('<fff',*rgb),fn('Vector'))
            for name in ('ArriveTangent','LeaveTangent'):
                point+=prop(name,'StructProperty',struct.pack('<fff',0,0,0),fn('Vector'))
            point+=prop('InterpMode','ByteProperty',fn('CIM_Linear'),fn('EInterpCurveMode'))+fn('None')
            points.append(point)
        return prop('Points','ArrayProperty',struct.pack('<i',len(points))+b''.join(points))+fn('None')
    params=[]
    for channel in channels:
        curve_data=curve_data_for(config.get('channelOffsets',{}).get(channel,0.),config.get('channelConfigs',{}).get(channel,config))
        item=prop('ParameterName','NameProperty',fn(channel))+boolean('bLoop')+boolean('bAutoActivate')
        item+=prop('CycleTime','FloatProperty',struct.pack('<f',config['period']))
        item+=prop('ParameterValueCurve','StructProperty',curve_data,fn('InterpCurveVector'))+fn('None')
        params.append(item)
    free=[]
    # Find potentially referenced slot indices once, including unaligned
    # script references. Repeated full-file scans made allocation very slow.
    referenced={struct.unpack('<I',m.group(1))[0] for m in re.finditer(rb'(?=(..\x01\x00))',merged.file_bytes,re.S)}
    for i in range(len(merged.exports),0,-1):
        e=merged.exports[i-1]
        if (e.class_index==e.super_index==e.outer_index==e.archetype_index==0 and
            e.serial_size==e.serial_offset==e.object_flags==0 and not e.net_objects and
            merged.resolve_name(e.object_name)=='None' and i not in referenced and struct.pack('<i',i) not in merged.file_bytes):
            free.append(i);break
    if not free:raise ValueError('No unused template slot for wheel colors.')
    template=free[0];e=merged.exports[template-1]
    e.class_index=sym('Engine.MaterialInstanceTimeVarying');e.archetype_index=sym('Engine.Default__MaterialInstanceTimeVarying')
    e.object_name=u.FNameRef(ni[marker],-1)
    # Retain the game's authored load-for-client/server flags. A public-only
    # object can be filtered out by the seek-free client loader.
    donor_flags=next(x.object_flags for x in merged.exports if merged.export_class_name(x)=='MaterialInstanceConstant' and x.serial_size>12)
    e.object_flags=donor_flags
    template_data=struct.pack('<i',-1)+prop('VectorParameterValues','ArrayProperty',struct.pack('<i',len(params))+b''.join(params))+fn('None')
    target=sym('CarMeshComponentBase_TA.ApplyAttributes');raw=merged.object_data(merged.exports[target-1])
    memory,size=struct.unpack_from('<II',raw,40);stock=raw[48:48+size]
    if not stock.endswith(b'\x04\x0b\x4c') or (marker=='RSWheelTrimCurve' and b'RSWheelTrim:' in raw):
        raise ValueError('Unsupported wheel-attribute callback.')
    mesh=ref(0x2e,sym('Engine.MeshComponent'))+ref(0x2b,sym('CarMeshComponentBase_TA.ApplyAttributes.Target'))
    asset=ref(0x2e,sym(body_type))+ref(0x2b,sym('CarMeshComponentBase_TA.ApplyAttributes.Asset'))
    null=bytes_code(b'\x2a');script=Script()
    local=bytes_code(b'\x2d')+ref(0x01,sym('CarMeshComponentBase_TA.bLocalPlayer'))
    script.unless(local,'done')
    if config.get("extraAssetType"):
        # Body attributes and decal attributes are applied separately.
        # Reapply after the decal to retain the cycle on its material instance.
        script.unless(native(0xcf,asset,null),"assetAccepted")
        other=ref(0x2e,sym(config["extraAssetType"]))+ref(0x2b,sym('CarMeshComponentBase_TA.ApplyAttributes.Asset'))
        script.unless(native(0xce,other,null),'done')
        script.mark("assetAccepted")
    else:script.unless(native(0xce,asset,null),'done')
    script.unless(native(0xce,mesh,null),'done')
    script.add(native(0xe7,bytes_code(b'\x1fRSWheelTrim: wheel material colors applied\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
    def member(obj,path):
        n=sym(path);return value(context(obj,ref(0x01,n),n))
    field='Engine.MaterialInstanceTimeVarying.VectorParameterValues'
    template_values=member(ref(0x20,template),field)
    # The stock Product local is no longer needed after ApplyAttributes has
    # completed. Broaden its reflected type to Object, preserving pointer size,
    # flags, linked-list membership and the original function's stack layout.
    # Each material creation must be evaluated ONCE, not as an object-expression
    # repeated for every subsequent member access.
    local_id=sym('CarMeshComponentBase_TA.ApplyAttributes.Product')
    local_data=bytearray(merged.object_data(merged.exports[local_id-1]))
    if struct.unpack_from('<i',local_data,len(local_data)-12)[0] not in (sym('Product_TA'),sym('Core.Object')):
        raise ValueError('Unsupported wheel material scratch local.')
    struct.pack_into('<i',local_data,len(local_data)-12,sym('Core.Object'))
    scratch=ref(0x2b,local_id)
    mi=ref(0x2e,sym('Engine.MaterialInstanceTimeVarying'))+scratch
    def log(message):
        script.add(native(0xe7,bytes_code(b'\x1fRSWheelTrim: '+message.encode()+b'\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
    for index in range(8):
        count=value(context(mesh,call(sym('Engine.MeshComponent.GetNumElements')),sym('Engine.MeshComponent.GetNumElements.ReturnValue')))
        script.unless(native(0x97,count,integer(index)),'done')
        log('material '+str(index)+' slot found')
        existing=ref(0x2e,sym('Engine.MaterialInstanceTimeVarying'))+value(context(mesh,
            call(sym('Engine.MeshComponent.GetMaterial'),integer(index)),sym('Engine.MeshComponent.GetMaterial.ReturnValue')))
        script.add(bytes_code(b'\x0f')+scratch+existing)
        log('material '+str(index)+' current read')
        script.unless(native(0xcf,scratch,null),'reuse'+str(index))
        created=value(context(mesh,call(sym('Engine.MeshComponent.CreateAndSetMaterialInstanceTimeVarying'),integer(index)),
                              sym('Engine.MeshComponent.CreateAndSetMaterialInstanceTimeVarying.ReturnValue')))
        script.add(bytes_code(b'\x0f')+scratch+created)
        log('material '+str(index)+' created')
        script.mark('reuse'+str(index))
        script.unless(native(0xce,mi,null),'done')
        log('material '+str(index)+' ready')
        if phase=='create':continue
        if body_type=='ProductAsset_Wheel_TA' or config.get('copyTemplate',False):script.add(bytes_code(b'\x0f')+member(mi,field)+template_values)
        log('material '+str(index)+' curve copied')
        if phase=='copy':continue
        for slot,channel in enumerate(channels):
            # Rocket League groups array operations behind 0x57. Its stock
            # SetMaterialParameters callback uses 0x57,0x00 for indexing;
            # vanilla UE3's 0x10 is rejected while deserializing the script.
            entry=array_element(integer(slot),template_values)
            prop_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve')
            struct_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime')
            curve_expr=ref(0x35,prop_id)+Code(struct.pack('<i',struct_id)+b'\x00\x00',10)+entry
            name=bytes_code(b'\x21'+fn(channel))
            script.add(value(context(mi,call(sym('Engine.MaterialInstanceTimeVarying.SetVectorCurveParameterValue'),name,curve_expr))))
            script.add(value(context(mi,call(sym('Engine.MaterialInstanceTimeVarying.SetVectorStartTime'),name,number(0.0)))))
        def apply_scalars():
            for parameter,amount in scalars.items():
                name=bytes_code(b'\x21'+fn(parameter))
                script.add(value(context(mi,call(sym('Engine.MaterialInstanceTimeVarying.SetScalarParameterValue'),name,number(amount)))))
        if material_parent:
            # Gameplay adds runtime MIC wrappers before the authored MIC.
            # Walk a bounded chain; only the exact chassis shader is accepted.
            ancestor=mi
            for depth in range(4):
                instance=ref(0x2e,sym('Engine.MaterialInstance'))+ancestor
                script.unless(native(0xce,instance,null),'skipBrightness'+str(index))
                ancestor=member(instance,'Engine.MaterialInstance.Parent')
                script.unless(native(0xce,ancestor,null),'skipBrightness'+str(index))
                shader_name=member(ancestor,'Core.Object.Name')
                next_depth='nextBrightness'+str(index)+'_'+str(depth)
                script.unless(native(0xfe,shader_name,bytes_code(b'\x21'+fn(material_parent))),next_depth)
                apply_scalars()
                log('headlamp shader matched; applying isolated brightness')
                script.mark(next_depth)
            script.mark('skipBrightness'+str(index))
        else:apply_scalars()
        log('material '+str(index)+' curves started')
    script.mark('done');script.add(bytes_code(b'\x04\x0b\x4c'))
    code=script.finish(memory-3);new=bytearray(raw[:48]+stock[:-3]+code.data+raw[48+size:])
    if memory-3+code.memory>=65536:raise ValueError('Wheel runtime callback exceeds the VM jump range.')
    struct.pack_into('<II',new,40,memory-3+code.memory,size-3+len(code.data))
    data=bytearray(merged.file_bytes)
    for i,blob in ((template,template_data),(target,bytes(new)),(local_id,bytes(local_data))):
        item=merged.exports[i-1];item.serial_offset=len(data);item.serial_size=len(blob);data+=blob
    table=b''.join(u.serialize_export_entry(e,merged.summary) for e in merged.exports)
    data[merged.summary.export_offset:merged.summary.depends_offset]=table
    return merged,bytes(data)


def build(source,output,keys,config,work,phase='full'):
    import io
    import custom_cars as shared
    provider=u.DecryptionProvider(str(keys));work=Path(work)
    plain=work/'trim.plain';engine_plain=work/'engine.plain'
    u.unpack_package(str(source),str(plain),provider)
    u.unpack_package(str(config.get('enginePath',Path(source).with_name('Engine.upk'))),str(engine_plain),provider)
    package=u.parse_decrypted_package(plain);engine=u.parse_decrypted_package(engine_plain)
    merged,data=build_changes(package,engine,config,phase)
    u.build_reencrypted_package(Path(source),data,provider,Path(output))
    original=Path(source).read_bytes();rebuilt=bytearray(Path(output).read_bytes())
    offsets=u._find_file_compression_metadata_offsets(io.BytesIO(original));at=offsets['last_block_size_offset']
    rebuilt[at:at+4]=original[at:at+4];Path(output).write_bytes(rebuilt)
    check=work/'trim.check';u.unpack_package(str(output),str(check),provider)
    if check.read_bytes()[merged.summary.name_offset:]!=data[merged.summary.name_offset:]:
        raise ValueError('Wheel material runtime failed its roundtrip check.')
    return dict(original=shared.digest(source),applied=shared.digest(output))


def prepare(args):
    return prepare_experimental(args)


def prepare_experimental(args):
    """Diagnostic implementation only; never called by the shipped launcher."""
    import json,os,subprocess,sys,tempfile,time,uuid
    import native_avatar as avatar
    import custom_cars as shared
    avatar.closed();state=Path(args.state)
    if (state/'session.json').exists():avatar.restore_coordinated(state)
    config=settings(json.loads(args.config.read_text('utf-8')) if args.config.exists() else {})
    if not config['enabled']:return 'Wheel Trim is off.'
    cooked=(args.game/'TAGame/CookedPCConsole').resolve();source=cooked/'TAGame.upk'
    if cooked.is_symlink() or source.is_symlink():raise ValueError('Wheel runtime package is redirected.')
    state.mkdir(parents=True,exist_ok=True)
    before=shared.digest(source);backup=state/'backups'/(before+'.upk')
    if not backup.exists():avatar.atomic(backup,source.read_bytes())
    if shared.digest(backup)!=before:raise ValueError('Wheel-trim backup verification failed.')
    with tempfile.TemporaryDirectory(prefix='prepare-',dir=state) as folder:
        output=Path(folder)/'TAGame.upk';report=build(source,output,args.keys,config,folder,getattr(args,'phase','full'))
        token=uuid.uuid4().hex;ready=state/('ready-'+token)
        command=[sys.executable] if getattr(sys,'frozen',False) else [sys.executable,str(Path(avatar.__file__).resolve())]
        command+=['--watch','--state',str(state),'--parent',str(args.parent),'--ready',str(ready),'--token',token]
        watcher=subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists():break
            if watcher.poll() is not None:raise ValueError('Wheel-trim recovery could not start.')
            time.sleep(.05)
        else:
            watcher.terminate();raise ValueError('Wheel-trim recovery did not become ready.')
        record=dict(kind='customCars',runtimeFile='TAGame.upk',token=token,cooked=str(cooked),
                    original=before,bodyHash=report['applied'],models=[],watcher=watcher.pid)
        avatar.atomic(state/'session.json',json.dumps(record).encode())
        try:
            avatar.closed()
            if shared.digest(source)!=before:raise ValueError('The game package changed during wheel-trim preparation.')
            avatar.atomic(source,output.read_bytes())
            if shared.digest(source)!=report['applied']:raise ValueError('Installed wheel trim failed verification.')
        except Exception:
            shared.restore(state,token);raise
    return 'Wheel Trim prepared. Originals restore after game exit.'
