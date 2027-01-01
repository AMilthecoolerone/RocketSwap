"""Prepare a private inline UI texture using an unused Startup export slot."""
from dataclasses import replace
from io import BytesIO
import struct
import zlib
from PIL import Image
import rl_upk_editor as editor

SLOT=3816
TEXTURE_PATH='gfx_shared.Underglow'

def add_private_texture(package,data,pixels):
    paths={package.resolve_object_path(i):i for i in range(1,len(package.exports)+1)}
    if TEXTURE_PATH in paths:raise ValueError('Private avatar texture already exists')
    reserved=package.exports[SLOT-1]
    # Decals applied with RocketSwap 2.9.0 or older could take this slot (issue 224).
    if package.resolve_name(reserved.object_name).startswith('RSND_'):
        raise ValueError('Your Octane decal uses the place Profile Pictures needs. In Custom Textures, restore the decal and apply it again, then launch.')
    if (reserved.class_index or reserved.outer_index or reserved.super_index or reserved.archetype_index or
        reserved.serial_size or reserved.serial_offset or reserved.object_flags or reserved.net_objects or
        package.resolve_name(reserved.object_name)!='None'):
        raise ValueError('The reserved portrait export is no longer empty')
    # This pinned stock slot has byte matches only inside cooked mesh geometry
    # and compressed movie data. It has no export metadata or UObject references.
    for export in package.exports:
        if SLOT in (export.class_index,export.super_index,export.outer_index,export.archetype_index):
            raise ValueError('The portrait reserve has acquired an object reference')
    donor=package.exports[paths['ProductSlots.Avatar']-1]
    raw=bytearray(package.object_data(donor))
    end,fields,valid=editor._try_parse_property_stream(package,raw,4)
    props={f.name:f for f in fields}
    if not valid or props['Format'].value!='PF_DXT5':raise ValueError('Unsupported avatar texture donor')
    if struct.unpack_from('<I',raw,end+12)[0]!=1:raise ValueError('Expected one inline portrait mip')
    at=end+16;flags,count,size=struct.unpack_from('<III',raw,at)
    if flags!=65536 or count!=16384 or size!=16384:raise ValueError('Unexpected inline portrait data')
    if struct.unpack_from('<II',raw,at+12+size)!=(128,128):raise ValueError('Unexpected portrait dimensions')
    argb=zlib.decompress(pixels)
    if len(argb)!=96*96*4:raise ValueError('Invalid portrait payload')
    rgba=bytearray(len(argb));rgba[0::4]=argb[1::4];rgba[1::4]=argb[2::4];rgba[2::4]=argb[3::4];rgba[3::4]=argb[0::4]
    image=Image.frombytes('RGBA',(96,96),bytes(rgba)).resize((128,128),Image.Resampling.LANCZOS)
    stream=BytesIO();image.save(stream,format='DDS',pixel_format='DXT5');dds=stream.getvalue()
    if dds[:4]!=b'DDS ' or dds[84:88]!=b'DXT5' or len(dds)!=128+size:raise ValueError('Could not encode native portrait texture')
    raw[at+12:at+12+size]=dds[128:]
    names={n.name:i for i,n in enumerate(package.names)}
    private=replace(donor,table_index=SLOT-1,outer_index=paths['gfx_shared'],
        object_name=editor.FNameRef(names['Underglow'],-1),
        serial_offset=len(data),serial_size=len(raw),export_flags=0)
    package.exports[SLOT-1]=private
    result=bytearray(data);result+=raw
    table=b''.join(editor.serialize_export_entry(e,package.summary) for e in package.exports)
    if len(table)!=package.summary.depends_offset-package.summary.export_offset:raise ValueError('Portrait export changed package layout')
    result[package.summary.export_offset:package.summary.depends_offset]=table
    return result
