"""Independent encrypted layout checks and a hash-valid unsupported fixture."""
import struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'CarColorsRuntime'))
import rl_upk_editor as e
provider = e.DecryptionProvider(sys.argv[3])
def read(path):
    raw=path.read_bytes()
    with path.open('rb') as stream:
        summary=e.parse_file_summary(stream); meta=e.parse_file_compression_metadata(stream)
    size=(summary.total_header_size-meta.garbage_size-summary.name_offset+15)&~15
    encrypted=raw[summary.name_offset:summary.name_offset+size]
    key=next(k for k in provider.decryption_keys if e.verify_decryptor(summary,meta,k,encrypted))
    plain=e.DecryptionProvider.decrypt_ecb(key,encrypted)
    chunks,width=e.parse_rl_compressed_chunks(plain,meta.compressed_chunks_offset,
        package_size=len(raw),expected_uncompressed_offset=summary.depends_offset,return_entry_size=True)
    def blocks(chunk):
        data=raw[chunk.compressed_offset:chunk.compressed_offset+chunk.compressed_size]
        tag,size,compressed,logical=struct.unpack_from('<4I',data)
        count=(logical+size-1)//size; at=16+count*8; out=[]
        for i in range(count):
            disk,expanded=struct.unpack_from('<2I',data,16+i*8)
            out.append((expanded,data[at:at+disk]));at+=disk
        assert at==len(data)
        return size,out
    return raw,summary,meta,key,plain,chunks,width,blocks
original=read(Path(sys.argv[1])); patched=read(Path(sys.argv[2]))
a,sa,ma,ka,ha,ca,wa,ba=original
b,sb,mb,kb,hb,cb,wb,bb=patched
assert wa==wb and ka==kb and ma==mb
assert a[:sa.name_offset]==b[:sb.name_offset]
assert a[sa.name_offset+len(ha):sa.total_header_size]==b[sb.name_offset+len(hb):sb.total_header_size]
assert len(ca)==len(cb)
for i,(old,new) in enumerate(zip(ca,cb)):
    assert old.uncompressed_offset==new.uncompressed_offset
    assert old.compressed_offset==new.compressed_offset
    old_size,old_blocks=ba(old);new_size,new_blocks=bb(new)
    assert old_size==new_size
    if i < len(ca)-1:
        assert old==new
        assert a[old.compressed_offset:old.compressed_offset+old.compressed_size]==b[new.compressed_offset:new.compressed_offset+new.compressed_size]
    else:
        complete=old.uncompressed_size//old_size
        assert old_blocks[:complete]==new_blocks[:complete]
print('PASS: encrypted chunk width, metadata, key, header gap, all complete original compressed blocks and existing chunk offsets preserved.')
# Change only the declared size of the existing title setter. Payloads still
# decompress correctly; the helper must reject this unsupported script layout.
package=e.parse_decrypted_package(Path(sys.argv[4]))
index=next(i for i in range(len(package.exports)) if package.resolve_object_path(i+1)=='GFxData_PRI_TA.SetPlayerTitle')
entry=e.get_export_entry_offsets(package)[index]-sa.name_offset
header=bytearray(ha);struct.pack_into('<i',header,entry+32,package.exports[index].serial_size+1)
fault=bytearray(a);fault[sa.name_offset:sa.name_offset+len(header)]=e.DecryptionProvider.encrypt_ecb(ka,bytes(header))
Path(sys.argv[5]).write_bytes(fault)
print('Created structurally valid unsupported scoreboard layout for refusal testing.')
