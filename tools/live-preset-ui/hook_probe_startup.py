"""Start the read-only probe from an existing active UI callback.

The callback's original instructions remain byte-identical. A catch-all around
only the diagnostic call ensures a missing probe definition cannot break UI.
"""
from pathlib import Path
import struct
import sys
import zlib

ROOT=Path(__file__).resolve().parents[2]
sys.path[:0]=[str(ROOT/'tools/CarColorsRuntime'),str(ROOT/'tools/menu-ticker-runtime')]
import abclib
from build_probe_movie import plain,tags,append_probe


def pools(data):
    r=abclib.R(data);r.i=4
    for _ in range(2):
        count=r.u30()
        for _ in range(max(0,count-1)):r.u30()
    count=r.u30()
    for _ in range(max(0,count-1)):r.d64()
    string_count=r.i;count=r.u30();strings=['']+[r.strn() for _ in range(max(0,count-1))];strings_end=r.i
    ns_count=r.i;count=r.u30();namespaces=[(0,0)]+[(r.u8(),r.u30()) for _ in range(max(0,count-1))];ns_end=r.i
    count=r.u30()
    for _ in range(max(0,count-1)):
        length=r.u30()
        for _ in range(length):r.u30()
    mn_count=r.i;count=r.u30();mn_start=r.i
    for _ in range(max(0,count-1)):
        kind=r.u8()
        if kind in (7,13,9,14):r.u30();r.u30()
        elif kind in (15,16,27,28):r.u30()
        elif kind in (17,18):pass
        elif kind==29:
            r.u30();length=r.u30()
            for _ in range(length):r.u30()
        else:raise ValueError('Unsupported namespace reference.')
    return dict(strings=strings,sc=string_count,se=strings_end,namespaces=namespaces,nsc=ns_count,nse=ns_end,mnc=mn_count,mns=mn_start,mne=r.i,mn_length=count)


def hook_abc(original, production=False):
    info=abclib.locate(original,'','');p=pools(original)
    target=next(method for cls,traits in info['instances'] if cls=='ShellTaskBar' for name,kind,method in traits if name=='onCommunityMotDChanged' and kind==1)
    old_strings=p['strings'];extra=['rocketswap.preset','ReadOnlyProbe','start','RSUI: startup called','RSUI startup error: ']
    # Append references without renumbering any existing constant.
    string_ids=[len(old_strings)+i for i in range(len(extra))]
    new_ns=len(p['namespaces']);public_ns=next(i for i,(kind,name) in enumerate(p['namespaces']) if kind==22 and old_strings[name]=='')
    class_ref=p['mn_length'];method_ref=class_ref+1
    u=abclib.u30_bytes
    edits=[(p['mne'],p['mne'],b'\x07'+u(new_ns)+u(string_ids[1])+b'\x07'+u(public_ns)+u(string_ids[2])),
           (p['mnc'],p['mns'],u(p['mn_length']+2)),
           (p['nse'],p['nse'],b'\x16'+u(string_ids[0])),
           (p['nsc'],p['nsc']+len(u(len(p['namespaces']))),u(len(p['namespaces'])+1)),
           (p['se'],p['se'],b''.join(u(len(s.encode()))+s.encode() for s in extra)),
           (p['sc'],p['sc']+len(u(len(old_strings))),u(len(old_strings)+len(extra)))]
    data=bytearray(original)
    for start,end,value in sorted(edits,reverse=True):data[start:end]=value
    mapped=abclib.locate(bytes(data),'','');length_at,length,offset=mapped['bodies'][target];original_code=bytes(data[offset:offset+length])
    header=mapped['body_headers'][target];hr=abclib.R(bytes(data));hr.i=header;hr.u30();locals_at=hr.i;local_count=hr.u30();locals_end=hr.i
    status_local=local_count
    callback_ref=next(i for i,name in enumerate(mapped['multinames']) if name=='onCommunityMotDChanged')
    if sum(name=='onCommunityMotDChanged' for name in mapped['multinames'])!=1:raise ValueError('Ambiguous ticker callback reference.')
    # Supply the game's existing callback closure so asynchronous diagnostic
    # events can refresh the visible status without creating another widget.
    prefix=b'\x60'+u(class_ref)+b'\xd0\x66'+u(callback_ref)+b'\x46'+u(method_ref)+b'\x01\x70\x63'+u(status_local)
    # Replace only the diagnostic marker load, keeping instruction width and
    # all original relative branches intact.
    marker_load=status_load=b''
    updated_original=original_code
    if not production:
        marker_index=next(i for i,s in enumerate(old_strings) if s.startswith('RocketSwap UI PROBE:'))
        marker_load=b'\x2c'+u(marker_index);status_load=b'\x62'+u(status_local)
        if original_code.count(marker_load)!=1 or len(status_load)>len(marker_load):raise ValueError('Diagnostic marker load is ambiguous.')
        updated_original=original_code.replace(marker_load,status_load+b'\x02'*(len(marker_load)-len(status_load)))
    # Handler discards only the diagnostic exception and resumes the original
    # callback. Every original branch retains its relative displacement.
    handler_at=len(prefix)+length
    handler_start=b'\x2c'+u(string_ids[4])+b'\x2b\x70\xa0\x63'+u(status_local)
    handler=handler_start+b'\x10'+(len(prefix)-(handler_at+len(handler_start)+4)).to_bytes(3,'little',signed=True)
    code=prefix+updated_original+handler
    r=abclib.R(bytes(data));r.i=offset+length;ec_start=r.i;count=r.u30();exceptions=[]
    for _ in range(count):
        start,end,where,kind,name=(r.u30() for _ in range(5));exceptions.append((start+len(prefix),end+len(prefix),where+len(prefix),kind,name))
    ec_end=r.i;exceptions.append((0,len(prefix),handler_at,0,0))
    replacement=u(len(code))+code+u(len(exceptions))+b''.join(b''.join(u(v) for v in entry) for entry in exceptions)
    data[length_at:ec_end]=replacement
    data[locals_at:locals_end]=u(local_count+1)
    checked=abclib.locate(bytes(data),'','')
    if checked['end']!=len(data):raise ValueError('Hooked ABC structure mismatch.')
    for method,(_,old_length,old_offset) in info['bodies'].items():
        _,new_length,new_offset=checked['bodies'][method];before=original[old_offset:old_offset+old_length];after=data[new_offset:new_offset+new_length]
        if method==target:
            expected_original=before if production else before.replace(marker_load,status_load+b'\x02'*(len(marker_load)-len(status_load)))
            if bytes(after)!=prefix+expected_original+handler:raise ValueError('Original callback instructions changed.')
        elif bytes(after)!=before:raise ValueError('An unrelated UI method changed.')
    return bytes(data)


def hook_movie(original,probe,production=False):
    movie=plain(original)
    _,start,payload,end=next(t for t in tags(movie) if t[0]==82)
    abc_start=movie.index(0,payload+4,end)+1
    abc=hook_abc(movie[abc_start:end],production);tag_payload=movie[payload:abc_start]+abc
    patched=bytearray(movie[:start]+struct.pack('<HI',(82<<6)|63,len(tag_payload))+tag_payload+movie[end:])
    struct.pack_into('<I',patched,4,len(patched))
    # Register the probe definitions before the original UI script can call it.
    probe_info=abclib.locate(probe,'','')
    if probe_info['end']!=len(probe):raise ValueError('Invalid probe module.')
    first_abc=next(s for kind,s,_,_ in tags(bytes(patched)) if kind==82)
    module=struct.pack('<I',1)+b'RocketSwap_ReadOnlyPresetProbe\0'+probe
    insertion=struct.pack('<HI',(82<<6)|63,len(module))+module
    patched[first_abc:first_abc]=insertion;struct.pack_into('<I',patched,4,len(patched))
    compressed=min((zlib.compress(bytes(patched[8:]),level) for level in range(1,10)),key=len)
    if len(compressed)+8>len(original):raise ValueError('The hook exceeds reserved movie capacity.')
    result=b'CFX'+patched[3:8]+compressed+bytes(len(original)-8-len(compressed))
    if plain(result)!=bytes(patched):raise ValueError('Hook movie compression roundtrip failed.')
    return result


if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser();parser.add_argument('--movie',type=Path,required=True);parser.add_argument('--abc',type=Path,required=True);parser.add_argument('--output',type=Path,required=True);parser.add_argument('--production',action='store_true')
    args=parser.parse_args();args.output.write_bytes(hook_movie(args.movie.read_bytes(),args.abc.read_bytes(),args.production))
    print('Existing ticker callback starts the probe; its original instructions and every other UI method are preserved.')
