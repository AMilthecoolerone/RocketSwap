"""Append a private material graph to its registered shader carrier.

Rocket League's cipher lookup requires an existing cooked filename. Never
publish renamed encrypted packages. Existing carrier objects and cache bytes
stay intact; only the No Decal import uses the appended graph.
"""
import dataclasses
import re
import struct
from pathlib import Path


def prepare(r,config,stage,keys,texconv):
    import no_decal_slot as s
    u=r.upk
    source=Path(config['cookedDir'])/config['sourcePackage']
    if not re.fullmatch(r'skin_[A-Za-z0-9_]+_SF\.upk',source.name,re.I):
        raise ValueError('The shader carrier needs a registered cooked skin filename.')
    _,p,provider,_,encrypted=u.resolve_input_package(source,stage/'registered-source',keys.parent)
    if not encrypted or provider is None:raise ValueError('Unsupported shader carrier encryption.')
    # Header growth is permitted only for these decoded shader object layouts.
    # Mesh/audio/bulk-data packages are never relocated by this path.
    allowed={'Material','MaterialInstanceConstant','MaterialFunction','Package','Texture2D',
             'ObjectReferencer','ProductAsset_Skin_TA','ProductAssetReferenceBody_TA'}
    for e in p.exports:
        cls=p.export_class_name(e)
        if cls not in allowed and not cls.startswith('MaterialExpression'):
            raise ValueError('Shader carrier has unsupported native data: '+cls)
    source_id=s.material_asset(r,p)
    if source_id<=0:raise ValueError('External shader carriers are unsupported.')
    fields={re.sub('[^a-z0-9]','',k.lower()):Path(v) for k,v in config['decalFields'].items()}
    parameters=s.texture_parameters(r,p,p.exports[source_id-1]);selected={}
    for field,image in fields.items():
        key='1diffuseskin' if field in ('skin','diffuseskin') else field
        target=parameters.get(key)
        if target is None and key in ('1diffuseskin','diffuse'):
            candidates=[e.table_index+1 for e in p.exports if p.export_class_name(e)=='Texture2D' and
                        p.resolve_name(e.object_name).lower().endswith('_basecolor') and
                        not p.resolve_name(e.object_name).lower().startswith(('body_','chassis_'))]
            if len(candidates)==1:target=candidates[0]
        if not target or target<0 or p.export_class_name(p.exports[target-1])!='Texture2D':
            raise ValueError('No verified source texture binding for '+field+'.')
        if target in selected:raise ValueError('Two images bind to the same shader texture.')
        selected[target]=image
    clones=[e for e in p.exports if p.export_class_name(e) not in
            ('ObjectReferencer','ProductAsset_Skin_TA','ProductAssetReferenceBody_TA')]
    mapping={e.table_index+1:len(p.exports)+i+1 for i,e in enumerate(clones)}
    names=[dataclasses.replace(n) for n in p.names];name_ids={n.name:n.index for n in names}
    def name_id(name):
        if name not in name_ids:
            # Preserve the carrier's client/server load flags for new names.
            name_ids[name]=len(names);names.append(u.NameEntry(len(names),name,p.names[0].flags))
        return name_ids[name]
    def object_id(index):
        if index<=0:return index
        if index not in mapping:raise ValueError('Private shader graph references an excluded asset.')
        return mapping[index]
    data=bytearray(p.file_bytes);exports=[dataclasses.replace(e) for e in p.exports];caches={}
    for e in clones:
        cls=p.export_class_name(e);raw=bytearray(p.object_data(e))
        refs,end=s.tagged_refs(p,raw,4,len(raw))
        for at in refs:struct.pack_into('<i',raw,at,object_id(s.i32(raw,at)))
        if cls in ('Material','MaterialInstanceConstant'):
            quality=s.i32(raw,end)
            if quality not in (1,3):raise ValueError('Unsupported shader quality layout.')
            arrays=[]
            for at in range(end+4,len(raw)-36,4):
                # The resource's platform mask is independent of quality count.
                if struct.unpack_from('<ii',raw,at)!=(0,0) or s.i32(raw,at+8) not in (1,3):continue
                count=s.i32(raw,at+32)
                if not 1<=count<=64 or at+36+count*4>len(raw):continue
                values=struct.unpack_from('<'+'i'*count,raw,at+36)
                def texture(value):
                    if value==0:return True
                    if 0<value<=len(p.exports):return p.export_class_name(p.exports[value-1]).startswith('Texture')
                    if -len(p.imports)<=value<0:return p.resolve_name(p.imports[-value-1].class_name).startswith('Texture')
                    return False
                if all(texture(v) for v in values):arrays.append((at+36,values))
            if len(arrays)!=quality.bit_count():raise ValueError('Unsupported native shader texture bindings.')
            for at,values in arrays:
                for i,value in enumerate(values):struct.pack_into('<i',raw,at+i*4,object_id(value))
        elif cls=='Texture2D':
            texture=r.parse_texture(p,p.resolve_name(e.object_name))
            props,_=r.property_map(p,e)
            if texture.tfc_name:
                match=re.fullmatch(r'Textures(\d+)',texture.tfc_name)
                if not match:raise ValueError('Unsupported shader texture cache.')
                cache_name='RSND_'+match[1].zfill(len(texture.tfc_name)-5)
                struct.pack_into('<i',raw,props['TextureFileCacheName'].value_offset,name_id(cache_name))
                caches.setdefault(cache_name,bytearray())
            for mip in texture.mips:
                encoded=r.encode_texture_mip(selected[e.table_index+1],mip.width,mip.height,texture.format_name,stage,texconv) if e.table_index+1 in selected else None
                if mip.offset64 is None:
                    if encoded is not None:raw[mip.data_offset:mip.data_offset+mip.disk_size]=encoded
                else:
                    payload=r.build_tfc_payload(encoded) if encoded is not None else r.read_file_range(Path(config['cookedDir'])/(texture.tfc_name+'.tfc'),mip.offset64,mip.disk_size)
                    cache=caches[cache_name]
                    struct.pack_into('<Q',raw,mip.offset64_offset,len(cache))
                    struct.pack_into('<I',raw,mip.disk_size_offset,len(payload));cache.extend(payload)
        elif raw[end:] not in (b'',bytes(4)):
            raise ValueError('Unsupported native shader object: '+cls)
        new_name=e.object_name
        if cls=='Package' and e.outer_index==0:
            original=p.resolve_name(e.object_name)
            private='RSND_'+(original[5:] if original.lower().startswith('skin_') else original)
            new_name=s.plain_name(u,p,name_id(private))
        exports.append(dataclasses.replace(e,table_index=len(exports),outer_index=object_id(e.outer_index),
            class_index=object_id(e.class_index),super_index=object_id(e.super_index),
            archetype_index=object_id(e.archetype_index),object_name=new_name,
            serial_offset=len(data),serial_size=len(raw)))
        data.extend(raw)
    extended=dataclasses.replace(p,exports=exports,file_bytes=bytes(data))
    rebuilt=u._replace_header_tables(extended,names,p.imports)
    output=stage/source.name;u.build_reencrypted_package(source,rebuilt,provider,output)
    s.verify_installed_policy(r,source,output,False)
    _,checked,*_=u.resolve_input_package(output,stage/'registered-verified',keys.parent)
    for old in p.exports:
        if p.object_data(old)!=checked.object_data(checked.exports[old.table_index]):
            raise ValueError('An original shader carrier object changed.')
    material_id=mapping[source_id]
    if not checked.resolve_object_path(material_id).startswith('RSND_'):
        raise ValueError('Private shader material is not isolated.')
    outputs=[]
    for name,payload in caches.items():
        file=stage/(name+'.tfc');file.write_bytes(payload);outputs.append(file)
    return output,outputs,checked,material_id
