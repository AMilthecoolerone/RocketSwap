"""AVM2 ABC locator: returns splice offsets for a getter, without re-serializing."""
import struct

class R:
    def __init__(s,b): s.b=b; s.i=0
    def u8(s): v=s.b[s.i]; s.i+=1; return v
    def u30(s):
        r=0;sh=0
        while True:
            x=s.b[s.i]; s.i+=1; r|=(x&0x7f)<<sh; sh+=7
            if not(x&0x80) or sh>=35: break
        return r & 0xFFFFFFFF
    u32=u30; s32=u30
    def d64(s): s.i+=8
    def strn(s): n=s.u30(); v=s.b[s.i:s.i+n]; s.i+=n; return v.decode("utf8","replace")

def u30_bytes(v):
    out=bytearray()
    while True:
        b=v&0x7f; v>>=7
        if v: out.append(b|0x80)
        else: out.append(b); break
    return bytes(out)

def locate(A, class_name, getter_name, static=False):
    r=R(A); r.i=4
    ic=r.u30(); [r.s32() for _ in range(max(0,ic-1))]
    uc=r.u30(); [r.u32() for _ in range(max(0,uc-1))]
    dc=r.u30(); [r.d64() for _ in range(max(0,dc-1))]
    str_count_off=r.i; sc=r.u30()
    strings=[""]; sec_start=r.i
    for _ in range(max(0,sc-1)): strings.append(r.strn())
    sec_end=r.i
    nc=r.u30()
    for _ in range(max(0,nc-1)): r.u8(); r.u30()
    nssc=r.u30()
    for _ in range(max(0,nssc-1)):
        c=r.u30(); [r.u30() for _ in range(c)]
    mnc=r.u30(); multinames=[None]
    for _ in range(max(0,mnc-1)):
        k=r.u8()
        if k in (0x07,0x0D): r.u30(); nm=r.u30(); multinames.append(strings[nm] if nm<len(strings) else "?")
        elif k in (0x0F,0x10): nm=r.u30(); multinames.append(strings[nm] if nm<len(strings) else "?")
        elif k in (0x11,0x12): multinames.append("?")
        elif k in (0x09,0x0E): nm=r.u30(); r.u30(); multinames.append(strings[nm] if nm<len(strings) else "?")
        elif k in (0x1B,0x1C): r.u30(); multinames.append("?")
        elif k==0x1D: r.u30();r.u30();r.u30(); multinames.append("?")
        else: multinames.append("?")
    def mn(i): return multinames[i] if 0<i<len(multinames) else "?"
    mc=r.u30()
    for _ in range(mc):
        pc=r.u30(); r.u30(); [r.u30() for _ in range(pc)]; r.u30(); fl=r.u8()
        if fl&0x08:
            oc=r.u30()
            for _ in range(oc): r.u30(); r.u8()
        if fl&0x80:
            for _ in range(pc): r.u30()
    metac=r.u30()
    for _ in range(metac):
        r.u30(); c=r.u30()
        for _ in range(c): r.u30(); r.u30()
    def traits():
        tc=r.u30(); out=[]
        for _ in range(tc):
            name=r.u30(); kb=r.u8(); k=kb&0x0f
            if k in (0,6):
                r.u30(); r.u30(); vi=r.u30()
                if vi!=0: r.u8()
            elif k in (1,2,3):
                r.u30(); method=r.u30(); out.append((mn(name),k,method))
            elif k==4: r.u30(); r.u30()
            elif k==5: r.u30(); r.u30()
            if kb&0x40:
                mc2=r.u30(); [r.u30() for _ in range(mc2)]
        return out
    cc=r.u30(); instances=[]; instance_initializers=[]
    for _ in range(cc):
        nmi=r.u30(); r.u30(); fl=r.u8()
        if fl&0x08: r.u30()
        inc=r.u30(); [r.u30() for _ in range(inc)]
        instance_initializers.append(r.u30()); tr=traits()
        instances.append((mn(nmi),tr))
    classes=[]; class_initializers=[]
    for i in range(cc):
        class_initializers.append(r.u30()); classes.append((instances[i][0], traits()))
    scc=r.u30(); script_traits=[]; script_initializers=[]
    for _ in range(scc): script_initializers.append(r.u30()); script_traits.append(traits())
    mbc=r.u30(); bodies={}; body_headers={}
    for _ in range(mbc):
        method=r.u30(); max_stack_offset=r.i; r.u30(); r.u30(); r.u30(); r.u30()
        body_headers[method]=max_stack_offset
        clo=r.i; cl=r.u30(); co=r.i; r.i+=cl
        ec=r.u30()
        for _ in range(ec): r.u30();r.u30();r.u30();r.u30();r.u30()
        traits()
        bodies[method]=(clo,cl,co)
    target=None
    for nm_,tr in (classes if static else instances):
        if nm_==class_name:
            for tn,k,m in tr:
                if tn==getter_name and k==2: target=m
    end_of_abc=r.i
    return dict(strings=strings, str_count_off=str_count_off, str_count=sc,
                sec_end=sec_end, target=target, bodies=bodies, end=end_of_abc,
                instances=instances, classes=classes, script_traits=script_traits, multinames=multinames, body_headers=body_headers,
                instance_initializers=instance_initializers, class_initializers=class_initializers,
                script_initializers=script_initializers)
