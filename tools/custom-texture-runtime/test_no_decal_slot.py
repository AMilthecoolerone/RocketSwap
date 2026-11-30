"""Tests on copied packages. These cannot confirm the game's rendered output."""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import zipfile
import subprocess
import ctypes
import msvcrt

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(Path(__file__).parent/'Backend'))
import rocketswap_custom_texture_injector as r
import no_decal_slot as slot
GAME=Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole')
LEGACY=Path(r'C:\Users\1\AppData\Local\RocketSwapRS\CustomTextures\Backups\Custom Decals\_Active')
STAGE=ROOT/'build/no-decal-slot-tests'
KEYS=ROOT/'assets/tools/custom-textures/keys.txt'
TEXCONV=ROOT/'assets/tools/custom-textures/texconv.exe'
STAGE.mkdir(parents=True,exist_ok=True)
original_read_range=r.read_file_range

def fields(archive,folder):
    folder.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(archive) as z:
        for name in z.namelist():
            if not name.lower().endswith('.json'):continue
            try:doc=json.loads(z.read(name))
            except Exception:continue
            for variant,entry in doc.items():
                if not isinstance(entry,dict) or 'BodyID' not in entry:continue
                result={}
                prefix=name.rsplit('/',1)[0]+'/' if '/' in name else ''
                for group in ('Body','Chassis'):
                    for key,image in entry.get(group,{}).items():
                        if not isinstance(image,str) or not image:continue
                        candidates=[prefix+image,image,prefix+image+'.png',image+'.png']
                        found=next((n for n in z.namelist() if n.lower() in [c.lower() for c in candidates]),None)
                        if not found:continue
                        target=folder/(group+'-'+key+'.png');target.write_bytes(z.read(found))
                        result[('chassis' if group=='Chassis' else '')+key.lower()]=str(target)
                return entry.get('SkinID',0),result
    raise AssertionError('No decal found')

helper=next((Path(a[9:]).resolve() for a in sys.argv[1:] if a.startswith('--helper=')),None)
def sparse_caches(package,cooked):
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.DeviceIoControl.argtypes=[ctypes.c_void_p,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_void_p]
    ranges={}
    for export in package.exports:
        if package.export_class_name(export)!='Texture2D':continue
        texture=r.parse_texture(package,package.resolve_name(export.object_name))
        for mip in texture.mips:
            if mip.offset64 is not None:ranges.setdefault(texture.tfc_name,set()).add((mip.offset64,mip.disk_size))
    for name,blocks in ranges.items():
        with (cooked/(name+'.tfc')).open('w+b') as dst:
            returned=ctypes.c_uint32()
            if not kernel.DeviceIoControl(msvcrt.get_osfhandle(dst.fileno()),0x900C4,None,0,None,0,ctypes.byref(returned),None):raise ctypes.WinError(ctypes.get_last_error())
            dst.truncate((GAME/(name+'.tfc')).stat().st_size)
            for offset,size in blocks:dst.seek(offset);dst.write(original_read_range(GAME/(name+'.tfc'),offset,size))

for archive in (a for a in sys.argv[1:] if not a.startswith('--')):
    folder=STAGE/Path(archive).stem; cooked=folder/'CookedPCConsole';cooked.mkdir(parents=True,exist_ok=True)
    original=LEGACY/'body_grain_SF.upk.full-package'
    if not original.exists():original=LEGACY/'no-decal-body-original.upk'
    if not original.exists():original=GAME/'body_grain_SF.upk'
    shutil.copyfile(original,cooked/'body_grain_SF.upk')
    for name in ('skin_grain_mono_A_SF.upk','skin_autobds_00_SF.upk','Textures7.tfc','Textures2.tfc'):
        # Read shared cache files from the real install. The builder opens them
        # read-only; only copied UPKs/private generated files may be committed.
        if name.endswith('.upk'):shutil.copyfile(GAME/name,cooked/name)
    source_id,images=fields(archive,folder/'inputs')
    config=dict(action='apply_no_decal_slot',skinId=0,bodyId=4284,sourceSkinId=source_id,
      bodyPackage='body_grain_SF.upk',sourcePackage='skin_autobds_00_SF.upk' if source_id==11609 else 'skin_grain_mono_A_SF.upk',
      decalFields=images,cookedDir=str(cooked),backupDir=str(folder/'backup'),
      workDir=str(folder/'work'),keysPath=str(KEYS),texconvPath=str(TEXCONV),
      engineConfigPath=str(folder/'TAEngine.ini'))
    # Cache reads are redirected only in the test to avoid multi-GB replicas.
    r.read_file_range=lambda path,offset,size:original_read_range(GAME/path.name if path.suffix=='.tfc' and not path.exists() else path,offset,size)
    before=(cooked/'body_grain_SF.upk').read_bytes()
    _,body,*_=r.resolve_with_optional_keys(cooked/'body_grain_SF.upk',folder/'original',KEYS)
    output,generated,preload=slot.prepare(r,config)
    slot.verify_installed_policy(r,cooked/'body_grain_SF.upk',output,bool(source_id))
    with output.open('rb') as stream:
        assert r.upk.parse_file_summary(stream).package_flags & r.upk.PKG_COOKED,'Shipping package lost the cooked/encrypted loader flag'
    _,after,*_=r.resolve_with_optional_keys(output,folder/'verified',KEYS)
    asset=next(e for e in body.exports if body.export_class_name(e)=='ProductAsset_Body_TA')
    assert body.object_data(asset)==after.object_data(after.exports[asset.table_index]),'Inherited SkinParameters changed'
    for e in body.exports:
        if body.export_class_name(e) in ('Texture2D','Material','MaterialInstanceConstant'):
            assert body.object_data(e)==after.object_data(after.exports[e.table_index]),'Canonical texture/material changed'
    _,mesh,at,refs,skin=slot.mesh_slots(r,body)
    new_ref=struct.unpack_from('<i',after.object_data(after.exports[mesh.table_index]),at+skin*4)[0]
    assert new_ref!=refs[skin],'No Decal did not get a separate material'
    if source_id:
        assert not after.summary.package_flags & slot.REQUIRE_IMPORTS_ALREADY_LOADED,'Engine would skip loading the private material'
        assert after.summary.package_flags == body.summary.package_flags & ~slot.REQUIRE_IMPORTS_ALREADY_LOADED,'Unrelated package flags changed'
        assert preload is None,'Shader loading still depends on an unverified startup preload'
        assert new_ref<0 and 'RSND_' in after.resolve_object_path(new_ref)
        donor_path=next(p for p in generated if p.suffix=='.upk')
        _,original_shader,*_=r.resolve_with_optional_keys(cooked/config['sourcePackage'],folder/'donor-original',KEYS)
        _,private_shader,*_=r.resolve_with_optional_keys(donor_path,folder/'donor-private',KEYS)
        slot.verify_installed_policy(r,cooked/config['sourcePackage'],donor_path,False)
        assert donor_path.name==config['sourcePackage'],'An unregistered encrypted filename was deployed'
        assert private_shader.summary.package_flags == original_shader.summary.package_flags,'Shader carrier loading policy changed'
        shader_id=slot.resolve_shader_import(after,new_ref,private_shader,donor_path.stem)
        assert shader_id>len(original_shader.exports),'The normal owned material was replaced instead of cloned'
        assert after.resolve_object_path(new_ref)==donor_path.stem+'.'+private_shader.resolve_object_path(shader_id),'Private import omitted a cooked file or logical package outer'
        assert slot.resolve_shader_import(after,new_ref,private_shader,donor_path.stem)==shader_id,'UE3 import outer matching rejected the material'
        # Regression: a logical-root/MIC import without the physical file outer
        # looks valid by name, but VerifyImportInner searches the wrong outer.
        import dataclasses
        broken_imports=[dataclasses.replace(e) for e in after.imports]
        leaf=broken_imports[-new_ref-1]
        logical=broken_imports[-leaf.outer_index-1]
        file_import=broken_imports[-logical.outer_index-1]
        logical.outer_index=0
        broken=dataclasses.replace(after,imports=broken_imports)
        try:slot.resolve_shader_import(broken,new_ref,private_shader,broken.resolve_name(logical.object_name))
        except ValueError as error:assert 'outer/export' in str(error),str(error)
        else:raise AssertionError('Bare logical-package import incorrectly resolved a nested MIC')
        numbered_imports=[dataclasses.replace(e) for e in after.imports]
        numbered_leaf=numbered_imports[-new_ref-1]
        numbered_leaf.object_name=dataclasses.replace(numbered_leaf.object_name,instance_number=0)
        numbered=dataclasses.replace(after,imports=numbered_imports)
        try:slot.resolve_shader_import(numbered,new_ref,private_shader,donor_path.stem)
        except ValueError as error:assert 'suffix' in str(error),str(error)
        else:raise AssertionError('The unintended _0 runtime name suffix was accepted')
        for old,new in zip(original_shader.exports,private_shader.exports):
            assert original_shader.object_data(old)==private_shader.object_data(new),'An original carrier object changed'
        def private_texture(name):
            found=[e for e in private_shader.exports[len(original_shader.exports):] if private_shader.resolve_name(e.object_name)==name]
            assert len(found)==1,'Private artwork texture is ambiguous'
            return r.parse_texture(private_shader,'#'+str(found[0].table_index+1))
        if source_id==8913:
            artwork=private_texture('Fennec_Mono_a_Body_Paintable_Mat_BaseColor')
            first=artwork.mips[0];cache=next(p for p in generated if p.name==artwork.tfc_name+'.tfc')
            with cache.open('rb') as f:f.seek(first.offset64);pixels=r.decompress_rl_chunk_payload(f.read(first.disk_size))
            from PIL import Image
            with Image.open(next(iter(images.values()))) as image:
                rgba=image.convert('RGBA').tobytes()
                expected=bytearray(len(rgba));expected[0::4]=rgba[2::4];expected[1::4]=rgba[1::4];expected[2::4]=rgba[0::4];expected[3::4]=rgba[3::4]
            assert pixels==expected,'Shader mask channels or alpha changed'
        if source_id==11609:
            for key,name in [('1_diffuse_skin','T_AutoBDS_00_BG'),('trimsheet','AutoBDS_00_Logo')]:
                texture=private_texture(name)
                mip=texture.mips[0];cache=next(p for p in generated if p.name==texture.tfc_name+'.tfc')
                with cache.open('rb') as f:f.seek(mip.offset64);payload=r.decompress_rl_chunk_payload(f.read(mip.disk_size))
                expected=r.encode_texture_mip(Path(images[key]),mip.width,mip.height,texture.format_name,folder/'expected',TEXCONV)
                assert payload==expected,'Universal field mapped incorrectly: '+key
    else:
        assert new_ref>0 and after.resolve_name(after.exports[new_ref-1].object_name).startswith('RSND_')
        for export in after.exports:
            if after.resolve_name(export.object_name).startswith('RSND_'):
                assert export.object_name.instance_number==-1,'Stock material/texture clone got an unintended _0 suffix'
    # Commit/restore only inside the disposable fixture, including the preload.
    carrier_before=(cooked/config['sourcePackage']).read_bytes()
    with contextlib.redirect_stdout(io.StringIO()) as result:code=slot.apply(r,config)
    if not source_id:assert code==0,result.getvalue()
    if source_id:
        assert code!=0 and 'cannot safely load' in result.getvalue(),'Unverified shader installation was not blocked'
        assert (cooked/'body_grain_SF.upk').read_bytes()==before
        assert (cooked/config['sourcePackage']).read_bytes()==carrier_before
        assert not list(cooked.glob('RSND_*'))
        # Recreate the previously deployed record ONLY in this disposable
        # fixture, to test upgrade recovery without enabling shader Apply.
        backup=Path(config['backupDir']);backup.mkdir(parents=True,exist_ok=True)
        (backup/'no-decal-body-original.upk').write_bytes(before)
        (backup/'no-decal-shader-original.upk').write_bytes(carrier_before)
        shader_output=next(p for p in generated if p.name==config['sourcePackage'])
        other=[p for p in generated if p!=shader_output]
        record=dict(body='body_grain_SF.upk',originalHash=r.sha256_bytes(before),patchedHash=r.sha256_bytes(output.read_bytes()),
                    carrier=dict(name=shader_output.name,originalHash=r.sha256_bytes(carrier_before),patchedHash=r.sha256_bytes(shader_output.read_bytes())),
                    generated=[dict(name=p.name,sha256=r.sha256_bytes(p.read_bytes())) for p in other])
        (backup/slot.RECORD).write_text(json.dumps(record))
        for p in generated:shutil.copyfile(p,cooked/p.name)
        shutil.copyfile(output,cooked/'body_grain_SF.upk')
        carrier=cooked/config['sourcePackage'];patched_carrier=carrier.read_bytes()
        patched_body=(cooked/'body_grain_SF.upk').read_bytes()
        carrier.write_bytes(patched_carrier+b'foreign edit')
        try:slot.restore(r,config)
        except ValueError as error:assert 'carrier changed' in str(error),str(error)
        else:raise AssertionError('Restore overwrote a foreign shader edit')
        assert (cooked/'body_grain_SF.upk').read_bytes()==patched_body,'Restore changed the body before validating both packages'
        carrier.write_bytes(patched_carrier)
    with contextlib.redirect_stdout(io.StringIO()) as result:code=slot.restore(r,config)
    assert code==0,result.getvalue()
    assert (cooked/'body_grain_SF.upk').read_bytes()==before
    assert (cooked/config['sourcePackage']).read_bytes()==carrier_before,'Shader carrier was not restored exactly'
    assert not list(cooked.glob('RSND_*'))
    if preload:assert b'RSND_' not in Path(config['engineConfigPath']).read_bytes()
    if helper:
        _,shader,*_=r.resolve_with_optional_keys(cooked/config['sourcePackage'],folder/'frozen-source',KEYS)
        if source_id:sparse_caches(shader,cooked)
        job=folder/'frozen-job.json'
        def invoke(data,blocked=False):
            job.write_text(json.dumps(data),encoding='utf-8')
            completed=subprocess.run([str(helper),'--config',str(job)],capture_output=True,text=True)
            response=json.loads(completed.stdout)
            if blocked:
                assert completed.returncode!=0 and not response['success'],response
                assert 'cannot safely load' in response.get('message',''),response
            else:
                assert completed.returncode==0,completed.stdout+completed.stderr
                assert response['success'],response
            return response
        apply=dict(config,action='apply',archivePath=archive,manifestKey='',carBody='Fennec',sourceSkinId=source_id)
        invoke(apply,blocked=bool(source_id))
        with (cooked/'body_grain_SF.upk').open('rb') as stream:
            installed = r.upk.parse_file_summary(stream)
        with io.BytesIO(before) as stream:
            original_summary = r.upk.parse_file_summary(stream)
        expected = original_summary.package_flags
        assert installed.package_flags==expected,'Packaged helper lost the cooked bit or retained the preloaded-only flag'
        _,frozen,*_=r.resolve_with_optional_keys(cooked/'body_grain_SF.upk',folder/'frozen-check',KEYS)
        assert frozen.summary.package_flags==body.summary.package_flags,'Shipped helper changed the loader policy'
        assert body.object_data(asset)==frozen.object_data(frozen.exports[asset.table_index])
        for e in body.exports:
            if body.export_class_name(e) in ('Texture2D','Material','MaterialInstanceConstant'):
                assert body.object_data(e)==frozen.object_data(frozen.exports[e.table_index])
        invoke(dict(config,action='restore'))
        assert (cooked/'body_grain_SF.upk').read_bytes()==before
        assert (cooked/config['sourcePackage']).read_bytes()==carrier_before
        assert not list(cooked.glob('RSND_*'))
    print('PASS:',Path(archive).name,'shader safely blocked and prior two-package recovery verified' if source_id else 'SkinID0 stock diffuse apply/restore verified; canonical textures intact')
