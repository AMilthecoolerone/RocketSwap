"""Decode and execute generated control paths with mocked native functions.

Checks actual serialized scripts, branch addresses and clipboard bypass. This
is not execution inside Rocket League's UnrealScript VM.
"""
from pathlib import Path
import struct
import unittest
import native_avatar as avatar
import developer_native_bridge as bridge

ROOT=Path(__file__).resolve().parents[2]

class Decoder:
    def __init__(self,data):self.data=data;self.at=0;self.memory=0
    def read(self,n,memory=None):
        result=self.data[self.at:self.at+n];self.at+=n;self.memory+=n if memory is None else memory
        if len(result)!=n:raise ValueError('Truncated script')
        return result
    def integer(self):return struct.unpack('<i',self.read(4,8))[0]
    def expr(self):
        op=self.read(1)[0]
        if op in (0x5e,0x2d):return self.expr()
        if op in (0x19,0x12):
            self.read(1);obj=self.expr();self.read(2);self.read(4,8);self.read(1)
            return ('context',obj,self.expr())
        if op==0x2e:return ('cast',self.integer(),self.expr())
        if op in (1,0x2b,0x20):return ('ref',op,self.integer())
        if op==0x1f:
            start=self.at
            while self.data[self.at]!=0:self.at+=1
            result=self.data[start:self.at].decode('ascii');self.memory+=self.at-start;self.read(1)
            return ('literal',result)
        if op==0x1d:return ('literal',struct.unpack('<i',self.read(4))[0])
        if op in (0x2a,0x0b):return ('literal',None)
        if op in (0x27,0x28):return ('literal',op==0x27)
        if op==0x17:return ('self',)
        if op==0x1c or op>=0x70:
            target=self.integer() if op==0x1c else op;args=[]
            while self.data[self.at]!=0x16:args.append(self.expr())
            self.read(1);return ('call',op,target,args)
        raise ValueError('Unsupported generated expression: '+hex(op))
    def statements(self):
        result={}
        while self.at<len(self.data):
            start=self.memory;op=self.data[self.at]
            if op==7:
                self.read(1);target=struct.unpack('<H',self.read(2))[0];node=('branch',target,self.expr())
            elif op in (0x0f,0x14):
                self.read(1);left=self.expr();node=('assign',left,self.expr())
            elif op==4:self.read(1);node=('return',self.expr())
            elif op==0x4c:self.read(1);node=('return',('literal',None))
            else:node=('eval',self.expr())
            result[start]=(self.memory,node)
        return result,self.memory

class Reference:
    def __init__(self,owner,key):self.owner=owner;self.key=key
    def get(self):return None if self.owner is None else self.owner.get(self.key)
    def set(self,value):
        if self.owner is not None:self.owner[self.key]=value

class VM:
    def __init__(self,paths):
        self.paths=paths;self.cache={};self.available=True;self.http=[];self.argument='';self.stock=False
    def deref(self,value):return value.get() if isinstance(value,Reference) else value
    def expr(self,node,owner=None):
        kind=node[0]
        if kind=='literal':return node[1]
        if kind=='cast':return self.expr(node[2],owner)
        if kind=='ref':
            if node[1]==0x20:return ('class',node[2])
            if node[1]==0x2b:return self.argument
            return Reference(owner,node[2])
        if kind=='context':return self.expr(node[2],self.deref(self.expr(node[1],owner)))
        _,op,target,args=node;values=[self.deref(self.expr(arg,owner)) for arg in args]
        if op!=0x1c:
            if target in (0xcc,0x9a):return values[0]==values[1]
            if target==0xce:return values[0] is not values[1]
            if target==0x80:return values[0][:values[1]]
            raise ValueError('Unexpected native operator')
        name=self.paths[target]
        if name=='Core.Object.GetObjectProvider':return {'provider':True}
        if name=='Core.ObjectProvider.GetOrCreate':return self.cache if self.available else None
        if name=='WebRequest_X.Create':return {'headers':{},'success':False,'body':''}
        if owner is None:return None
        if name=='WebRequest_X.Cancel':owner['cancelled']=True
        elif name=='WebRequest_X.SetVerb':owner['verb']=values[0]
        elif name=='WebRequest_X.SetHeader':owner['headers'][values[0]]=values[1]
        elif name=='WebRequest_X.Send':self.http.append((values[0],dict(owner['headers']),owner['verb']))
        elif name=='WebRequest_X.IsSuccess':return owner['success']
        elif name=='WebRequest_X.GetResponseString':return owner['body']
        else:raise ValueError('Unexpected function '+name)
        return None
    def run(self,script):
        statements,end=Decoder(script).statements();pc=0;self.stock=False
        for _ in range(1000):
            if pc==end:self.stock=True;return None
            following,node=statements[pc];kind=node[0]
            if kind=='branch':pc=following if self.deref(self.expr(node[2])) else node[1]
            elif kind=='return':return self.deref(self.expr(node[1]))
            elif kind=='assign':self.expr(node[1]).set(self.deref(self.expr(node[2])));pc=following
            else:self.expr(node[1]);pc=following
        raise ValueError('Generated bridge did not terminate')

class NativeBridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.package=avatar.editor.parse_decrypted_package(ROOT/'build/developer-title/fix/projectx.plain')
        cls.before={i:cls.package.object_data(e) for i,e in enumerate(cls.package.exports,1) if e.serial_size}
        cls.paths={i:cls.package.resolve_object_path(i) for i,e in enumerate(cls.package.exports,1) if e.serial_size}
        cls.paths.update({-i:cls.package.resolve_object_path(-i) for i in range(1,len(cls.package.imports)+1)})
        cls.edits=bridge.changes(cls.package)
        cls.paths.update({i:cls.package.resolve_object_path(i) for i in cls.edits})
        cls.prefixes={}
        for name in bridge.HASHES:
            i=next(i for i,path in cls.paths.items() if path==name)
            old=cls.before[i];new=cls.edits[i];length=struct.unpack_from('<I',old,44)[0];new_length=struct.unpack_from('<I',new,44)[0]
            prefix=new[48:48+new_length-length]
            assert new[48+len(prefix):48+new_length]==old[48:48+length]
            _,memory=Decoder(prefix).statements()
            assert struct.unpack_from('<I',new,40)[0]==memory+struct.unpack_from('<I',old,40)[0]
            cls.prefixes[name.split('.')[-1]]=prefix
    def test_normal_copy_and_paste_reach_stock_without_network_or_writes(self):
        vm=VM(self.paths);vm.argument='User clipboard text'
        vm.run(self.prefixes['CopyToClipboard']);self.assertTrue(vm.stock);self.assertEqual(vm.cache,{})
        vm.run(self.prefixes['PasteFromClipboard']);self.assertTrue(vm.stock);self.assertEqual(vm.http,[])
    def test_reserved_commands_never_reach_stock_clipboard(self):
        vm=VM(self.paths);identity='Epic|'+'a'*32
        vm.argument=bridge.SEND+identity;vm.run(self.prefixes['CopyToClipboard']);self.assertFalse(vm.stock)
        self.assertEqual(vm.http,[('http://127.0.0.1:48372/rs-developers-v1',{'X-RSDeveloper-Account':bridge.SEND+identity},'GET')])
        vm.argument=bridge.POLL;vm.run(self.prefixes['CopyToClipboard']);self.assertFalse(vm.stock)
        self.assertEqual(vm.run(self.prefixes['PasteFromClipboard']),'');self.assertFalse(vm.stock)
        request=next(value for value in vm.cache.values() if isinstance(value,dict));request.update(success=True,body='RSDEV1\n')
        vm.run(self.prefixes['CopyToClipboard']);self.assertEqual(vm.run(self.prefixes['PasteFromClipboard']),'RSDEV1\n');self.assertFalse(vm.stock)
    def test_poll_without_request_is_still_private(self):
        vm=VM(self.paths);vm.argument=bridge.POLL;vm.run(self.prefixes['CopyToClipboard'])
        self.assertFalse(vm.stock);self.assertEqual(vm.run(self.prefixes['PasteFromClipboard']),'');self.assertFalse(vm.stock)
    def test_static_string_array_is_rejected_as_marker_storage(self):
        index=next(i for i,path in self.paths.items() if path=='ClanforgeReservation_X.ReserveURLs')
        self.assertEqual(self.package.export_class_name(self.package.exports[index-1]),'StrProperty')
        self.assertEqual(struct.unpack_from('<i',self.before[index],16)[0],3)
        with self.assertRaisesRegex(ValueError,'scalar'):
            bridge.require_scalar(self.package,index,'StrProperty')
        marker=next(i for i,path in self.paths.items() if path=='ClanforgeReservation_X.SendFailures')
        bridge.require_scalar(self.package,marker,'IntProperty')
    def test_probe_requires_a_live_private_holder(self):
        vm=VM(self.paths);index=next(i for i in self.edits if self.package.resolve_object_path(i)=='GFxShell_X.GetResponseString')
        raw=self.edits[index];code=raw[48:48+struct.unpack_from('<I',raw,44)[0]]
        self.assertEqual(vm.run(code),bridge.ABI);vm.available=False
        self.assertEqual(vm.run(code),bridge.ABI+':unavailable');self.assertEqual(vm.http,[])

if __name__=='__main__':unittest.main()
