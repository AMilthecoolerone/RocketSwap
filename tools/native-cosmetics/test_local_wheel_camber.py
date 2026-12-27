"""Decode the actual appended VM code; exercise separate per-car controls."""
from pathlib import Path
import struct
import unittest
import rl_upk_editor as editor
import local_wheel_camber as camber

ROOT=Path(__file__).resolve().parents[2]

class VM:
    def __init__(self,p,data,base):self.p=p;self.data=data;self.pos=0;self.mem=base;self.nodes={}
    def take(self,n,m=None):
        b=self.data[self.pos:self.pos+n];assert len(b)==n
        self.pos+=n;self.mem+=n if m is None else m;return b
    def ref(self):return struct.unpack('<i',self.take(4,8))[0]
    def expr(self):
        op=self.take(1)[0]
        if op in (0x17,0x2a):return ('self',) if op==0x17 else ('null',)
        if op==0x48:return ('null',)
        if op==0x28:return ('literal',False)
        if op==0x5e:return self.expr()
        if op==0x01:return ('field',self.p.resolve_object_path(self.ref()))
        if op==0x20:return ('object',self.p.resolve_object_path(self.ref()))
        if op==0x2e:
            cls=self.p.resolve_object_path(self.ref());return ('cast',cls,self.expr())
        if op==0x21:
            name,number=struct.unpack('<ii',self.take(8));return ('literal',(self.p.names[name].name,number))
        if op==0x22:return ('literal',struct.unpack('<iii',self.take(12)))
        if op==0x1d:return ('literal',struct.unpack('<i',self.take(4))[0])
        if op==0x35:
            component=self.p.resolve_object_path(self.ref())
            assert self.p.resolve_object_path(self.ref())=='Core.Object.Rotator'
            assert self.take(2)==b'\x00\x00'
            return ('component',component,self.expr())
        if op==0x38:
            assert self.take(1)==b'\x60';return self.expr()
        if op==0x1f:
            b=b''
            while True:
                ch=self.take(1)
                if ch==b'\0':break
                b+=ch
            return ('literal',b.decode())
        if op in (0x1c,0xce,0xcf,0xfe,0xe7,0x9a):
            fn=self.p.resolve_object_path(self.ref()) if op==0x1c else op;args=[]
            while self.data[self.pos]!=0x16:args.append(self.expr())
            self.take(1);return ('call',fn,args)
        if op==0x19:
            assert self.take(1)==b'\0';obj=self.expr();skip=struct.unpack('<H',self.take(2))[0]
            self.ref();assert self.take(1)==b'\0';at=self.mem;body=self.expr()
            assert self.mem-at==skip,'Context skip does not match pointer-expanded instructions'
            return ('context',obj,body)
        if op==0x0f:return ('write',self.expr(),self.expr())
        raise AssertionError(('Unknown generated opcode',hex(op),self.pos))
    def decode(self):
        while self.pos<len(self.data):
            at=self.mem;op=self.data[self.pos]
            if op==7:
                self.take(1);dest=struct.unpack('<H',self.take(2))[0];node=('jump',dest,self.expr())
            elif op==4:
                assert self.take(3)==b'\x04\x0b\x4c';node=('return',)
            else:node=self.expr()
            self.nodes[at]=(node,self.mem)
        for node,_ in self.nodes.values():
            if node[0]=='jump':assert node[1] in self.nodes,'Jump must land on an instruction boundary'
        return self
    def evaluate(self,node,obj):
        kind=node[0]
        if kind=='self':return self.this
        if kind=='null':return None
        if kind=='literal':return node[1]
        if kind=='component':return self.evaluate(node[2],obj)[{'Core.Object.Rotator.Pitch':0,'Core.Object.Rotator.Yaw':1}[node[1]]]
        if kind=='cast':
            result=self.evaluate(node[2],obj)
            types={'Car_TA':'car','CarPreviewActor_TA':'preview','Engine.SkelControlSingleBone':'control'}
            return result if result and result['type']==types[node[1]] else None
        if kind=='field':
            assert obj is not None,'Read from an unguarded null owner'
            fields={'Engine.ActorComponent.Owner':'owner','Engine.Pawn.Mesh':'mesh',
                    'Vehicle_TA.PlayerController':'controller','Core.Object.Name':'name',
                    'Core.Object.ObjectArchetype':'archetype','CarPreviewActor_TA.CarMesh':'mesh',
                    'Engine.SkelControlSingleBone.BoneRotation':'rotation'}
            return obj[fields[node[1]]]
        if kind=='context':
            receiver=self.evaluate(node[1],obj);assert receiver is not None,'Unguarded null context'
            return self.evaluate(node[2],receiver)
        if kind=='write':
            # Unreal execLet evaluates the destination against Stack.Object,
            # even when Let itself was reached through another Context.
            # Thus Context(control, Let(field, value)) writes callback self.
            # Resolve the lvalue's OWN Context to address the correct object.
            target=node[1];receiver=self.this
            if target[0]=='context':
                receiver=self.evaluate(target[1],self.this);target=target[2]
            assert target==('field','Engine.SkelControlSingleBone.BoneRotation')
            assert receiver['type']=='control','BoneRotation write targets callback self, corrupting mesh/car memory'
            receiver['rotation']=self.evaluate(node[2],self.this);return None
        if kind=='call':
            args=[self.evaluate(n,obj) for n in node[2]];fn=node[1]
            if fn==0xce:return args[0] is not args[1]
            if fn==0xcf:return args[0] is args[1]
            if fn==0xfe:return args[0]==args[1]
            if fn==0x9a:return args[0]==args[1]
            if fn==0xe7:return None
            if fn=='Engine.SkeletalMeshComponent.FindSkelControl':return obj['controls'].get(args[0])
            if fn=='Engine.Controller.IsLocalPlayerController':return obj['local']
            if fn=='Core.Object.GetPathName':return 'Fixture.'+str(obj.get('name','Actor'))
        raise AssertionError(node)
    def run(self,obj):
        self.this=obj;at=min(self.nodes)
        for _ in range(100):
            node,next_at=self.nodes[at]
            if node[0]=='return':return
            if node[0]=='jump':at=next_at if self.evaluate(node[2],obj) else node[1]
            else:self.evaluate(node,obj);at=next_at
        raise AssertionError('Unexpected loop in appearance callback')

def car(local=True,preview=False,marked=True,present=True):
    owner={'type':'preview' if preview else 'car','controller':{'type':'controller','local':local}}
    controls={}
    for i,corner in enumerate(camber.CORNERS):
        if present:controls[corner+'WheelTranslateControl']={'type':'control',
            'name':('SkelControlSingleBone',i),'archetype':{'name':('Default__SkelControlSingleBone',0)},
            'rotation':(*camber.MARKER_ROTATION,0) if marked else (0,0,0)}
    mesh={'type':'mesh','owner':owner,'controls':controls};owner['mesh']=mesh;return owner

class LocalWheelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.p=editor.parse_decrypted_package(ROOT/'build/camber/TAGame.plain');cls.programs={}
        cls.changes=camber.build_changes(cls.p,20)
        for index,changed in cls.changes.items():
            raw=cls.p.object_data(cls.p.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
            new_mem,new_size=struct.unpack_from('<II',changed,40)
            assert raw[48:48+size-3]==changed[48:48+size-3]
            assert raw[48+size:]==changed[48+new_size:]
            vm=VM(cls.p,changed[48+size-3:48+new_size],memory-3).decode()
            assert vm.mem==new_mem
            cls.programs[cls.p.resolve_object_path(index)]=vm
    def apply(self,owner):
        for target,vm in self.programs.items():
            if target.startswith('CarPreview') and owner['type']!='preview':continue
            vm.run(owner['mesh'] if target.startswith('CarMesh') else owner)
    def rotations(self,owner):return [v['rotation'][2] for v in owner['mesh']['controls'].values()]
    def test_local_and_remote_same_body_are_independent(self):
        local=car();remote=car(False);self.apply(local);self.apply(remote)
        r=round(20*65536/360);self.assertEqual(self.rotations(local),[r,-r,r,-r]);self.assertEqual(self.rotations(remote),[0]*4)
    def test_possession_after_mesh_initialization(self):
        owner=car();owner['controller']=None;self.apply(owner);self.assertEqual(self.rotations(owner),[0]*4)
        owner['controller']={'local':True};self.programs['Car_TA.OnControllerChanged'].run(owner)
        self.assertNotEqual(self.rotations(owner),[0]*4)
    def test_losing_local_ownership_clears_camber(self):
        owner=car();self.apply(owner);owner['controller']={'local':False};self.apply(owner)
        self.assertEqual(self.rotations(owner),[0]*4)
    def test_other_bodies_are_never_written(self):
        for local in [True,False]:
            owner=car(local,marked=False)
            for v in owner['mesh']['controls'].values():v['rotation']=(1,2,3)
            self.apply(owner);self.assertEqual(self.rotations(owner),[3]*4)
    def test_preview_and_missing_controls(self):
        owner=car(preview=True);self.programs['CarMeshComponent_TA.InitWheelControls'].run(owner['mesh'])
        self.assertNotEqual(self.rotations(owner),[0]*4);self.apply(car(present=False))
    def test_preview_ready_callback_and_renamed_instances(self):
        owner=car(preview=True)
        for i,ctl in enumerate(owner['mesh']['controls'].values()):
            ctl['archetype']={'name':ctl['name']}
            ctl['name']=('RuntimeCopy',i)
        self.programs['CarPreviewActor_TA.PostInitAnimTree'].run(owner)
        r=round(20*65536/360);self.assertEqual(self.rotations(owner),[r,-r,r,-r])
    def test_remote_renamed_instances_remain_straight(self):
        owner=car(local=False)
        for i,ctl in enumerate(owner['mesh']['controls'].values()):
            ctl['archetype']={'name':ctl['name']};ctl['name']=('RuntimeCopy',i)
        self.apply(owner);self.assertEqual(self.rotations(owner),[0]*4)
    def test_marker_is_visually_identity_and_retained(self):
        owner=car();self.apply(owner)
        for ctl in owner['mesh']['controls'].values():
            self.assertEqual(ctl['rotation'][:2],camber.MARKER_ROTATION)
            self.assertEqual(tuple(v%65536 for v in ctl['rotation'][:2]),(0,0))
        owner['controller']={'local':False};self.apply(owner)
        for ctl in owner['mesh']['controls'].values():self.assertEqual(ctl['rotation'],(*camber.MARKER_ROTATION,0))
    def test_reject_assignment_inside_context_that_corrupts_callback_self(self):
        owner=car();vm=next(iter(self.programs.values()));vm.this=owner['mesh']
        broken=('context',('literal',next(iter(owner['mesh']['controls'].values()))),
                ('write',('field','Engine.SkelControlSingleBone.BoneRotation'),('literal',(1,2,3))))
        with self.assertRaisesRegex(AssertionError,'corrupting mesh/car memory'):vm.evaluate(broken,owner['mesh'])

if __name__=='__main__':unittest.main()
