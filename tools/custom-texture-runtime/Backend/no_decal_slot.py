"""Separate No Decal mesh materials from the body's normal SkinParameters.

Never change canonical body textures, body SkinParameters or existing materials.
Named shader staging is experimental. Production installation is blocked until
the game-specific cipher/loading context is supported and verified in-game.
"""
import dataclasses
import json
import os
import re
import struct
from pathlib import Path

RECORD = 'no_decal_slot.json'
MARKER = '; RocketSwap No Decal slot preload'
# UE3 ULinkerLoad::CreateImport returns None for imports not already resident
# when this flag is set. Shipping body packages set it because their original
# cooked dependencies are resident; our private material is a new dependency.
REQUIRE_IMPORTS_ALREADY_LOADED = 0x00800000


def allow_material_dependency(package, data):
    flags = package.summary.package_flags & ~REQUIRE_IMPORTS_ALREADY_LOADED
    struct.pack_into('<I', data, package.summary.package_flags_flags_offset, flags)


def verify_installed_policy(runtime, original, output, allow_dependency):
    # Inspect the physical encrypted summary, not the editable decrypted image
    # (which deliberately clears PKG_COOKED). A decrypt/re-encrypt round trip
    # alone misses that launch-breaking packaging error.
    with original.open('rb') as stream:
        before = runtime.upk.parse_file_summary(stream)
    with output.open('rb') as stream:
        after = runtime.upk.parse_file_summary(stream)
    expected = before.package_flags
    if allow_dependency:
        expected &= ~REQUIRE_IMPORTS_ALREADY_LOADED
    if after.package_flags != expected:
        raise ValueError('The installed package has an incorrect cooked material loading policy.')


def i32(raw, at):
    return struct.unpack_from('<i', raw, at)[0]


def plain_name(u,package,index):
    # This parser subtracts one from UE's stored number. -1 is unsuffixed;
    # 0 writes number 1 and the game appends "_0". Display-name comparisons
    # alone missed that distinction for the newly constructed references.
    return u.FNameRef(index,-1 if package.summary.file_version>=u.NUMBER_ADDED_TO_NAME else 0)


def property_value(package, export, name, runtime):
    props, _ = runtime.property_map(package, export)
    prop = props.get(name)
    if prop is None:
        raise ValueError('Missing required material property: ' + name)
    return i32(package.object_data(export), prop.value_offset)


def reserve_names(u, package, data, requested):
    names = [dataclasses.replace(n) for n in package.names]
    used = {e.object_name.name_index for e in package.exports}
    for e in package.imports:
        used.update((e.object_name.name_index, e.class_name.name_index, e.class_package.name_index))
    for e in package.exports:
        raw = package.object_data(e)
        for at in range(max(0, len(raw)-7)):
            index, number = struct.unpack_from('<ii', raw, at)
            if 0 <= index < len(names) and 0 <= number <= 255:
                used.add(index)
    existing = {n.name: n.index for n in names}
    missing = list(dict.fromkeys(n for n in requested if n not in existing))
    if not missing:
        return existing
    free = sorted((n for n in names if n.index not in used),
                  key=lambda n: len(u.serialize_name_entry(n)), reverse=True)
    for count in range(len(missing)+1, len(free)+1):
        selected = free[:count]
        budget = sum(len(u.serialize_name_entry(n)) for n in selected)
        replacements = missing + ['RSND_Pad'] * (count-len(missing)-1)
        remainder = budget - sum(len(n)+13 for n in replacements) - 13
        if remainder >= 8:
            replacements.append('RSND_Pad' + '_'*(remainder-8))
            break
    else:
        raise ValueError('This body has insufficient unused name slots for No Decal isolation.')
    for entry, text in zip(selected, replacements):
        names[entry.index] = u.NameEntry(entry.index, text, entry.flags)
        existing[text] = entry.index
    encoded = b''.join(u.serialize_name_entry(n) for n in names)
    original = b''.join(u.serialize_name_entry(n) for n in package.names)
    if len(encoded) != len(original):
        raise ValueError('No Decal isolation changed the name table size.')
    data[package.summary.name_offset:package.summary.name_offset+len(original)] = encoded
    return existing


def mesh_slots(runtime, package):
    bodies = [e for e in package.exports if package.export_class_name(e) == 'ProductAsset_Body_TA']
    if len(bodies) != 1:
        raise ValueError('This body needs a verified No Decal material mapping.')
    body = bodies[0]
    mesh_id = property_value(package, body, 'Mesh', runtime)
    skin_slot = property_value(package, body, 'SkinMaterialIndex', runtime)
    if mesh_id <= 0:
        raise ValueError('This body has an external mesh; No Decal isolation is unavailable.')
    mesh = package.exports[mesh_id-1]
    raw = package.object_data(mesh)
    _, end = runtime.property_map(package, mesh)
    candidates = []
    for at in range(end, min(len(raw)-8, end+512)):
        count = i32(raw, at)
        if not 1 <= count <= 16 or not 0 <= skin_slot < count or at+4+count*4 > len(raw):
            continue
        refs = struct.unpack_from('<'+'i'*count, raw, at+4)
        if all(0 < ref <= len(package.exports) and package.export_class_name(package.exports[ref-1])
               in ('Material', 'MaterialInstanceConstant') for ref in refs):
            candidates.append((at, refs))
    if len(candidates) != 1:
        raise ValueError('This mesh has ambiguous material slots; no template was guessed.')
    at, refs = candidates[0]
    return body, mesh, at+4, list(refs), skin_slot


def tagged_refs(package, raw, start, end):
    """Return typed ObjectProperty locations without scanning arbitrary bytes."""
    refs = []
    fixed = {'Guid', 'LinearColor', 'Vector', 'Vector2D', 'Rotator', 'Color'}
    def tags(pos, limit):
        while pos+8 <= limit:
            name_id = i32(raw, pos)
            if not 0 <= name_id < len(package.names):
                raise ValueError('Invalid material property name.')
            name = package.names[name_id].name
            if name == 'None':
                return pos+8
            kind = package.names[i32(raw,pos+8)].name
            size = i32(raw,pos+16)
            value = pos+24
            struct_name = None
            if kind in ('StructProperty','ByteProperty'):
                struct_name = package.names[i32(raw,value)].name
                value += 8
            elif kind == 'BoolProperty':
                value += 1
            stop = value+size
            if size < 0 or stop > limit:
                raise ValueError('Invalid material property bounds.')
            if kind == 'ObjectProperty':
                if size != 4:
                    raise ValueError('Unexpected material object property size.')
                refs.append(value)
            elif kind == 'ArrayProperty' and name in ('Expressions','FunctionExpressions'):
                count=i32(raw,value)
                if count<0 or size!=4+count*4:raise ValueError('Invalid material expression array.')
                refs.extend(range(value+4,stop,4))
            elif kind == 'StructProperty' and struct_name not in fixed:
                if tags(value,stop) != stop:
                    raise ValueError('Unsupported material struct.')
            elif kind == 'ArrayProperty' and name in ('TextureParameterValues','VectorParameterValues','ScalarParameterValues'):
                count = i32(raw,value)
                cursor = value+4
                for _ in range(count):
                    cursor = tags(cursor,stop)
                if cursor != stop:
                    raise ValueError('Unsupported material parameter array.')
            pos = stop
        return pos
    parsed = tags(start,end)
    return refs, parsed


def clone_mic(runtime, package, original, replacements):
    raw = bytearray(package.object_data(original))
    refs, end = tagged_refs(package,raw,4,len(raw))
    replaced = set()
    for at in refs:
        old = i32(raw,at)
        if old in replacements:
            struct.pack_into('<i',raw,at,replacements[old]); replaced.add(old)
    # Two cooked quality-resource texture arrays. Do not rewrite shader GUIDs,
    # static switches, parent pointers or arbitrary integers in native data.
    resources = []
    quality_mask = i32(raw,end)
    if quality_mask not in (1,3):raise ValueError('Unsupported material quality layout.')
    for at in range(end+4,len(raw)-36,4):
        if struct.unpack_from('<iii',raw,at) != (0,0,quality_mask):
            continue
        count = i32(raw,at+32)
        if not 1 <= count <= 64 or at+36+4*count > len(raw):
            continue
        values = struct.unpack_from('<'+'i'*count,raw,at+36)
        if all(value == 0 or (0 < value <= len(package.exports) and
               package.export_class_name(package.exports[value-1]).startswith('Texture')) or
               (-len(package.imports) <= value < 0 and package.resolve_name(package.imports[-value-1].class_name).startswith('Texture'))
               for value in values) and any(value in replacements for value in values):
            resources.append((at+36,values))
    if len(resources) != quality_mask.bit_count() or replaced != set(replacements):
        raise ValueError('This material needs a verified private texture binding.')
    for at, values in resources:
        for slot, old in enumerate(values):
            if old in replacements:
                struct.pack_into('<i',raw,at+4*slot,replacements[old])
    return raw


def material_asset(runtime, package):
    assets = [e for e in package.exports if package.export_class_name(e) == 'ProductAsset_Skin_TA']
    if len(assets) != 1:
        raise ValueError('This shader pack needs a verified material mapping.')
    return property_value(package,assets[0],'Skin',runtime)


def texture_parameters(runtime,package,material):
    props,_=runtime.property_map(package,material)
    prop=props.get('TextureParameterValues')
    if prop is None:return {}
    raw=package.object_data(material);count=i32(raw,prop.value_offset)
    cursor=prop.value_offset+4;result={}
    for _ in range(count):
        key=None;value=None
        while cursor+8<=prop.value_offset+prop.size:
            name=package.names[i32(raw,cursor)].name
            if name=='None':cursor+=8;break
            kind=package.names[i32(raw,cursor+8)].name;size=i32(raw,cursor+16);at=cursor+24
            if kind in ('StructProperty','ByteProperty'):at+=8
            elif kind=='BoolProperty':at+=1
            if size<0 or at+size>prop.value_offset+prop.size:raise ValueError('Invalid shader texture parameter.')
            if name=='ParameterName' and kind=='NameProperty':key=re.sub('[^a-z0-9]','',package.names[i32(raw,at)].name.lower())
            if name=='ParameterValue' and kind=='ObjectProperty':value=i32(raw,at)
            cursor=at+size
        if key and value is not None:result[key]=value
    return result


def resolve_shader_import(body, reference, shader, filename):
    """Validate UE3 VerifyImportInner's class/name AND outer-export matching.

    A top-level file import has no SourceIndex. An object nested below an
    exported logical Package therefore requires that Package as an intermediate
    import. Matching only the dotted logical object name misses this rule.
    """
    chain=[]
    while reference < 0:
        entry=body.imports[-reference-1]
        chain.append(entry)
        reference=entry.outer_index
        if len(chain)>len(body.imports):raise ValueError('Cyclic shader import.')
    if reference!=0 or not chain:raise ValueError('Invalid shader import hierarchy.')
    chain.reverse()
    from rl_upk_editor import NUMBER_ADDED_TO_NAME
    number=-1 if body.summary.file_version>=NUMBER_ADDED_TO_NAME else 0
    for entry in chain:
        if any(ref.instance_number!=number for ref in (entry.class_package,entry.class_name,entry.object_name)):
            raise ValueError('Shader import contains an unintended numbered name suffix.')
    root=chain.pop(0)
    if (body.resolve_name(root.object_name)!=filename or
            body.resolve_name(root.class_name)!='Package' or
            body.resolve_name(root.class_package)!='Core'):
        raise ValueError('Shader import does not name its physical cooked package.')
    outer=0
    for entry in chain:
        matches=[e for e in shader.exports if e.outer_index==outer and
                 shader.resolve_name(e.object_name)==body.resolve_name(entry.object_name) and
                 shader.export_class_name(e)==body.resolve_name(entry.class_name)]
        if len(matches)!=1:
            raise ValueError('Shader import cannot resolve its exact cooked outer/export hierarchy.')
        outer=matches[0].table_index+1
    if not outer or shader.export_class_name(shader.exports[outer-1])!='MaterialInstanceConstant':
        raise ValueError('Shader import did not resolve a cooked material instance.')
    return outer


def prepare_stock(runtime, config, package, source, provider, data, mesh, slots_at, slots, skin_slot, stage, keys, texconv):
    u = runtime.upk
    fields = config['decalFields']
    canonical = {re.sub('[^a-z0-9]','',k.lower()): Path(v) for k,v in fields.items()}
    diffuse = canonical.get('diffuse') or canonical.get('bodydiffuse') or canonical.get('basecolor')
    mask = canonical.get('skin') or canonical.get('1diffuseskin') or canonical.get('diffuseskin')
    chassis = canonical.get('chassisdiffuse')
    if not diffuse and not mask:
        raise ValueError('The pack has no compatible body diffuse or paint mask.')
    # A real diffuse pack uses a private neutral mask, never the canonical mask
    # referenced by ProductAsset_Body_TA.SkinParameters.BodyMasks.
    if diffuse:
        from PIL import Image
        mask = stage/'private-neutral-mask.png'
        Image.new('RGBA',(1,1),(0,0,0,255)).save(mask)
    mic = package.exports[slots[skin_slot]-1]
    props,_ = runtime.property_map(package,mic)
    param = props.get('TextureParameterValues')
    if param is None:
        raise ValueError('The default material has no texture parameters.')
    # Resolve exact canonical stock names through typed material properties.
    raw = package.object_data(mic)
    refs,_ = tagged_refs(package,raw,4,len(raw))
    texture_ids = set(i32(raw,at) for at in refs if i32(raw,at)>0 and
                      package.export_class_name(package.exports[i32(raw,at)-1])=='Texture2D')
    targets = []
    for label,image,tokens in [('Diffuse',diffuse,('_d','_diffuse','_basecolor')),
                               ('Mask',mask,('blankskin',))]:
        if image is None: continue
        matches = [idx for idx in texture_ids if (any(t in package.resolve_name(package.exports[idx-1].object_name).lower() for t in tokens)
                   and (label=='Mask' or not any(t in package.resolve_name(package.exports[idx-1].object_name).lower() for t in ('normal','blankskin','curvature','detail','mask'))))]
        if len(matches)!=1: raise ValueError('Default '+label+' is ambiguous.')
        targets.append((matches[0],image,'RSND_Body'+label,skin_slot))
    if chassis:
        chassis_matches = []
        for slot,idx in enumerate(slots):
            if slot == skin_slot:continue
            e=package.exports[idx-1]
            refs,_=tagged_refs(package,package.object_data(e),4,e.serial_size)
            for at in refs:
                texid=i32(package.object_data(e),at)
                if 0<texid<=len(package.exports) and package.export_class_name(package.exports[texid-1])=='Texture2D':
                    name=package.resolve_name(package.exports[texid-1].object_name).lower()
                    if ('chassis' in name or 'chasis' in name) and name.endswith('_d'):chassis_matches.append((slot,texid))
        chassis_matches=list(dict.fromkeys(chassis_matches))
        if len(chassis_matches)!=1:raise ValueError('Default chassis texture is ambiguous.')
        slot,texid=chassis_matches[0];targets.append((texid,chassis,'RSND_ChassisDiffuse',slot))
    cache_name='RSND_0000'
    names=reserve_names(u,package,data,[cache_name]+[t[2] for t in targets]+['RSND_Material'+str(s) for s in set(t[3] for t in targets)])
    free=[e.table_index for e in package.exports if u.ParsedPackage.is_placeholder_export(package,e)]
    if len(free)<len(targets)+len(set(t[3] for t in targets)):raise ValueError('Not enough empty No Decal export slots.')
    exports=[dataclasses.replace(e) for e in package.exports]
    cache=bytearray(); replacements={}
    for old_id,image,name,slot in targets:
        texture=runtime.parse_texture(package,package.resolve_name(package.exports[old_id-1].object_name))
        raw=bytearray(package.object_data(texture.export));props,_=runtime.property_map(package,texture.export)
        struct.pack_into('<i',raw,props['TextureFileCacheName'].value_offset,names[cache_name])
        for mip in texture.mips:
            encoded=runtime.encode_texture_mip(image,mip.width,mip.height,texture.format_name,stage,texconv)
            if mip.offset64 is not None:
                payload=runtime.build_tfc_payload(encoded)
                struct.pack_into('<Q',raw,mip.offset64_offset,len(cache));struct.pack_into('<I',raw,mip.disk_size_offset,len(payload));cache.extend(payload)
            else:raw[mip.data_offset:mip.data_offset+mip.disk_size]=encoded
        index=free.pop(0);new_id=index+1
        exports[index]=dataclasses.replace(texture.export,table_index=index,object_name=plain_name(u,package,names[name]),serial_offset=len(data),serial_size=len(raw))
        data.extend(raw);replacements.setdefault(slot,{})[old_id]=new_id
    for slot,mapping in replacements.items():
        original=package.exports[slots[slot]-1]
        raw=clone_mic(runtime,package,original,mapping)
        index=free.pop(0)
        exports[index]=dataclasses.replace(original,table_index=index,object_name=plain_name(u,package,names['RSND_Material'+str(slot)]),serial_offset=len(data),serial_size=len(raw))
        data.extend(raw);struct.pack_into('<i',data,mesh.serial_offset+slots_at+slot*4,index+1)
    new_table=b''.join(u.serialize_export_entry(e,package.summary) for e in exports)
    old_table=b''.join(u.serialize_export_entry(e,package.summary) for e in package.exports)
    if len(new_table)!=len(old_table):raise ValueError('No Decal export table changed size.')
    data[package.summary.export_offset:package.summary.export_offset+len(old_table)]=new_table
    private=stage/(cache_name+'.tfc');private.write_bytes(cache)
    return [private],None


def _prepare_unregistered_shader(runtime, config, package, data, mesh, slots_at, skin_slot, stage, keys, texconv):
    raise ValueError('Unregistered encrypted shader packages are disabled after a game startup crash.')
    u=runtime.upk
    source=Path(config['cookedDir'])/config['sourcePackage']
    _,donor,provider,_,encrypted=u.resolve_input_package(source,stage/'shader-source',keys.parent)
    if not encrypted or provider is None:raise ValueError('Unsupported source shader encryption.')
    source_id=material_asset(runtime,donor)
    if source_id<=0:raise ValueError('External source shader needs a verified mapping.')
    root_name=next((n.name for n in donor.names if n.name.lower()==source.stem.removesuffix('_SF').lower()),None)
    if not root_name:raise ValueError('Source shader package root is unavailable.')
    private_root='RSND_'+root_name[5:]
    # The file linker and its exported logical Package are separate outers.
    # VerifyImportInner needs both, otherwise it searches for the MIC at the
    # file's root instead of below the logical Package export.
    private_file=private_root+'_SF.upk'
    fields={re.sub('[^a-z0-9]','',k.lower()):Path(v) for k,v in config['decalFields'].items()}
    # Preserve the compatible shader's mask instead of interpreting it as RGB.
    material=donor.exports[source_id-1]
    parameters=texture_parameters(runtime,donor,material)
    selected={}
    for field,image in fields.items():
        key='1diffuseskin' if field in ('skin','diffuseskin') else field
        texture_id=parameters.get(key)
        if texture_id is None and key in ('1diffuseskin','diffuse'):
            candidates=[e.table_index+1 for e in donor.exports if donor.export_class_name(e)=='Texture2D' and
                        donor.resolve_name(e.object_name).lower().endswith('_basecolor') and
                        not donor.resolve_name(e.object_name).lower().startswith(('body_','chassis_'))]
            if len(candidates)==1:texture_id=candidates[0]
        if not texture_id or texture_id<0 or donor.export_class_name(donor.exports[texture_id-1])!='Texture2D':
            raise ValueError('The source shader has no verified texture binding for '+field+'.')
        name=donor.resolve_name(donor.exports[texture_id-1].object_name)
        if name in selected:raise ValueError('Two pack fields resolve to the same shader texture.')
        selected[name]=image
    donor_data=bytearray(donor.file_bytes);caches={};changes={}
    allow_material_dependency(donor, donor_data)
    for n in donor.names:
        if n.name.lower()==root_name.lower():changes[n.index]=private_root
        elif n.name.lower()==(root_name+'_SF').lower():changes[n.index]=private_root+'_SF'
    for e in donor.exports:
        if donor.export_class_name(e)!='Texture2D':continue
        name=donor.resolve_name(e.object_name);texture=runtime.parse_texture(donor,name)
        if texture.tfc_name:
            match=re.fullmatch(r'Textures(\d+)',texture.tfc_name)
            if not match:raise ValueError('Unsupported source cache name.')
            cache_name='RSND_'+match[1].zfill(len(texture.tfc_name)-5)
            if len(cache_name)!=len(texture.tfc_name):raise ValueError('Unsupported source cache layout.')
            caches.setdefault(cache_name,bytearray())
            for n in donor.names:
                if n.name==texture.tfc_name:changes[n.index]=cache_name
        for mip in texture.mips:
            encoded=runtime.encode_texture_mip(selected[name],mip.width,mip.height,texture.format_name,stage,texconv) if name in selected else None
            if mip.offset64 is None:
                if encoded is not None:donor_data[e.serial_offset+mip.data_offset:e.serial_offset+mip.data_offset+mip.disk_size]=encoded
                continue
            payload=runtime.build_tfc_payload(encoded) if encoded is not None else runtime.read_file_range(Path(config['cookedDir'])/(texture.tfc_name+'.tfc'),mip.offset64,mip.disk_size)
            cache=caches[cache_name]
            struct.pack_into('<Q',donor_data,e.serial_offset+mip.offset64_offset,len(cache));struct.pack_into('<I',donor_data,e.serial_offset+mip.disk_size_offset,len(payload));cache.extend(payload)
    from no_decal_isolation import rename_slots
    rename_slots(u,donor,donor_data,changes)
    output=stage/private_file;u.build_reencrypted_package(source,bytes(donor_data),provider,output)
    verify_installed_policy(runtime,source,output,True)
    _,checked,*_=u.resolve_input_package(output,stage/'shader-verified',keys.parent)
    if checked.summary.package_flags & REQUIRE_IMPORTS_ALREADY_LOADED:
        raise ValueError('The private shader package still requires preloaded imports.')
    for old,new in zip(donor.exports,checked.exports):
        if donor.export_class_name(old)!='Texture2D' and donor.object_data(old)!=checked.object_data(new):raise ValueError('A source shader or material changed.')
    material_path=checked.resolve_object_path(source_id)
    # Occupy empty imports and names in place, avoiding shifted mesh bulk data.
    path_parts=[output.stem]+material_path.split('.')
    requested=path_parts+['Core','Package','Engine','MaterialInstanceConstant']
    names=reserve_names(u,package,data,requested)
    imports=[dataclasses.replace(e) for e in package.imports]
    free=[i for i,e in enumerate(imports) if e.outer_index==0 and package.resolve_name(e.object_name)=='None' and package.resolve_name(e.class_name)=='None']
    if len(free)<len(path_parts):raise ValueError('Insufficient empty material import slots.')
    outer=0
    for number,name in enumerate(path_parts):
        index=free.pop(0);leaf=number==len(path_parts)-1
        imports[index]=u.ImportEntry(index,plain_name(u,package,names['Engine' if leaf else 'Core']),plain_name(u,package,names['MaterialInstanceConstant' if leaf else 'Package']),outer,plain_name(u,package,names[name]))
        outer=-index-1
    encoded=b''.join(u.serialize_import_entry(e,package.summary) for e in imports)
    original=b''.join(u.serialize_import_entry(e,package.summary) for e in package.imports)
    if len(encoded)!=len(original):raise ValueError('Import table size changed.')
    data[package.summary.import_offset:package.summary.import_offset+len(original)]=encoded
    struct.pack_into('<i',data,mesh.serial_offset+slots_at+skin_slot*4,outer)
    allow_material_dependency(package, data)
    prepared_body=u.parse_decrypted_package_bytes(package.file_path,bytes(data))
    if resolve_shader_import(prepared_body,outer,checked,output.stem)!=source_id:
        raise ValueError('The prepared No Decal import resolves the wrong shader material.')
    generated=[output]
    for name,payload in caches.items():
        file=stage/(name+'.tfc');file.write_bytes(payload);generated.append(file)
    # The import now invokes the loader itself. Do not depend on TAEngine.ini:
    # that optional startup configuration was not loading this shipping asset.
    return generated,None


def prepare_shader(runtime,config,package,data,mesh,slots_at,skin_slot,stage,keys,texconv):
    from registered_shader import prepare
    output,caches,shader,material_id=prepare(runtime,config,stage,keys,texconv)
    u=runtime.upk
    path_parts=[output.stem]+shader.resolve_object_path(material_id).split('.')
    names=reserve_names(u,package,data,path_parts+['Core','Package','Engine','MaterialInstanceConstant'])
    imports=[dataclasses.replace(e) for e in package.imports]
    free=[i for i,e in enumerate(imports) if e.outer_index==0 and package.resolve_name(e.object_name)=='None' and package.resolve_name(e.class_name)=='None']
    if len(free)<len(path_parts):raise ValueError('Insufficient empty material import slots.')
    outer=0
    for number,name in enumerate(path_parts):
        index=free.pop(0);leaf=number==len(path_parts)-1
        imports[index]=u.ImportEntry(index,plain_name(u,package,names['Engine' if leaf else 'Core']),plain_name(u,package,names['MaterialInstanceConstant' if leaf else 'Package']),outer,plain_name(u,package,names[name]))
        outer=-index-1
    encoded=b''.join(u.serialize_import_entry(e,package.summary) for e in imports)
    original=b''.join(u.serialize_import_entry(e,package.summary) for e in package.imports)
    if len(encoded)!=len(original):raise ValueError('Import table size changed.')
    data[package.summary.import_offset:package.summary.import_offset+len(original)]=encoded
    struct.pack_into('<i',data,mesh.serial_offset+slots_at+skin_slot*4,outer)
    allow_material_dependency(package,data)
    prepared_body=u.parse_decrypted_package_bytes(package.file_path,bytes(data))
    if resolve_shader_import(prepared_body,outer,shader,output.stem)!=material_id:
        raise ValueError('The registered shader import resolves the wrong material.')
    return [output]+caches,None


def prepare(runtime,config):
    cooked,backup,work,keys,texconv=runtime.common_paths(config)
    stage=work/'no-decal-slot';stage.mkdir(parents=True,exist_ok=True)
    source=cooked/config['bodyPackage']
    u=runtime.upk
    _,package,provider,_,encrypted=u.resolve_input_package(source,stage/'body-source',keys.parent)
    if not encrypted or provider is None:raise ValueError('Unsupported body package encryption.')
    body,mesh,slots_at,slots,skin_slot=mesh_slots(runtime,package)
    data=bytearray(package.file_bytes)
    if int(config.get('sourceSkinId',0))>0:
        generated,preload=prepare_shader(runtime,config,package,data,mesh,slots_at,skin_slot,stage,keys,texconv)
    else:
        generated,preload=prepare_stock(runtime,config,package,source,provider,data,mesh,slots_at,slots,skin_slot,stage,keys,texconv)
    output=stage/source.name;u.build_reencrypted_package(source,bytes(data),provider,output)
    verify_installed_policy(runtime,source,output,int(config.get('sourceSkinId',0))>0)
    _,checked,*_=u.resolve_input_package(output,stage/'body-verified',keys.parent)
    expected_flags = package.summary.package_flags
    if int(config.get('sourceSkinId',0)) > 0:
        expected_flags &= ~REQUIRE_IMPORTS_ALREADY_LOADED
    if checked.summary.package_flags != expected_flags:
        raise ValueError('The prepared body has an incorrect material loading policy.')
    # The body asset's SkinParameters and every original texture/material stay
    # unchanged. Other equipped decals inherit the unmodified template.
    for index,old in enumerate(package.exports):
        if old.serial_size and old.table_index!=mesh.table_index and package.object_data(old)!=checked.object_data(checked.exports[index]):
            raise ValueError('An original body texture, material or skin template changed.')
    old_mesh=bytearray(package.object_data(mesh));new_mesh=bytearray(checked.object_data(checked.exports[mesh.table_index]))
    for slot in range(len(slots)):old_mesh[slots_at+4*slot:slots_at+4*slot+4]=new_mesh[slots_at+4*slot:slots_at+4*slot+4]
    if old_mesh!=new_mesh:raise ValueError('Mesh data outside default material slots changed.')
    return output,generated,preload


def preload_block(config,package):
    from no_decal_isolation import preload_path
    path=preload_path(config)
    before=path.read_bytes() if path.exists() else b''
    encoding='utf-16-le' if before.startswith(b'\xff\xfe') else 'utf-16-be' if before.startswith(b'\xfe\xff') else 'utf-8'
    if MARKER.encode(encoding) in before:raise ValueError('Restore the existing No Decal preload before applying.')
    block=('\r\n'+MARKER+' BEGIN\r\n[Engine.StartupPackages]\r\n+Package='+package+'\r\n'+MARKER+' END\r\n').encode(encoding)
    return path,before,block


def restore(runtime,config):
    cooked,backup,*_=runtime.common_paths(config)
    record_path=backup/RECORD
    if not record_path.exists():return runtime.result(True,'No Decal material already restored.')
    record=json.loads(record_path.read_text(encoding='utf-8'))
    if not re.fullmatch(r'[A-Za-z0-9_]+\.upk',record.get('body','')):raise ValueError('Invalid body recovery path.')
    body=cooked/record['body'];saved=backup/'no-decal-body-original.upk'
    if not saved.is_file() or runtime.sha256_bytes(saved.read_bytes())!=record['originalHash']:raise ValueError('The original body backup changed; recovery was stopped.')
    current=runtime.sha256_bytes(body.read_bytes())
    if current not in (record['originalHash'],record['patchedHash']):raise ValueError('The body package changed; its recovery backup was retained.')
    carrier=record.get('carrier');carrier_path=None
    if carrier:
        if not re.fullmatch(r'skin_[A-Za-z0-9_]+_SF\.upk',carrier.get('name',''),re.I):raise ValueError('Invalid shader recovery path.')
        carrier_path=cooked/carrier['name'];carrier_saved=backup/'no-decal-shader-original.upk'
        if not carrier_saved.is_file() or runtime.sha256_bytes(carrier_saved.read_bytes())!=carrier['originalHash']:
            raise ValueError('The original shader backup changed; recovery was stopped.')
        carrier_current=runtime.sha256_bytes(carrier_path.read_bytes())
        if carrier_current not in (carrier['originalHash'],carrier['patchedHash']):raise ValueError('The shader carrier changed; its recovery backup was retained.')
    files=[]
    for entry in record['generated']:
        name=entry['name']
        if not re.fullmatch(r'RSND_[A-Za-z0-9_]+\.(upk|tfc)',name):raise ValueError('Invalid private material recovery path.')
        path=cooked/name
        if path.exists() and runtime.sha256_bytes(path.read_bytes())!=entry['sha256']:raise ValueError('A private material file changed; its recovery record was retained.')
        files.append(path)
    preload=record.get('preload')
    if preload:
        path=Path(preload['path']);block=bytes.fromhex(preload['blockHex']);data=path.read_bytes() if path.exists() else b''
        if block not in data and MARKER.encode(preload['encoding']) in data:raise ValueError('The No Decal preload was edited; its recovery record was retained.')
        if block in data:
            pending=path.with_suffix('.rocketswap-new');pending.write_bytes(data.replace(block,b'',1));os.replace(pending,path)
    if current!=record['originalHash']:
        pending=body.with_suffix('.rocketswap-new');pending.write_bytes(saved.read_bytes());os.replace(pending,body)
    if carrier_path and carrier_current!=carrier['originalHash']:
        pending=carrier_path.with_suffix('.rocketswap-new');pending.write_bytes(carrier_saved.read_bytes());os.replace(pending,carrier_path)
    for path in files:path.unlink(missing_ok=True)
    record_path.unlink();saved.unlink(missing_ok=True)
    if carrier_path:carrier_saved.unlink(missing_ok=True)
    return runtime.result(True,'Original No Decal material restored; owned decal templates were unchanged.')


def apply(runtime,config):
    if int(config.get('skinId',0))!=0:raise ValueError('The private No Decal route requires SkinID 0.')
    if int(config.get('sourceSkinId',0))>0:
        return runtime.result(False,'This decal needs a material that cannot safely load on No Decal yet. The custom decal was not installed.')
    cooked,backup,*_=runtime.common_paths(config)
    backup.mkdir(parents=True,exist_ok=True)
    record_path=backup/RECORD
    if record_path.exists():raise ValueError('Restore the previous No Decal material before applying.')
    original=(cooked/config['bodyPackage']).read_bytes()
    carrier_original=None
    if int(config.get('sourceSkinId',0))>0:
        carrier_original=(cooked/config['sourcePackage']).read_bytes()
    output,generated,preload=prepare(runtime,config)
    carrier_output=None
    if carrier_original is not None:
        carrier_output=next((p for p in generated if p.name==config['sourcePackage']),None)
        if carrier_output is None:raise ValueError('A registered shader carrier was not prepared.')
        generated=[p for p in generated if p!=carrier_output]
        if (cooked/carrier_output.name).read_bytes()!=carrier_original:raise ValueError('The shader carrier changed during preparation.')
    if any((cooked/p.name).exists() for p in generated):raise ValueError('Private No Decal files already exist; restore them before applying.')
    body=cooked/output.name;saved=backup/'no-decal-body-original.upk'
    if body.read_bytes()!=original:raise ValueError('The body package changed during preparation; no material was installed.')
    saved.write_bytes(original)
    record=dict(body=body.name,originalHash=runtime.sha256_bytes(original),patchedHash=runtime.sha256_bytes(output.read_bytes()),generated=[dict(name=p.name,sha256=runtime.sha256_bytes(p.read_bytes())) for p in generated])
    if carrier_output:
        (backup/'no-decal-shader-original.upk').write_bytes(carrier_original)
        record['carrier']=dict(name=carrier_output.name,originalHash=runtime.sha256_bytes(carrier_original),patchedHash=runtime.sha256_bytes(carrier_output.read_bytes()))
    preload_data=None
    if preload:
        path,before,block=preload_block(config,preload)
        encoding='utf-16-le' if before.startswith(b'\xff\xfe') else 'utf-16-be' if before.startswith(b'\xfe\xff') else 'utf-8'
        record['preload']=dict(path=str(path),blockHex=block.hex(),encoding=encoding)
        preload_data=(path,before+block)
    record_path.write_text(json.dumps(record),encoding='utf-8')
    temporary=[]
    def write_pending(path,payload):
        with path.open('xb') as stream:
            temporary.append(path)
            stream.write(payload)
    try:
        for path in generated:
            pending=cooked/(path.name+'.rocketswap-new')
            try:
                write_pending(pending,path.read_bytes())
                # Windows rename refuses an existing destination. Never replace
                # a private file created by another operation in the meantime.
                pending.rename(cooked/path.name)
            finally:
                if pending in temporary:pending.unlink(missing_ok=True)
        if preload_data:
            path,data=preload_data;path.parent.mkdir(parents=True,exist_ok=True);pending=path.with_suffix('.rocketswap-new');pending.write_bytes(data);os.replace(pending,path)
        if carrier_output:
            carrier_path=cooked/carrier_output.name;pending=carrier_path.with_suffix('.rocketswap-new');write_pending(pending,carrier_output.read_bytes());os.replace(pending,carrier_path)
        pending=body.with_suffix('.rocketswap-new');write_pending(pending,output.read_bytes());os.replace(pending,body)
        return runtime.result(True,'Custom material applied to SkinID 0 / No Decal. Normal decal templates are unchanged.')
    except Exception:
        restore(runtime,config)
        raise
    finally:
        for pending in temporary:pending.unlink(missing_ok=True)
