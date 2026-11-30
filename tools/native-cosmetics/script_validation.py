"""Validate generated script syntax against the installed Core native table."""
import struct

OPERATORS=('LogInternal','Mid','Left','EqualEqual_StrStr','NotEqual_ObjectObject','EqualEqual_ObjectObject',
           'Less_IntInt','Add_IntInt','Multiply_FloatFloat','Concat_StrStr','NotEqual_IntInt','EqualEqual_NameName','NotEqual_FloatFloat',
           'Sin','Add_FloatFloat','Divide_FloatFloat','EqualEqual_IntInt')

def core_operators(package):
    result={}
    for i,item in enumerate(package.exports,1):
        if package.export_class_name(item)!='Function':continue
        name=package.resolve_object_path(i)
        if name not in {'Object.'+n for n in OPERATORS}:continue
        raw=package.object_data(item);size=struct.unpack_from('<I',raw,44)[0]
        index=struct.unpack_from('<H',raw,48+size)[0]
        if not 0x80<=index<=0xff:raise ValueError('Unsupported native operator encoding: '+name)
        result[name.split('.',1)[1]]=index
    if set(result)!=set(OPERATORS):raise ValueError('The installed Core native table is incomplete')
    return result

def validate(code,package,operators):
    """Check reference ranges, FNames, context skips, branch boundaries and size.

    Only the generated prefix is checked; untouched stock code is preserved.
    This is structural validation, not a real game/renderer execution test.
    """
    data=code.data;at=0;memory=0;starts=set();jumps=[]
    def read(n,m=None):
        nonlocal at,memory
        if at+n>len(data):raise ValueError('Truncated generated script')
        value=data[at:at+n];at+=n;memory+=n if m is None else m;return value
    def pointer():
        n=struct.unpack('<i',read(4,8))[0]
        if not -len(package.imports)<=n<=len(package.exports):raise ValueError('Invalid script object reference')
        return n
    def name():
        n,number=struct.unpack('<ii',read(8))
        if not 0<=n<len(package.names) or number<0:raise ValueError('Invalid script name reference')
    def args():
        while at<len(data) and data[at]!=0x16:expr()
        if read(1)!=b'\x16':raise ValueError('Unterminated function arguments')
    def expr():
        nonlocal at,memory
        op=read(1)[0]
        if op in (0x5e,0x2d):expr()
        elif op in (1,2,0x2b,0x20):pointer()
        elif op==0x2e:pointer();expr()
        elif op in (0x12,0x19):
            read(1);expr();skip=struct.unpack('<H',read(2))[0];pointer();read(1)
            before=memory;expr()
            if memory-before!=skip:raise ValueError('Invalid generated context skip')
        elif op==0x38:
            if read(1)[0] not in (0x3a,0x44,0x4a,0x4c,0x60):raise ValueError('Unsupported primitive conversion')
            expr()
        elif op==0x35:pointer();pointer();read(2);expr()
        elif op==0x57:
            sub=read(1)[0]
            if sub==0:read(1);expr();expr()
            elif sub==1:expr()
            elif sub==5:
                expr()
                if read(1)!=b'\x00':raise ValueError('Invalid array Find flag')
                skip=struct.unpack('<H',read(2))[0];before=memory
                expr();expr()
                if read(1)!=b'\x16' or memory-before!=skip:raise ValueError('Invalid array Find arguments')
            else:raise ValueError('Unsupported generated array operation')
        elif op==0x1c:pointer();args()
        elif op==0x21:name()
        elif op==0x1b:name();args()
        elif op==0x42:read(1);pointer();name();args()
        elif op==0x1f:
            end=data.find(b'\0',at)
            if end<0 or end-at>4096:raise ValueError('Invalid generated string')
            read(end-at+1)
        elif op in (0x1d,0x1e):read(4)
        elif op==0x24:read(1)
        elif op in (0x0b,0x17,0x25,0x26,0x27,0x28,0x2a,0x48):pass
        elif op in set(operators.values()):args()
        else:raise ValueError('Unverified generated opcode '+hex(op))
    while at<len(data):
        starts.add(memory);op=data[at]
        if op==6:
            read(1);jumps.append(struct.unpack('<H',read(2))[0])
        elif op==7:
            read(1);jumps.append(struct.unpack('<H',read(2))[0]);expr()
        elif op in (0x0f,0x14):read(1);expr();expr()
        elif op==4:read(1);expr()
        else:expr()
    starts.add(memory)
    if memory!=code.memory:raise ValueError('Generated script memory size mismatch')
    if any(n not in starts for n in jumps):raise ValueError('Generated branch is not on a statement boundary')
