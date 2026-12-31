"""Separate No Decal mesh materials from the body's normal SkinParameters.

Never change canonical body textures, body SkinParameters or existing materials.
Named shader staging is experimental. Production installation is blocked until
the game-specific cipher/loading context is supported and verified in-game.
"""
import ctypes
import dataclasses
import json
import os
import re
import shutil
import struct
import uuid
from ctypes import wintypes
from pathlib import Path

RECORD = 'no_decal_slot.json'
MARKER = '; RocketSwap No Decal slot preload'
# The texture cache every No Decal apply creates in the game folder.
PRIVATE_CACHE = 'RSND_0000'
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
    if len(bodies) > 1:
        non_dev = [e for e in bodies if not package.resolve_name(e.object_name).lower().endswith('_dev')]
        if non_dev:
            bodies = non_dev
    if len(bodies) != 1:
        raise ValueError('This body needs a verified No Decal material mapping.')
    body = bodies[0]
    mesh_id = property_value(package, body, 'Mesh', runtime)
    body_props, _ = runtime.property_map(package, body)
    skin_slot = (
        i32(package.object_data(body), body_props['SkinMaterialIndex'].value_offset)
        if 'SkinMaterialIndex' in body_props
        else 0
    )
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
    if 'SkinMaterialIndex' not in body_props:
        # When SkinMaterialIndex is omitted (UE3 default 0), confirm slot 0 has
        # diffuse+blankskin textures; otherwise find the unique matching slot.
        def _has_body_skin(ref):
            mic_exp = package.exports[ref-1]
            mic_raw = package.object_data(mic_exp)
            rlist, _ = tagged_refs(package, mic_raw, 4, len(mic_raw))
            names = [
                package.resolve_name(package.exports[i32(mic_raw, p)-1].object_name).lower()
                for p in rlist
                if i32(mic_raw, p) > 0 and package.export_class_name(package.exports[i32(mic_raw, p)-1]) == 'Texture2D'
            ]
            return any('blankskin' in n for n in names)
        if not _has_body_skin(refs[skin_slot]):
            matching = [i for i, ref in enumerate(refs) if _has_body_skin(ref)]
            if len(matching) == 1:
                skin_slot = matching[0]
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
    if end == len(raw):
        if replaced != set(replacements):
            raise ValueError('This material needs a verified private texture binding.')
        return raw
    if end + 4 > len(raw):
        raise ValueError('Unsupported material quality layout.')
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


def _is_octane_body(config):
    body_pkg = str(config.get('bodyPackage') or '').strip().lower()
    return body_pkg == 'body_octane_sf.upk' or int(config.get('bodyId', -1)) == 23


def _resolve_no_decal_artwork(config, stage):
    from PIL import Image
    fields = config.get('decalFields') or {}
    canonical = {re.sub('[^a-z0-9]', '', k.lower()): Path(v) for k, v in fields.items() if v}
    diffuse = (
        canonical.get('diffuse')
        or canonical.get('bodydiffuse')
        or canonical.get('basecolor')
        or canonical.get('1diffuseskin')
        or canonical.get('diffuseskin')
        or canonical.get('skin')
    )
    if diffuse is None and config.get('diffusePath'):
        candidate = Path(config['diffusePath'])
        if candidate.is_file():
            diffuse = candidate
    chassis = (
        canonical.get('chassisdiffuse')
        or canonical.get('chassisbasecolor')
        or canonical.get('chassis')
    )
    if not diffuse:
        raise ValueError('The pack has no compatible body diffuse or skin artwork.')
    # Flatten diffuse artwork to opaque RGB so MasterPaint_MAT displays solid
    # custom artwork without alpha cutouts, and always pair it with a private
    # neutral black BlankSkin mask (RGBA 0,0,0,255).
    with Image.open(diffuse) as img:
        rgba = img.convert('RGBA')
        opaque = Image.new('RGBA', rgba.size, (0, 0, 0, 255))
        opaque.alpha_composite(rgba)
        diffuse_out = stage / 'private-body-diffuse.png'
        opaque.convert('RGB').save(diffuse_out)
    mask = stage / 'private-neutral-mask.png'
    Image.new('RGBA', (1, 1), (0, 0, 0, 255)).save(mask)
    chassis_out = None
    if chassis and chassis.is_file():
        with Image.open(chassis) as img:
            rgba = img.convert('RGBA')
            opaque = Image.new('RGBA', rgba.size, (0, 0, 0, 255))
            opaque.alpha_composite(rgba)
            chassis_out = stage / 'private-chassis-diffuse.png'
            opaque.convert('RGB').save(chassis_out)
    return diffuse_out, mask, chassis_out


# The empty Startup.upk export that Profile Pictures fills at every launch. Must
# match SLOT - 1 in tools/native-cosmetics/avatar_texture.py.
PORTRAIT_EXPORT_INDEX = 3815


def free_startup_exports(upk, package):
    """Empty Startup.upk exports a decal may use."""
    return [e.table_index for e in package.exports
            if e.table_index != PORTRAIT_EXPORT_INDEX and upk.ParsedPackage.is_placeholder_export(package, e)]


def prepare_octane_stock(runtime, config, package, data, stage, texconv):
    """Patch Octane's No Decal material (Body_Octane.MIC_Body_Octane) in Startup.upk.

    Body_Octane_SF.upk imports its stock materials from Startup.upk instead of
    exporting them locally. We clone Octane's diffuse/mask (and optional chassis)
    textures into Startup.upk's free placeholder exports pointing to RSND_0000.tfc
    and rebind MIC_Body_Octane (and OctaneChassis_MIC if chassis provided) in
    place. All original textures remain untouched and restore() restores Startup.upk
    bit-for-bit.
    """
    u = runtime.upk
    diffuse, mask, chassis = _resolve_no_decal_artwork(config, stage)

    def _find_export(path_lower):
        matches = [
            e for e in package.exports
            if package.resolve_object_path(e.table_index + 1).lower() == path_lower
            and package.export_class_name(e) == 'MaterialInstanceConstant'
        ]
        if len(matches) != 1:
            raise ValueError('Octane No Decal material not found in Startup.upk: ' + path_lower)
        return matches[0]

    body_mic = _find_export('body_octane.mic_body_octane')
    raw_mic = package.object_data(body_mic)
    refs, _ = tagged_refs(package, raw_mic, 4, len(raw_mic))
    texture_ids = set(
        i32(raw_mic, at) for at in refs
        if i32(raw_mic, at) > 0
        and package.export_class_name(package.exports[i32(raw_mic, at) - 1]) == 'Texture2D'
    )
    targets = []
    for label, image, tokens in [
        ('Diffuse', diffuse, ('_d', '_diffuse', '_basecolor')),
        ('Mask', mask, ('blankskin',)),
    ]:
        matches = [
            idx for idx in texture_ids
            if any(t in package.resolve_name(package.exports[idx - 1].object_name).lower() for t in tokens)
            and (label == 'Mask' or not any(
                t in package.resolve_name(package.exports[idx - 1].object_name).lower()
                for t in ('normal', 'blankskin', 'curvature', 'detail', 'mask')
            ))
        ]
        if len(matches) != 1:
            raise ValueError('Octane default ' + label + ' is ambiguous.')
        targets.append((matches[0], image, 'RSND_Body' + label, body_mic.table_index))

    if chassis:
        chassis_mic = _find_export('body_octane.octanechassis_mic')
        raw_ch = package.object_data(chassis_mic)
        ch_refs, _ = tagged_refs(package, raw_ch, 4, len(raw_ch))
        ch_matches = []
        for at in ch_refs:
            texid = i32(raw_ch, at)
            if 0 < texid <= len(package.exports) and package.export_class_name(package.exports[texid - 1]) == 'Texture2D':
                tname = package.resolve_name(package.exports[texid - 1].object_name).lower()
                if ('chassis' in tname or 'chasis' in tname) and tname.endswith('_d'):
                    ch_matches.append(texid)
        ch_matches = list(dict.fromkeys(ch_matches))
        if len(ch_matches) == 1:
            targets.append((ch_matches[0], chassis, 'RSND_ChassisDiffuse', chassis_mic.table_index))

    cache_name = PRIVATE_CACHE
    names = reserve_names(u, package, data, [cache_name] + [t[2] for t in targets])
    free = free_startup_exports(u, package)
    if len(free) < len(targets):
        raise ValueError('Not enough empty export slots in Startup.upk for Octane No Decal.')
    exports = [dataclasses.replace(e) for e in package.exports]
    cache = bytearray()
    replacements = {}
    for old_id, image, name, mic_table_index in targets:
        texture = runtime.parse_texture(package, package.resolve_name(package.exports[old_id - 1].object_name))
        raw = bytearray(package.object_data(texture.export))
        props, _ = runtime.property_map(package, texture.export)
        struct.pack_into('<i', raw, props['TextureFileCacheName'].value_offset, names[cache_name])
        for mip in texture.mips:
            encoded = runtime.encode_texture_mip(image, mip.width, mip.height, texture.format_name, stage, texconv)
            if mip.offset64 is not None:
                payload = runtime.build_tfc_payload(encoded)
                struct.pack_into('<Q', raw, mip.offset64_offset, len(cache))
                struct.pack_into('<I', raw, mip.disk_size_offset, len(payload))
                cache.extend(payload)
            else:
                raw[mip.data_offset:mip.data_offset + mip.disk_size] = encoded
        index = free.pop(0)
        new_id = index + 1
        exports[index] = dataclasses.replace(
            texture.export,
            table_index=index,
            object_name=plain_name(u, package, names[name]),
            serial_offset=len(data),
            serial_size=len(raw),
        )
        data.extend(raw)
        replacements.setdefault(mic_table_index, {})[old_id] = new_id

    modified_mics = set()
    for mic_table_index, mapping in replacements.items():
        original = package.exports[mic_table_index]
        raw = clone_mic(runtime, package, original, mapping)
        exports[mic_table_index] = dataclasses.replace(
            original,
            serial_offset=len(data),
            serial_size=len(raw),
        )
        data.extend(raw)
        modified_mics.add(mic_table_index)

    new_table = b''.join(u.serialize_export_entry(e, package.summary) for e in exports)
    old_table = b''.join(u.serialize_export_entry(e, package.summary) for e in package.exports)
    if len(new_table) != len(old_table):
        raise ValueError('Octane No Decal export table changed size.')
    data[package.summary.export_offset:package.summary.export_offset + len(old_table)] = new_table
    private = stage / (cache_name + '.tfc')
    private.write_bytes(cache)
    return [private], modified_mics


def prepare_stock(runtime, config, package, source, provider, data, mesh, slots_at, slots, skin_slot, stage, keys, texconv):
    u = runtime.upk
    diffuse, mask, chassis = _resolve_no_decal_artwork(config, stage)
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
    cache_name=PRIVATE_CACHE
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


def _repair_reencrypted_package(u, source, rebuilt, provider):
    """Preserve UE3's opaque encrypted-header alignment and prefix (last_block_size).

    rl_upk_editor.build_reencrypted_package can shift the first compressed chunk
    and rewrite last_block_size, which causes Rocket League's DecryptAESBlock to
    reject the package at startup even though offline decoding succeeds.
    """
    orig_summary, orig_meta, orig_enc, orig_key = u.find_valid_key(source, provider)
    new_summary, new_meta, new_enc, new_key = u.find_valid_key(rebuilt, provider)
    orig_plain = bytearray(u.DecryptionProvider.decrypt_ecb(orig_key, orig_enc))
    new_plain = bytearray(u.DecryptionProvider.decrypt_ecb(new_key, new_enc))
    orig_chunks, orig_entry_size = u.parse_rl_compressed_chunks(
        bytes(orig_plain),
        orig_meta.compressed_chunks_offset,
        package_size=source.stat().st_size,
        expected_uncompressed_offset=orig_summary.depends_offset,
        return_entry_size=True,
    )
    new_chunks, new_entry_size = u.parse_rl_compressed_chunks(
        bytes(new_plain),
        new_meta.compressed_chunks_offset,
        package_size=rebuilt.stat().st_size,
        expected_uncompressed_offset=new_summary.depends_offset,
        return_entry_size=True,
    )
    if orig_entry_size != new_entry_size:
        raise ValueError('Rebuilt package chunk table entry size changed unexpectedly.')
    delta = new_chunks[0].compressed_offset - orig_chunks[0].compressed_offset
    output = bytearray(rebuilt.read_bytes())
    if delta:
        if delta < 0 or delta > 64:
            raise ValueError(f'Unexpected encrypted header alignment delta {delta}')
        fixed = [
            u.FCompressedChunk(c.uncompressed_offset, c.uncompressed_size, c.compressed_offset - delta, c.compressed_size)
            for c in new_chunks
        ]
        table = u.serialize_rl_chunk_table(fixed, new_entry_size)
        start = new_meta.compressed_chunks_offset
        new_plain[start:start + len(table)] = table
        encrypted = u.DecryptionProvider.encrypt_ecb(new_key, bytes(new_plain))
        enc_start = new_summary.name_offset
        output[enc_start:enc_start + len(new_enc)] = encrypted
        del output[enc_start + len(new_enc):enc_start + len(new_enc) + delta]
        offsets = u._find_summary_offsets(bytes(output))
        u.patch_i32_le(output, offsets['total_header_size_offset'], orig_summary.total_header_size)
    # Preserve the exact unencrypted prefix (including opaque last_block_size)
    # for these in-place name/export edits.
    for field in ('name_offset', 'depends_offset', 'name_count', 'import_count', 'export_count'):
        if getattr(orig_summary, field) != getattr(new_summary, field):
            raise ValueError('No Decal package changed its loader layout: ' + field)
    output[:orig_summary.name_offset] = source.read_bytes()[:orig_summary.name_offset]
    rebuilt.write_bytes(output)


def prepare(runtime,config):
    cooked,backup,work,keys,texconv=runtime.common_paths(config)
    stage=work/'no-decal-slot';stage.mkdir(parents=True,exist_ok=True)
    octane=_is_octane_body(config)
    source=cooked/('Startup.upk' if octane else config['bodyPackage'])
    u=runtime.upk
    _,package,provider,_,encrypted=u.resolve_input_package(source,stage/'body-source',keys.parent)
    if not encrypted or provider is None:raise ValueError('Unsupported body package encryption.')
    data=bytearray(package.file_bytes)
    if octane:
        generated,modified_mics=prepare_octane_stock(runtime,config,package,data,stage,texconv)
        preload=None
    else:
        body,mesh,slots_at,slots,skin_slot=mesh_slots(runtime,package)
        generated,preload=prepare_stock(runtime,config,package,source,provider,data,mesh,slots_at,slots,skin_slot,stage,keys,texconv)
    output=stage/source.name;u.build_reencrypted_package(source,bytes(data),provider,output)
    _repair_reencrypted_package(u,source,output,provider)
    verify_installed_policy(runtime,source,output,False)
    _,checked,*_=u.resolve_input_package(output,stage/'body-verified',keys.parent)
    if checked.summary.package_flags != package.summary.package_flags:
        raise ValueError('The prepared body has an incorrect material loading policy.')
    if octane:
        for index,old in enumerate(package.exports):
            if old.serial_size and old.table_index not in modified_mics and package.object_data(old)!=checked.object_data(checked.exports[index]):
                raise ValueError('An unrelated Startup.upk export changed during Octane No Decal preparation.')
    else:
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


_STOCK_STARTUP_HASHES = frozenset((
    '062682f1c9c5bca132b5aaca18c68fc0df5743ad3a2fdac420566fe18fb644b1',
    'c4050f0a05cf304215bbe7200d4b3ff7f2995970bcb51f6847594020361d8957',
    '343efb7f02734cd9b693d56cb8e967b9618c4ad3dc3314de4a8cdc0d8c7f187b',
    'bb792e247316a7b2491c5b14cb3384ac9f66db546f6a77569eb043c707c22a75',
    'f81d9a1204de27ee0cea8316f2fd362db985a287b7afca6e3545b7a4af46c8cf',
))
_STOCK_BODY_HASHES_CACHE = None


def _verified_stock_body_hashes(body_name):
    if body_name.lower() == 'startup.upk':
        return _STOCK_STARTUP_HASHES
    global _STOCK_BODY_HASHES_CACHE
    if _STOCK_BODY_HASHES_CACHE is None:
        loaded = {}
        here = Path(__file__).resolve()
        candidate_dirs = [
            here.parents[2] / 'native-cosmetics',
            here.parents[3] / 'native-avatar' / 'runtime' / 'RocketSwap.NativeAvatar' / '_internal',
            here.parents[2] / 'native-avatar' / 'runtime' / 'RocketSwap.NativeAvatar' / '_internal',
        ]
        for directory in candidate_dirs:
            if not directory.is_dir():
                continue
            for filename in ('WheelCamberBodies.json', 'WheelCamberBodiesLegacy.json'):
                path = directory / filename
                if not path.is_file():
                    continue
                try:
                    raw = json.loads(path.read_text(encoding='utf-8-sig'))
                except (OSError, ValueError):
                    continue
                if not isinstance(raw, dict):
                    continue
                for pkg, val in raw.items():
                    bucket = loaded.setdefault(pkg.lower(), set())
                    if isinstance(val, str):
                        bucket.add(val.lower())
                    elif isinstance(val, list):
                        for h in val:
                            if isinstance(h, str):
                                bucket.add(h.lower())
            if loaded:
                break
        _STOCK_BODY_HASHES_CACHE = loaded
    return _STOCK_BODY_HASHES_CACHE.get(body_name.lower(), set())


def restore(runtime,config):
    cooked,backup,*_=runtime.common_paths(config)
    record_path=backup/RECORD
    if not record_path.exists():return runtime.result(True,'No Decal material already restored.')
    record=json.loads(record_path.read_text(encoding='utf-8'))
    if not re.fullmatch(r'[A-Za-z0-9_]+\.upk',record.get('body','')):raise ValueError('Invalid body recovery path.')
    # Every game install shares this one backup folder. Restore the install the
    # record was made in: restoring the selected one instead would drop the
    # record and leave the other install changed with no way back.
    recorded=record.get('cookedDir')
    if recorded and (Path(recorded)/record['body']).is_file():cooked=Path(recorded)
    body=cooked/record['body'];saved=backup/'no-decal-body-original.upk'
    if not saved.is_file() or runtime.sha256_bytes(saved.read_bytes())!=record['originalHash']:raise ValueError('The original body backup changed; recovery was stopped.')
    current=runtime.sha256_bytes(body.read_bytes())
    body_stock_updated=False
    if current not in (record['originalHash'],record['patchedHash']):
        if current.lower() in _verified_stock_body_hashes(record['body']):
            body_stock_updated=True
        else:
            raise ValueError('The body package changed; its recovery backup was retained.')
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
    if not body_stock_updated and current!=record['originalHash']:
        pending=body.with_suffix('.rocketswap-new');pending.write_bytes(saved.read_bytes());os.replace(pending,body)
    if carrier_path and carrier_current!=carrier['originalHash']:
        pending=carrier_path.with_suffix('.rocketswap-new');pending.write_bytes(carrier_saved.read_bytes());os.replace(pending,carrier_path)
    for path in files:path.unlink(missing_ok=True)
    record_path.unlink()
    if not body_stock_updated:
        saved.unlink(missing_ok=True)
    if carrier_path:carrier_saved.unlink(missing_ok=True)
    return runtime.result(True,'Original No Decal material restored; owned decal templates were unchanged.')


def _game_running():
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    class Entry(ctypes.Structure):
        _fields_=[('size',wintypes.DWORD),('usage',wintypes.DWORD),('pid',wintypes.DWORD),('heap',ctypes.c_void_p),
                  ('module',wintypes.DWORD),('threads',wintypes.DWORD),('parent',wintypes.DWORD),
                  ('priority',wintypes.LONG),('flags',wintypes.DWORD),('name',wintypes.WCHAR*260)]
    kernel.CreateToolhelp32Snapshot.restype=ctypes.c_void_p
    kernel.Process32FirstW.argtypes=[ctypes.c_void_p,ctypes.POINTER(Entry)]
    kernel.Process32NextW.argtypes=[ctypes.c_void_p,ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes=[ctypes.c_void_p]
    handle=kernel.CreateToolhelp32Snapshot(2,0)
    if handle in (None,ctypes.c_void_p(-1).value):return True
    try:
        entry=Entry();entry.size=ctypes.sizeof(entry)
        more=kernel.Process32FirstW(handle,ctypes.byref(entry))
        if not more:return True
        while more:
            if entry.name.lower()=='rocketleague.exe':return True
            more=kernel.Process32NextW(handle,ctypes.byref(entry))
        return False
    finally:kernel.CloseHandle(handle)


def _package_uses(u,package,provider,name):
    """Whether a package's name table contains this lower-case name."""
    with package.open('rb') as stream:
        size=u.parse_file_summary(stream).total_header_size
        stream.seek(0);header=stream.read(size)
    if name in header.lower():return True
    try:_,_,encrypted,key=u.find_valid_key(package,provider)
    except ValueError as error:
        # prepare() needs the same keys, so it cannot have changed this package.
        if 'Unknown Decryption key' in str(error):return False
        raise
    return name in u.DecryptionProvider.decrypt_ecb(key,encrypted).lower()


def _set_aside_leftover(runtime,config,body_name,body_bytes):
    """Move a private cache that lost its recovery record to the backup folder.

    restore() cannot remove it without the record, so it would block every later
    apply. It only moves once nothing installed can still need it.
    """
    cooked,backup,_,keys,_=runtime.common_paths(config)
    leftover=cooked/(PRIVATE_CACHE+'.tfc')
    if not leftover.exists():return
    if _game_running():raise ValueError('Close Rocket League before applying this custom texture.')
    found='A file from an earlier custom texture is still in the game folder, '
    verify=" Verify Rocket League's files in your launcher, then apply again."
    if runtime.sha256_bytes(body_bytes).lower() not in _verified_stock_body_hashes(body_name):
        raise ValueError(found+f'and RocketSwap could not confirm that {body_name} is the official game file.'+verify)
    # Only Startup.upk and body packages are ever pointed at this cache.
    provider=runtime.upk.DecryptionProvider(str(keys))
    for package in sorted(cooked.iterdir()):
        name=package.name.lower()
        if name!='startup.upk' and not (name.startswith('body_') and name.endswith('.upk')):continue
        try:used=_package_uses(runtime.upk,package,provider,PRIVATE_CACHE.lower().encode('ascii'))
        except (OSError,EOFError,ValueError,struct.error) as error:
            raise ValueError(found+f'and RocketSwap could not check {package.name}.'+verify) from error
        if used:raise ValueError(found+f'and {package.name} still uses it.'+verify)
    folder=backup/'Superseded';folder.mkdir(parents=True,exist_ok=True)
    target=folder/leftover.name
    if target.exists():target=folder/f'{leftover.stem}.{uuid.uuid4().hex}{leftover.suffix}'
    shutil.move(leftover,target)


def apply(runtime,config):
    if int(config.get('skinId',0))!=0:raise ValueError('The private No Decal route requires SkinID 0.')
    cooked,backup,*_=runtime.common_paths(config)
    backup.mkdir(parents=True,exist_ok=True)
    record_path=backup/RECORD
    if record_path.exists():raise ValueError('Restore the previous No Decal material before applying.')
    target_pkg='Startup.upk' if _is_octane_body(config) else config['bodyPackage']
    original=(cooked/target_pkg).read_bytes()
    _set_aside_leftover(runtime,config,target_pkg,original)
    output,generated,preload=prepare(runtime,config)
    carrier_output=None
    if any((cooked/p.name).exists() for p in generated):raise ValueError('Private No Decal files already exist; restore them before applying.')
    body=cooked/output.name;saved=backup/'no-decal-body-original.upk'
    if body.read_bytes()!=original:raise ValueError('The body package changed during preparation; no material was installed.')
    saved.write_bytes(original)
    record=dict(cookedDir=str(cooked),body=body.name,originalHash=runtime.sha256_bytes(original),patchedHash=runtime.sha256_bytes(output.read_bytes()),generated=[dict(name=p.name,sha256=runtime.sha256_bytes(p.read_bytes())) for p in generated])
    if carrier_output:
        (backup/'no-decal-shader-original.upk').write_bytes(carrier_original)
        record['carrier']=dict(name=carrier_output.name,originalHash=runtime.sha256_bytes(carrier_original),patchedHash=runtime.sha256_bytes(carrier_output.read_bytes()))
    preload_data=None
    if preload:
        path,before,block=preload_block(config,preload)
        encoding='utf-16-le' if before.startswith(b'\xff\xfe') else 'utf-16-be' if before.startswith(b'\xfe\xff') else 'utf-8'
        record['preload']=dict(path=str(path),blockHex=block.hex(),encoding=encoding)
        preload_data=(path,before+block)
    # Write the whole record before any game file changes, and never leave a
    # half-written one behind: restore() could not read it.
    pending=record_path.with_suffix('.rocketswap-new')
    pending.write_text(json.dumps(record),encoding='utf-8');os.replace(pending,record_path)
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
