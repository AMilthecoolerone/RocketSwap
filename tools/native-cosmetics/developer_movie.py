"""Identity-specific scoreboard presentation; every unrelated method stays exact."""
import hashlib
import struct
import zlib
from avatar_movie import plain,tags,tag
from hook_probe_startup import pools
import abclib


def hook(original,namespace):
    info=abclib.locate(original,'','')
    targets={}
    for cls,traits in info['instances']:
        for name,kind,method in traits:
            if kind==1 and (cls,name) in [('PlayerAvatar','updateAvatar'),('ScoreboardRenderer','setPlayerTitle')]:
                if cls in targets:raise ValueError('Ambiguous developer UI callback')
                targets[cls]=method
    if not targets:return None
    p=pools(original);u=abclib.u30_bytes
    extra=[namespace,'DeveloperTitle','start','attach']
    ids=[len(p['strings'])+i for i in range(len(extra))]
    ns=len(p['namespaces']);public=next(i for i,(k,n) in enumerate(p['namespaces']) if k==22 and p['strings'][n]=='')
    clsref=p['mn_length'];startref=clsref+1;attachref=clsref+2
    edits=[(p['mne'],p['mne'],b'\x07'+u(ns)+u(ids[1])+b'\x07'+u(public)+u(ids[2])+b'\x07'+u(public)+u(ids[3])),
        (p['mnc'],p['mns'],u(p['mn_length']+3)),(p['nse'],p['nse'],b'\x16'+u(ids[0])),
        (p['nsc'],p['nsc']+len(u(ns)),u(ns+1)),(p['se'],p['se'],b''.join(u(len(s))+s.encode() for s in extra)),
        (p['sc'],p['sc']+len(u(len(p['strings']))),u(len(p['strings'])+4))]
    data=bytearray(original)
    for a,b,v in sorted(edits,reverse=True):data[a:b]=v
    mapped=abclib.locate(data,'','');pool=pools(data)
    reader=abclib.R(data);reader.i=pool['mns'];qualified={}
    for i in range(1,pool['mn_length']):
        k=reader.u8()
        if k in (7,13):
            nsid=reader.u30();reader.u30();qualified[i]=pool['strings'][pool['namespaces'][nsid][1]]
        elif k in (9,14):reader.u30();reader.u30()
        elif k in (15,16,27,28):reader.u30()
        elif k==29:
            reader.u30()
            for _ in range(reader.u30()):reader.u30()
        elif k not in (17,18):raise ValueError('Unsupported UI reference')
    def symbol(name,package=None):
        found=[i for i,n in enumerate(mapped['multinames']) if n==name and (package is None or qualified.get(i)==package)]
        if len(found)!=1:raise ValueError('Ambiguous developer UI symbol '+str((name,package)))
        return found[0]
    changes=[];expected={}
    for cls,method in targets.items():
        if cls=='PlayerAvatar':
            suffix=b'\x60'+u(clsref)+b'\x60'+u(symbol('LocalPlayer','tagame.api'))+b'\x66'+u(symbol('PlayerID',''))+b'\x4f'+u(startref)+b'\x01\x47'
        else:
            # Private m_playerData is read inside its own class; the adapter gets only
            # the public ID and an explicit privacy/bot guard, never a display name.
            source=b'\xd0\x66'+u(symbol('m_playerData',''))
            title=b'\xd0\x66'+u(symbol('xpRankTextField'))
            _,stock_length,stock_at=mapped['bodies'][method]
            stock=bytes(data[stock_at:stock_at+stock_length])
            if source not in stock or title not in stock:
                raise ValueError('Unsupported scoreboard title/data members')
            suffix=b'\x60'+u(clsref)+title+source+b'\x66'+u(symbol('Id',''))
            # Anonymized identities are never exposed by a developer badge.
            suffix+=source+b'\x66'+u(symbol('IsAnonymized',''))+b'\x4f'+u(attachref)+b'\x03\x47'
            suffix=source+b'\x12'+(len(suffix)-1).to_bytes(3,'little')+suffix
        la,length,at=mapped['bodies'][method];old=bytes(data[at:at+length])
        if not old.endswith(b'\x47'):raise ValueError('Unsupported developer UI return')
        reader=abclib.R(data);reader.i=at+length
        if reader.u30()!=0:raise ValueError('Unsupported developer UI exceptions')
        new=old[:-1]+suffix;expected[method]=new
        changes.append((la,at+length,u(len(new))+new))
        header=mapped['body_headers'][method];reader.i=header;stack=reader.u30()
        changes.append((header,reader.i,u(max(stack,6))))
    for a,b,v in sorted(changes,reverse=True):data[a:b]=v
    verified=abclib.locate(data,'','')
    if verified['end']!=len(data):raise ValueError('Developer UI structure mismatch')
    for method,(_,length,at) in info['bodies'].items():
        _,length2,at2=verified['bodies'][method]
        if bytes(data[at2:at2+length2])!=expected.get(method,original[at:at+length]):raise ValueError('Unrelated UI method changed')
    return bytes(data)


def patch_movie(original,module):
    movie=plain(original);namespace='rocketswap.developer.m'+hashlib.sha256(original).hexdigest()[:12]
    changes=[]
    for kind,start,payload,end in tags(movie):
        if kind!=82:continue
        at=movie.index(0,payload+4,end)+1;patched=hook(movie[at:end],namespace)
        if patched is not None:changes.append((start,end,tag(82,movie[payload:at]+patched)))
    if not changes:return None
    needle=abclib.u30_bytes(len('rocketswap.developer'))+b'rocketswap.developer'
    if module.count(needle)!=1:raise ValueError('Ambiguous developer module namespace')
    module=module.replace(needle,abclib.u30_bytes(len(namespace))+namespace.encode())
    if abclib.locate(module,'','')['end']!=len(module):raise ValueError('Invalid developer ABC module')
    first=next(s for k,s,_,_ in tags(movie) if k==82)
    changes.append((first,first,tag(82,struct.pack('<I',1)+b'RocketSwap_DeveloperTitle\0'+module)))
    result=bytearray(movie)
    for a,b,v in sorted(changes,key=lambda v:(v[0],v[1]),reverse=True):result[a:b]=v
    struct.pack_into('<I',result,4,len(result))
    compressed=min((zlib.compress(result[8:],i) for i in range(1,10)),key=len)
    if len(compressed)+8>len(original):raise ValueError('Developer title exceeds movie allocation')
    output=b'CFX'+result[3:8]+compressed+bytes(len(original)-len(compressed)-8)
    if plain(output)!=bytes(result):raise ValueError('Developer UI compression verification failed')
    return output
