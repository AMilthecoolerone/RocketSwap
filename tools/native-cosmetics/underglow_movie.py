"""Attach the native team editor after the stock garage updates its slot."""
from pathlib import Path
import struct
import zlib
from avatar_movie import ROOT,plain,tags,tag
import abclib
from hook_probe_startup import pools


def hook(original):
    info=abclib.locate(original,'','')
    methods=[method for cls,traits in info['instances'] if cls=='GarageMenu'
             for name,kind,method in traits if name=='handleGarageSlotChanged' and kind==1]
    if not methods:return None
    if len(methods)!=1:raise ValueError('Ambiguous garage callback')
    target=methods[0];p=pools(original);u=abclib.u30_bytes
    extra=['rocketswap.underglow','NativeUnderGlowStock','sync','paintAdded','paintRemoved','paintConfig','decorateSlot']
    ids=[len(p['strings'])+i for i in range(len(extra))]
    ns=len(p['namespaces']);public=next(i for i,(k,n) in enumerate(p['namespaces']) if k==22 and p['strings'][n]=='')
    clsref=p['mn_length'];refs={name:p['mn_length']+i+1 for i,name in enumerate(extra[2:])}
    edits=[(p['mne'],p['mne'],b'\x07'+u(ns)+u(ids[1])+b''.join(b'\x07'+u(public)+u(i) for i in ids[2:])),
           (p['mnc'],p['mns'],u(p['mn_length']+len(extra)-1)),(p['nse'],p['nse'],b'\x16'+u(ids[0])),
           (p['nsc'],p['nsc']+len(u(len(p['namespaces']))),u(ns+1)),
           (p['se'],p['se'],b''.join(u(len(s))+s.encode() for s in extra)),
           (p['sc'],p['sc']+len(u(len(p['strings']))),u(len(p['strings'])+len(extra)))]
    data=bytearray(original)
    for a,b,v in sorted(edits,reverse=True):data[a:b]=v
    mapped=abclib.locate(data,'','')
    def symbol(name):
        found=[i for i,v in enumerate(mapped['multinames']) if v==name]
        if len(found)!=1:raise ValueError('Ambiguous garage field '+name)
        return found[0]
    reader=abclib.R(data);reader.i=mapped['body_headers'][target];reader.u30();local_at=reader.i
    local_count=reader.u30();local_end=reader.i
    suffix=b'\x60'+u(clsref)+b'\xd0'
    for name in ['m_slotName','slotViewContainer','filterView','productDetailsMovie']:
        suffix+=b'\xd0\x66'+u(symbol(name))
    set_focus=b'\xd0\x62'+u(local_count)+b'\x61'+u(symbol('currentFocus'))
    suffix+=(b'\x46'+u(refs['sync'])+b'\x05\x63'+u(local_count)+b'\x62'+u(local_count)
             +b'\x12'+len(set_focus).to_bytes(3,'little')+set_focus+b'\x47')
    bodies={target:('tail',suffix)}
    for cls,traits in mapped['instances']:
        if cls=='ProductSlotButton':
            for name,kind,method in traits:
                if name=='setData' and kind==1:
                    bodies[method]=('tail',b'\x60'+u(clsref)+b'\xd0\x4f'+u(refs['decorateSlot'])+b'\x01\x47')
        if cls!='PaintListView':continue
        for name,kind,method in traits:
            if kind!=1:continue
            if name in ('handleAddedToStage','handleRemovedFromStage'):
                refname='paintAdded' if name=='handleAddedToStage' else 'paintRemoved'
                guard=b'\x60'+u(clsref)+b'\xd0\x46'+u(refs[refname])+b'\x01\x12\x01\x00\x00\x47'
                bodies[method]=('after-super',guard)
            elif name=='configUI':
                bodies[method]=('tail',b'\x60'+u(clsref)+b'\xd0\x4f'+u(refs['paintConfig'])+b'\x01\x47')
    if len(bodies)!=5:raise ValueError('Expected native paint lifecycle and slot icon methods')
    edits=[];expected_bodies={}
    for method,(mode,insertion) in bodies.items():
        length_at,length,offset=mapped['bodies'][method];old=bytes(data[offset:offset+length])
        if old[-1:]!=b'\x47':raise ValueError('Unsupported native view return')
        reader=abclib.R(data);reader.i=offset+length
        if reader.u30()!=0:raise ValueError('Native view has exception handlers')
        if mode=='tail':new=old[:-1]+insertion
        else:
            if not old.startswith(b'\xd0\x30\xd0\xd1\x4e'):raise ValueError('Unsupported native paint superclass callback')
            reader=abclib.R(old);reader.i=5;reader.u30()
            if reader.u30()!=1:raise ValueError('Unexpected native paint superclass arguments')
            at=reader.i;new=old[:at]+insertion+old[at:]
        expected_bodies[method]=new
        edits.append((length_at,offset+length,u(len(new))+new))
        header=mapped['body_headers'][method];reader=abclib.R(data);reader.i=header;stack=reader.u30()
        edits.append((header,reader.i,u(max(stack,7 if method==target else 3))))
    edits.append((local_at,local_end,u(local_count+1)))
    for a,b,v in sorted(edits,reverse=True):data[a:b]=v
    checked=abclib.locate(data,'','')
    if checked['end']!=len(data):raise ValueError('Garage ABC structure verification failed')
    for method,(_,size,at) in info['bodies'].items():
        _,new_size,new_at=checked['bodies'][method]
        before=original[at:at+size];expected=expected_bodies.get(method,before)
        if bytes(data[new_at:new_at+new_size])!=expected:raise ValueError('Unrelated garage instructions changed')
    return bytes(data)


def patch_movie(original,module):
    movie=plain(original);edits=[]
    for kind,start,payload,end in tags(movie):
        if kind!=82:continue
        at=movie.index(0,payload+4,end)+1;abc=hook(movie[at:end])
        if abc is not None:edits.append((start,end,tag(82,movie[payload:at]+abc)))
    if len(edits)!=1:raise ValueError('Expected one native garage class')
    first=next(s for k,s,_,_ in tags(movie) if k==82)
    edits.append((first,first,tag(82,struct.pack('<I',1)+b'RocketSwap_Underglow\0'+module)))
    result=bytearray(movie)
    for a,b,v in sorted(edits,key=lambda v:(v[0],v[1]),reverse=True):result[a:b]=v
    struct.pack_into('<I',result,4,len(result))
    compressed=min((zlib.compress(result[8:],i) for i in range(1,10)),key=len)
    if len(compressed)+8>len(original):raise ValueError('Garage editor exceeds its movie allocation')
    output=b'CFX'+result[3:8]+compressed+bytes(len(original)-8-len(compressed))
    if plain(output)!=bytes(result):raise ValueError('Garage movie roundtrip failed')
    return output
