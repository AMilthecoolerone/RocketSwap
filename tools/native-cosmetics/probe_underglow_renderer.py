"""Isolate light creation and VM dispatch, with the stock garage movie intact."""
from pathlib import Path
import json
import struct
import tempfile
import native_avatar as avatar
import rl_upk_editor as editor
import underglow_package as ug
import probe_underglow_tab as tab

ROOT=Path(__file__).resolve().parents[2]


def build():
    if avatar.digest(tab.SOURCE)!=tab.STOCK_HASH:raise ValueError('Restore TAGame before staging the renderer probe')
    output=ROOT/'diagnostics/native-cosmetics/underglow-renderer-probe';output.mkdir(parents=True,exist_ok=True)
    provider=editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder=Path(folder);plain=folder/'original.upk'
        editor.unpack_package(str(tab.SOURCE),str(plain),provider)
        p=editor.parse_decrypted_package(plain)
        paths={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
        names={n.name:i for i,n in enumerate(p.names)}
        def fn(n):return struct.pack('<ii',names[n],0)
        changes=ug.build_changes(p)
        # Test one fixed cyan light, without an editor or negative color IDs.
        for index in [78584,78585]:
            raw=bytearray(changes[index]);end,fs,ok=editor._try_parse_property_stream(p,raw,8)
            if not ok:raise ValueError('Invalid light property stream')
            for f in fs:
                if f.name=='Brightness':struct.pack_into('<f',raw,f.value_offset,5.0 if index==78584 else 0.0)
                if f.name=='LightColor':raw[f.value_offset:f.value_offset+4]=bytes((255,200,0,255))
            # Component-relative translation is independent of FX override
            # behavior. A small downward offset tests the actual light origin.
            translation=next(f for f in fs if f.name=='Translation')
            struct.pack_into('<fff',raw,translation.value_offset,0,0,-12)
            if not any(f.name=='LightingChannels' for f in fs):raise ValueError('Missing explicit lighting channels')
            changes[index]=bytes(raw)
        for index,event in [(76288,'Active'),(24273,'Preview')]:
            raw=bytearray(changes[index]);_,fs,ok=editor._try_parse_property_stream(p,raw,4)
            array=next(f for f in fs if f.name=='Attachments');cursor=array.value_offset+4
            count=struct.unpack_from('<i',raw,array.value_offset)[0]
            for n in range(count):
                end,af,ok=editor._try_parse_property_stream(p,raw,cursor)
                if not ok:raise ValueError('Invalid diagnostic attachment')
                fields={f.name:f for f in af}
                component=struct.unpack_from('<i',raw,fields['Component'].value_offset)[0]
                if component in [78584,78585]:
                    a=fields['AttachAny'];struct.pack_into('<i',raw,a.value_offset+4,paths['FXActorEvents.'+event])
                    a=fields['OverrideAttachLocationOffset'];struct.pack_into('<fff',raw,a.value_offset,0,0,0)
                    for name in ['bExistingAttachment','bExistingComponent','bCreateDuplicates']:
                        if fields[name].bool_value:raise ValueError('New light still reuses an existing attachment')
                cursor=end
            changes[index]=bytes(raw)
        def log(text):
            return ug.native(0xe7,ug.bytes_code(b'\x1f'+text.encode('ascii')+b'\0'),
                             ug.bytes_code(b'\x48'),ug.bytes_code(b'\x48'))
        def replace_code(index,code):
            raw=p.object_data(p.exports[index-1]);size=struct.unpack_from('<I',raw,44)[0]
            out=bytearray(raw[:48]+code.data+raw[48+size:]);struct.pack_into('<II',out,40,code.memory,len(code.data))
            changes[index]=bytes(out)
        # A bounded no-op tests whether UI calls execute modified script or a
        # native generated dispatcher. No preview-color assignment is present.
        replace_code(33667,log('RSUG: preview color VM diagnostic')+ug.bytes_code(b'\x04\x0b\x4c'))
        raw=changes[18134];memory,size=struct.unpack_from('<II',raw,40);code=raw[48:48+size]
        marker=log('RSUG: garage root FX diagnostic')
        # The function's only jump targets its final return. Preserve the
        # target address so both paths also run the diagnostic marker.
        patched=ug.Code(code[:-3],memory-3)+marker+ug.bytes_code(b'\x04\x0b\x4c')
        out=bytearray(raw[:48]+patched.data+raw[48+size:]);struct.pack_into('<II',out,40,patched.memory,len(patched.data))
        changes[18134]=bytes(out)
        data=bytearray(p.file_bytes)
        for i,b in changes.items():
            item=p.exports[i-1];item.serial_offset=len(data);item.serial_size=len(b);data+=b
        table=b''.join(editor.serialize_export_entry(x,p.summary) for x in p.exports)
        data[p.summary.export_offset:p.summary.depends_offset]=table
        target=output/'TAGame.upk';avatar.write_package(tab.SOURCE,target,data,provider)
        check=folder/'check.upk';editor.unpack_package(str(target),str(check),provider)
        if check.read_bytes()!=bytes(data):raise ValueError('Renderer probe failed its complete roundtrip')
        report=dict(status='renderer-and-dispatch-diagnostic',installed=False,
            files={'TAGame.upk':dict(original=tab.STOCK_HASH,applied=avatar.digest(target))},
            fixedColor='cyan',garageMovie='unchanged',newAttachmentReuseFlags=False,
            unverified=['visible ground light','component origin','VM diagnostic log'])
        (output/'verification.json').write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2))


if __name__=='__main__':build()
