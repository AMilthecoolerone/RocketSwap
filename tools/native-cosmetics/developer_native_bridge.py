"""Native async HTTP through reserved shell calls, without accessing the clipboard.

Normal CopyToClipboard/PasteFromClipboard bodies remain exact. Reserved control
calls return before those bodies; no Windows clipboard format is read or written.
A separate singleton of a script-only request holder retains our WebRequest in
its existing correctly typed field. Its original Init/Send methods are never
called. No native class layout is changed.
"""
import hashlib
import struct
from dataclasses import replace
import rl_upk_editor as editor
from developer_bridge import PORT as BRIDGE_PORT
from underglow_package import Code,Script,bytes_code,ref,integer,call,native,context,value

SEND='RocketSwap.DeveloperTitles.v2:send:'
POLL='RocketSwap.DeveloperTitles.v2:poll'
ABI='RocketSwap.DeveloperTitles.v2'
HASHES={
    'GFxShell_X.CopyToClipboard':{
        '363d7104154cf66779ece1e7a739908d79ff02b1323c3ad4a9613184ecf46b72',
        '5ec10e84fe74016518c52efae934015fadc2e41b8176d057e015a7dbda26d750',
        '0f23d435bdd175649b03a1fbc6158fe7ddd309126c2c3d5e8df0149638f4d19a',
    },
    'GFxShell_X.PasteFromClipboard':{
        '4fa5dabe7633ce29817800010e8a140b20b369e9c879c95da8a7d3298ee176c5',
        '51ff1c8d12abd89b33ee4051ebf7adc33367b6ebcfdb9efbbddf7f170f56cdfd',
        'a1eeffcf13b0851be03582ea7985059d46f905cf5ecc4c2be763cd2d719f961d',
    },
}


def require_scalar(p,index,kind):
    item=p.exports[index-1]
    raw=p.object_data(item)
    if p.export_class_name(item)!=kind or len(raw)<20 or struct.unpack_from('<i',raw,16)[0]!=1:
        raise ValueError('Developer bridge storage must be a scalar '+kind+': '+p.resolve_object_path(index))


def changes(p):
    paths={p.resolve_object_path(i):i for i,e in enumerate(p.exports,1) if e.serial_size}
    imports={p.resolve_object_path(-i):-i for i in range(1,len(p.imports)+1)}
    def symbol(name):
        result=paths.get(name,imports.get(name))
        if result is None:raise ValueError('Missing native developer bridge symbol: '+name)
        return result
    def text(s):return bytes_code(b'\x1f'+s.encode('ascii')+b'\0')
    cls=symbol('ClanforgeReservation_X')
    # Stock client bytecode never obtains this script-only holder as a singleton.
    # Do not use a compiler closure: its "within WebCache_X" restriction makes
    # it unsuitable for constructing under the global singleton owner.
    lookup=b'\x1c'+struct.pack('<i',symbol('Core.Object.GetSingleton'))+b'\x20'+struct.pack('<i',cls)
    if lookup in p.file_bytes:raise ValueError('The private developer request holder is already used.')
    holder=p.exports[cls-1]
    if p.resolve_object_path(holder.super_index)!='Core.Object':raise ValueError('Unsupported developer request holder.')
    create_lookup=b'\x1c'+struct.pack('<i',symbol('Core.ObjectProvider.GetOrCreate'))+b'\x20'+struct.pack('<i',cls)
    if create_lookup in p.file_bytes:raise ValueError('The developer request holder is already created by stock code.')
    owner=(ref(0x2e,cls)+value(context(call(symbol('Core.Object.GetObjectProvider')),
        call(symbol('Core.ObjectProvider.GetOrCreate'),ref(0x20,cls)),symbol('Core.ObjectProvider.GetOrCreate.ReturnValue'))))
    request_field=symbol('ClanforgeReservation_X.PendingRequest')
    # ReserveURLs is string[3], not a scalar string. A whole-property Let can
    # copy all three elements from a single-string temporary and corrupt memory.
    # Use only this otherwise-unused holder's verified scalar integer instead.
    marker_field=symbol('ClanforgeReservation_X.SendFailures')
    require_scalar(p,request_field,'ObjectProperty')
    require_scalar(p,marker_field,'IntProperty')
    request=context(owner,ref(1,request_field),request_field)
    marker=value(context(owner,ref(1,marker_field),marker_field))
    def set_marker(n):return bytes_code(b'\x0f')+marker+integer(n)
    def on_request(name,result=0,*args):return value(context(request,call(symbol(name),*args),result))
    create_body=call(symbol('WebRequest_X.Create'))
    create=(bytes_code(b'\x5e\x12\x00')+ref(0x20,symbol('WebRequest_X'))+
        Code(struct.pack('<HiB',create_body.memory,symbol('WebRequest_X.Create.ReturnValue'),0),11)+create_body)
    argument=ref(0x2b,symbol('GFxShell_X.CopyToClipboard.ClipboardText'))
    send=Script()
    send.unless(native(0xcc,native(0x80,argument,integer(len(SEND))),text(SEND)),'poll')
    send.unless(native(0xce,request,bytes_code(b'\x2a')),'create')
    send.add(on_request('WebRequest_X.Cancel'));send.mark('create')
    send.add(bytes_code(b'\x0f')+value(request)+create)
    send.add(on_request('WebRequest_X.SetVerb',0,text('GET')))
    send.add(on_request('WebRequest_X.SetHeader',0,text('X-RSDeveloper-Account'),argument))
    send.add(on_request('WebRequest_X.Send',0,text('http://127.0.0.1:'+str(BRIDGE_PORT)+'/rs-developers-v1')))
    send.add(bytes_code(b'\x04\x0b'))
    send.mark('poll');send.unless(native(0xcc,argument,text(POLL)),'stock')
    send.add(set_marker(1));send.add(bytes_code(b'\x04\x0b'));send.mark('stock')
    receive=Script();receive.unless(native(0x9a,marker,integer(1)),'stock')
    receive.add(set_marker(0))
    receive.unless(native(0xce,request,bytes_code(b'\x2a')),'empty')
    receive.unless(on_request('WebRequest_X.IsSuccess',symbol('WebRequest_X.IsSuccess.ReturnValue')),'empty')
    receive.add(bytes_code(b'\x04')+on_request('WebRequest_X.GetResponseString',symbol('WebRequest_X.GetResponseString.ReturnValue')))
    receive.mark('empty');receive.add(bytes_code(b'\x04')+text(''));receive.mark('stock')
    edits={}
    for name,addition in [('GFxShell_X.CopyToClipboard',send.finish()),('GFxShell_X.PasteFromClipboard',receive.finish())]:
        index=symbol(name);raw=p.object_data(p.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
        if hashlib.sha256(raw).hexdigest() not in HASHES[name]:raise ValueError('Unsupported native shell bridge: '+name)
        old=raw[48:48+size]
        if not old.endswith(b'\x4c'):raise ValueError('Unsupported shell bridge function.')
        data=bytearray(raw[:48]+addition.data+old+raw[48+size:])
        struct.pack_into('<II',data,40,memory+addition.memory,size+len(addition.data));edits[index]=bytes(data)
    # A separate, read-only ABI probe prevents reserved shell calls from ever
    # reaching a stock clipboard implementation when the game bridge is absent.
    probe,result=11899,13564
    ranges=[(e.serial_offset,e.serial_offset+e.serial_size) for e in p.exports if e.serial_size]
    starts={a for a,b in ranges}
    for index in [probe,result]:
        e=p.exports[index-1]
        if not(e.class_index==e.super_index==e.outer_index==e.archetype_index==e.serial_size==e.serial_offset==e.object_flags==0 and not e.net_objects and p.resolve_name(e.object_name)=='None'):
            raise ValueError('The developer bridge probe record is occupied.')
        pos=0;pattern=struct.pack('<i',index)
        while True:
            pos=p.file_bytes.find(pattern,pos)
            if pos<0:break
            if pos<p.summary.total_header_size or (pos not in starts and any(a<=pos<b for a,b in ranges)):
                raise ValueError('The developer bridge probe record is referenced.')
            pos+=1
    source=symbol('GFxShell_X.PasteFromClipboard');returned=symbol('GFxShell_X.PasteFromClipboard.ReturnValue')
    shell=symbol('GFxShell_X');names={n.name:i for i,n in enumerate(p.names)}
    p.exports[probe-1]=replace(p.exports[source-1],table_index=probe-1,object_name=editor.FNameRef(names['GetResponseString'],0),export_flags=0)
    p.exports[result-1]=replace(p.exports[returned-1],table_index=result-1,outer_index=probe,export_flags=0)
    raw=bytearray(p.object_data(p.exports[returned-1]));struct.pack_into('<i',raw,0,-1);struct.pack_into('<i',raw,12,0);edits[result]=bytes(raw)
    root=bytearray(p.object_data(p.exports[shell-1]));head=struct.unpack_from('<i',root,16)[0]
    raw=p.object_data(p.exports[source-1]);old_size=struct.unpack_from('<I',raw,44)[0]
    probe_code=Script();probe_code.unless(native(0xce,owner,bytes_code(b'\x2a')),'missing')
    probe_code.add(bytes_code(b'\x04')+text(ABI));probe_code.mark('missing')
    probe_code.add(bytes_code(b'\x04')+text(ABI+':unavailable')+bytes_code(b'\x4c'));code=probe_code.finish()
    fn=bytearray(raw[:48]+code.data+raw[48+old_size:]);struct.pack_into('<i',fn,0,-1);struct.pack_into('<i',fn,12,head);struct.pack_into('<i',fn,24,result)
    struct.pack_into('<II',fn,40,code.memory,len(code.data));fn[-8:]=struct.pack('<ii',names['GetResponseString'],0);edits[probe]=bytes(fn)
    struct.pack_into('<i',root,16,probe);count=struct.unpack_from('<i',root,50)[0]
    if count<1 or count>1000:raise ValueError('Unsupported shell function table.')
    at=54+count*12;root[at:at]=struct.pack('<iii',names['GetResponseString'],0,probe)
    struct.pack_into('<i',root,50,count+1);edits[shell]=bytes(root)
    return edits
