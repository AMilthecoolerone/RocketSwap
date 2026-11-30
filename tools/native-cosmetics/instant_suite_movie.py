"""Start the controller from callbacks exercised by Rocket League's live UI.

Imported GFx movies do not reliably execute an extra eager script initializer.
Register a lazy module and invoke it from the same avatar/scoreboard lifecycle
used by the existing native title UI, plus the persistent shell task bar.
"""
import struct
import zlib
import abclib
from hook_probe_startup import pools
from avatar_movie import plain,tags,tag
from instant_suite import wire

CALLBACKS={('PlayerAvatar','updateAvatar'),('ScoreboardRenderer','setPlayerTitle'),
           ('ShellTaskBar','handleAddedToStage')}


def hook(original,config):
    info=abclib.locate(original,'','')
    targets=[m for cls,traits in info['instances'] for name,kind,m in traits
             if kind==1 and (cls,name) in CALLBACKS]
    if not targets:return None
    if len(set(targets))!=len(targets) or 'rocketswap.instant' in info['strings']:
        raise ValueError('Ambiguous or already installed Instant Suite callback')
    p=pools(original);u=abclib.u30_bytes
    strings=['rocketswap.instant','InstantSuite','start',wire(config)]
    ids=[len(p['strings'])+i for i in range(len(strings))]
    namespace=len(p['namespaces'])
    public=next(i for i,(kind,n) in enumerate(p['namespaces']) if kind==22 and p['strings'][n]=='')
    clsref=p['mn_length'];startref=clsref+1
    edits=[(p['mne'],p['mne'],b'\x07'+u(namespace)+u(ids[1])+b'\x07'+u(public)+u(ids[2])),
           (p['mnc'],p['mns'],u(p['mn_length']+2)),
           (p['nse'],p['nse'],b'\x16'+u(ids[0])),(p['nsc'],p['nsc']+len(u(namespace)),u(namespace+1)),
           (p['se'],p['se'],b''.join(u(len(s.encode('utf-8')))+s.encode('utf-8') for s in strings)),
           (p['sc'],p['sc']+len(u(len(p['strings']))),u(len(p['strings'])+4))]
    data=bytearray(original)
    for a,b,v in sorted(edits,reverse=True):data[a:b]=v
    mapped=abclib.locate(data,'','');changes=[];expected={}
    for method in targets:
        length_at,length,at=mapped['bodies'][method]
        old=bytes(data[at:at+length])
        if not old.endswith(b'\x47'):raise ValueError('Unsupported Instant Suite callback return')
        # Only the appended call is caught; stock callbacks and relative branch
        # offsets stay intact. An unavailable helper cannot break the game UI.
        call=b'\x60'+u(clsref)+b'\x2c'+u(ids[3])+b'\x4f'+u(startref)+b'\x01\x47'
        new=old[:-1]+call+b'\x29\x47';expected[method]=new
        reader=abclib.R(data);reader.i=at+length;ec=reader.u30()
        if ec:raise ValueError('Unsupported Instant Suite callback exception layout')
        entries=[tuple(reader.u30() for _ in range(5)) for _ in range(ec)]
        entries.append((length-1,length-1+len(call)-1,length-1+len(call),0,0))
        changes.append((length_at,reader.i,u(len(new))+new+u(len(entries))+
                        b''.join(b''.join(u(v) for v in entry) for entry in entries)))
        reader.i=mapped['body_headers'][method];stack=reader.u30()
        changes.append((mapped['body_headers'][method],reader.i,u(max(stack,2))))
    for a,b,v in sorted(changes,reverse=True):data[a:b]=v
    checked=abclib.locate(data,'','')
    if checked['end']!=len(data):raise ValueError('Instant Suite ABC structure failed verification')
    for m,(_,n,at) in info['bodies'].items():
        _,new_n,new_at=checked['bodies'][m]
        if bytes(data[new_at:new_at+new_n])!=expected.get(m,original[at:at+n]):
            raise ValueError('Unrelated game UI method changed')
    return bytes(data)


def patch_movie(original,module,config):
    movie=plain(original);changes=[]
    for kind,start,a,b in tags(movie):
        if kind!=82:continue
        abc_at=movie.index(0,a+4,b)+1
        changed=hook(movie[abc_at:b],config)
        if changed is not None:changes.append((start,b,tag(82,movie[a:abc_at]+changed)))
    if not changes:return None
    if abclib.locate(module,'','')['end']!=len(module):raise ValueError('Invalid Instant Suite module')
    first=next(start for kind,start,_,_ in tags(movie) if kind==82)
    # The namespace is shared within each VM domain: duplicate library copies
    # resolve the same class, whose start() method is idempotent.
    changes.append((first,first,tag(82,struct.pack('<I',1)+b'RocketSwap_InstantSuite\0'+module)))
    result=bytearray(movie)
    for a,b,v in sorted(changes,key=lambda x:(x[0],x[1]),reverse=True):result[a:b]=v
    struct.pack_into('<I',result,4,len(result))
    packed=min((zlib.compress(result[8:],level) for level in range(1,10)),key=len)
    if len(packed)+8>len(original):raise ValueError('Instant Suite exceeds supported UI movie allocation')
    output=b'CFX'+result[3:8]+packed+bytes(len(original)-len(packed)-8)
    if plain(output)!=bytes(result):raise ValueError('Instant Suite movie roundtrip failed')
    return output
