"""Execute appended underglow VM instructions against local/remote car fixtures.
Never installs packages or launches the game.
"""
from pathlib import Path
import struct
import unittest
import underglow_package as ug
import rl_upk_editor as editor

ROOT=Path(__file__).resolve().parents[2]

class VM:
    def __init__(self, package, data, base, local, enabled=True, pawn_ready=True):
        self.p=package; self.data=data; self.pos=0; self.mem=base; self.base=base
        self.car=object();self.pawn=self.car if local and pawn_ready else object()
        self.controller="local-controller" if local else object()
        self.brightness={'Team0':10.0,'Team1':10.0};self.enabled=enabled
        self.calls=[];self.steps=0
    def take(self,n,memory=None):
        b=self.data[self.pos:self.pos+n];assert len(b)==n
        self.pos+=n;self.mem+=n if memory is None else memory;return b
    def index(self):return struct.unpack('<i',self.take(4,8))[0]
    def expr(self):
        op=self.take(1)[0]
        if op in (1,0x2b,0x20):
            index=self.index();return ('field' if op==1 else 'local' if op==0x2b else 'object',index)
        if op==0x2e:return ('cast',self.index(),self.expr())
        if op==0x5e:return self.expr()
        if op==0x19:
            self.take(1);obj=self.expr();skip=struct.unpack('<H',self.take(2))[0]
            self.index();self.take(1);start=self.mem;body=self.expr()
            assert self.mem-start==skip,'Invalid native context skip'
            return ('context',obj,body)
        if op==0x1c or op==0x1b:
            if op==0x1c: fn=self.index()
            else:
                name,num=struct.unpack('<ii',self.take(8));fn=self.p.names[name].name
            args=[]
            while self.data[self.pos]!=0x16:args.append(self.expr())
            self.take(1);return ('call',fn,args)
        if op==0x1d:return ('literal',struct.unpack('<i',self.take(4))[0])
        if op==0x1e:return ('literal',struct.unpack('<f',self.take(4))[0])
        if op==0x21:
            name,num=struct.unpack('<ii',self.take(8));return ('literal',self.p.names[name].name)
        if op==0x1f:
            b=bytearray()
            while True:
                c=self.take(1)[0]
                if not c:break
                b.append(c)
            return ('literal',b.decode())
        if op in (0x25,0x27,0x48):return ('literal',{0x25:0,0x27:True,0x48:None}[op])
        if op==0x38:self.take(1);return self.expr()
        if op in (0xce,0xcf,0x9a,0x9e,0xf8,0xe7):
            args=[]
            while self.data[self.pos]!=0x16:args.append(self.expr())
            self.take(1);return ('native',op,args)
        raise AssertionError(('Unsupported VM token',hex(op),self.pos))
    def evaluate(self,node,obj='self'):
        kind=node[0]
        if kind=='literal':return node[1]
        if kind=='cast':return self.evaluate(node[2],obj)
        if kind=='object':return None if node[1]==0 else ('type',node[1])
        if kind in ('local','field'):
            path=self.p.resolve_object_path(node[1])
            if path.endswith('.InCar'):return self.car
            if path.endswith('.TeamNum'):return 0
            if node[1]==-3725:return self.pawn
            if path=='Vehicle_TA.PlayerController':return self.controller
            return path
        if kind=='context':return self.evaluate(node[2],self.evaluate(node[1],obj))
        if kind=='native':
            args=[self.evaluate(x,obj) for x in node[2]];op=node[1]
            if op==0xce:return args[0]!=args[1]
            if op==0xcf:return args[0] is args[1]
            if op==0x9a:
                assert all(isinstance(a,int) for a in args),'Object compared using integer native'
                return args[0]==args[1]
            if op==0x9e:return args[0]+args[1]
            if op in (0xe7,0xf8):return None
        if kind=='call':
            fn=node[1];args=[self.evaluate(x,obj) for x in node[2]]
            if fn==-1964:return 'local-controller'
            if fn==-2635:return args[1]
            if fn==-2126:
                self.brightness[obj]=args[0];self.calls.append(('brightness',obj,args[0]));return None
            if fn==-1921:return 'saved-values'
            if fn==-1840:return args[0]
            if fn in (-2006,-1943) or fn=='SetEnabled':self.calls.append((fn,obj));return None
            path=self.p.resolve_object_path(fn)
            if path.endswith('.GetLocalPlayer'):return 'local-player'
            if path.endswith('UISavedValues_TA.Get'):
                return int(self.enabled) if 'enabled' in args[0] else 0x123456
            if fn==-1826:return 'component'
            raise AssertionError(('Unexpected native call',fn,path))
        raise AssertionError(node)
    def run(self):
        while self.pos<len(self.data):
            self.steps+=1;assert self.steps<200,'Loop in generated handler'
            if self.data[self.pos]==7:
                self.take(1);dest=struct.unpack('<H',self.take(2))[0]
                condition=self.evaluate(self.expr())
                if not condition:
                    # Decode skipped statements to preserve pointer-sized VM offsets.
                    while self.mem<dest:
                        if self.data[self.pos]==7:
                            self.take(3);self.expr()
                        elif self.data[self.pos]==4:break
                        else:self.expr()
                    assert self.mem==dest,'Jump does not land on an instruction'
            elif self.data[self.pos]==4:
                assert self.take(3)==b'\x04\x0b\x4c';return
            else:self.evaluate(self.expr())
        raise AssertionError('No handler return')

class LocalCarTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.p=editor.parse_decrypted_package(ROOT/'diagnostics/native-cosmetics/TAGame_decrypted.upk')
        cls.index=next(i for i in range(1,len(cls.p.exports)+1) if cls.p.resolve_object_path(i)=='FXActor_Car_TA.HandleTeamChanged')
        stock=cls.p.object_data(cls.p.exports[cls.index-1]);memory,size=struct.unpack_from('<II',stock,40)
        cls.base=memory-3;cls.prefix=stock[48:48+size-3]
        cls.changes=ug.build_changes(cls.p)
        changed=cls.changes[cls.index];new_size=struct.unpack_from('<I',changed,44)[0]
        cls.code=changed[48+size-3:48+new_size]
        assert changed[48:48+size-3]==cls.prefix
    def test_preview_never_sets_shared_template_brightness(self):
        index=next(i for i in range(1,len(self.p.exports)+1) if self.p.resolve_object_path(i)=='GFxData_Garage_TA.SetPreviewCustomColor')
        handler=self.changes[index]
        light_ids=[i for i in self.changes if self.p.resolve_object_path(i).endswith(('.Team0','.Team1'))]
        self.assertEqual(len(light_ids),2)
        for light in light_ids:
            prefix=ug.value(ug.context(ug.ref(0x20,light),ug.call(-2126))).data[:8]
            self.assertNotIn(prefix,handler)

    def test_remote_car_stays_dark_even_if_previously_lit(self):
        vm=VM(self.p,self.code,self.base,False);vm.run()
        self.assertEqual(vm.brightness,{'Team0':0.0,'Team1':0.0})
        self.assertTrue(all(c[0]=='brightness' for c in vm.calls))
    def test_owned_car_applies_only_current_team(self):
        vm=VM(self.p,self.code,self.base,True);vm.run()
        self.assertEqual(vm.brightness,{'Team0':ug.LIGHT_BRIGHTNESS,'Team1':0.0})
    def test_owned_car_before_pawn_replication_uses_exact_controller(self):
        vm=VM(self.p,self.code,self.base,True,pawn_ready=False);vm.run()
        self.assertEqual(vm.brightness,{'Team0':ug.LIGHT_BRIGHTNESS,'Team1':0.0})

    def test_owned_car_off_clears_both_team_lights(self):
        vm=VM(self.p,self.code,self.base,True,False);vm.run()
        self.assertEqual(vm.brightness,{'Team0':0.0,'Team1':0.0})

if __name__=='__main__':unittest.main(verbosity=2)

