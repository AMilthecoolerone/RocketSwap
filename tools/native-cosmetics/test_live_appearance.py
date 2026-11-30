"""Engine-metadata-backed regressions for the two real preview crashes."""
from pathlib import Path
import struct
import tempfile
import json
import unittest
from unittest.mock import patch
import rl_upk_editor as editor
import live_appearance as look
import live_lobby
from script_validation import core_operators,validate
from underglow_package import Code
from test_developer_native_bridge import Reference
from test_live_lobby import LobbyVM
ROOT=Path(__file__).resolve().parents[2]

class ProbeVM(LobbyVM):
    def __init__(self,paths):
        super().__init__(paths);self.ids={s:i for i,s in paths.items()};self.getters=0;self.casts=0
        self.local={'type':'Engine.LocalPlayer'}
        self.controller={self.ids['Engine.PlayerController.Player']:self.local}
        self.mesh={'path':'preview.mesh',self.ids['Engine.SkeletalMeshComponent.SkeletalMesh']:{'path':'body'},self.ids['CarMeshComponentBase_TA.WheelAsset']:{'path':'wheel'}}
        self.car={self.ids['CarPreviewActor_TA.CarMesh']:self.mesh}
        self.menu={self.ids['GameInfo_GFxMenu_TA.CarPreviewSet']:{}}
    def expr(self,node,owner=None):
        if node[0]=='cast':
            name=self.paths[node[1]]
            if name=='GameInfo_GFxMenu_TA':return self.menu if self.in_menu else None
            if name=='Engine.LocalPlayer':
                self.casts+=1;obj=self.deref(self.expr(node[2],owner));return obj if obj and obj.get('type')=='Engine.LocalPlayer' else None
        if node[0]=='call':
            values=[self.deref(self.expr(n,owner)) for n in node[3]]
            if node[1]==0xf8:return str(values[0])+str(values[1])
            if node[1]==0x1c:
                name=self.paths[node[2]]
                if name=='Engine.Actor.GetALocalPlayerController':return self.controller
                if name=='CarPreviewSet_TA.GetPlayerCarPreviewActor':
                    assert values[0] is self.local and self.local['type']=='Engine.LocalPlayer';self.getters+=1;return self.car
                if name=='Core.Object.GetPathName':return owner.get('path','') if owner else ''
                if 'Material' in name or 'SkelControl' in name:raise AssertionError('Read-only probe wrote appearance')
        return super().expr(node,owner)

class ListRef(Reference):
    def __init__(self,arr,idx):self.owner=arr;self.key=idx
    def get(self):return self.owner[self.key]
    def set(self,v):self.owner[self.key]=v

class AppearanceVM(ProbeVM):
    def __init__(self,paths,package,edits):
        super().__init__(paths);self.package=package;self.edits=edits
        self.locals={};self.appearance_writes=0;self.creations=0;self.snapshots=0
        self.snapshot={};self.current_mesh=None;self.float_ne=core_operators(editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Core.plain'))['NotEqual_FloatFloat']
        self.local[self.ids['LocalPlayer_TA.SaveGameManager']]={self.ids['SaveGameManager_TA.SaveObjectProvider']:{'provider':True}}
        t0={self.ids['Team_TA.DefaultColorList']:[None,None,None],self.ids['Team_TA.ColorBlindColorList']:[None,None,None],self.ids['Team_TA.FontColor']:None,self.ids['Team_TA.ColorBlindFontColor']:None,'shader_calls':0}
        t1={self.ids['Team_TA.DefaultColorList']:[None,None,None],self.ids['Team_TA.ColorBlindColorList']:[None,None,None],self.ids['Team_TA.FontColor']:None,self.ids['Team_TA.ColorBlindFontColor']:None,'shader_calls':0}
        l0={self.ids['TeamColorScriptedTexture_TA.PixelColorList']:[None,None,None],'set_calls':0}
        l1={self.ids['TeamColorScriptedTexture_TA.PixelColorList']:[None,None,None],'set_calls':0}
        gl={'global_calls':[]}
        c0={self.ids['ProjectX.ColorPalette_X.Colors']:[None]*40}
        c1={self.ids['ProjectX.ColorPalette_X.Colors']:[None]*40}
        t0[self.ids['Team_TA.TeamScriptedTexture']]=l0;t0[self.ids['Team_TA.CarColorSet']]=c0
        t1[self.ids['Team_TA.TeamScriptedTexture']]=l1;t1[self.ids['Team_TA.CarColorSet']]=c1
        self.arena_objects={
            self.ids['GameData_TA']:{self.ids['GameData_TA.TeamArchetypes']:[t0,t1],self.ids['GameData_TA.GlobalLookupTexture']:gl},
            self.ids['Archetypes.Teams.Team0']:t0,
            self.ids['Archetypes.Teams.Team1']:t1,
            self.ids['CustomColors.Team1_ColorLookup']:l0,
            self.ids['CustomColors.Team2_ColorLookup']:l1,
            self.ids['CarColors.BlueTeamV3']:c0,
            self.ids['CarColors.OrangeTeamV3']:c1,
        }
        self.global_lookup=gl
        self.mitv_template=None
        for i in range(1,len(self.package.exports)+1):
            if self.package.resolve_object_path(i)=='RSWheelTrimCurve':
                self.mitv_template=i
                self.arena_objects[i]={self.ids['Engine.MaterialInstanceTimeVarying.VectorParameterValues']:[
                    {self.ids['Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve']:('curve',ch),
                     self.ids['Engine.MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime']:1.0}
                    for ch in ('RimColor','CustomColor','PaintColor')
                ]}
        self.flip_reset_table=[0.57444316,0.99648303,0.57444316,0.59398204,0.99648303,0.57444316,0.59398204,0.99648303]
        self.flip_reset_pmc={'type':'pmc',self.ids['Engine.ParticleModuleColor.StartColor']:{
            self.ids['Core.Object.RawDistribution.LookupTable']:self.flip_reset_table,
        }}
        self.flip_reset_ps={'type':'ps',self.ids['Engine.ParticleSystem.Emitters']:[
            {'type':'em',self.ids['Engine.ParticleEmitter.LODLevels']:[
                {'type':'lod',self.ids['Engine.ParticleLODLevel.Modules']:[{'type':'other'},self.flip_reset_pmc]}
            ]}
        ]}
        self.demo_lods=[{'type':'lod',self.ids['Engine.ParticleLODLevel.bEnabled']:True} for _ in range(13)]
        self.demo_ps={'type':'ps',self.ids['Engine.ParticleSystem.Emitters']:[
            {'type':'em',self.ids['Engine.ParticleEmitter.LODLevels']:[lod]} for lod in self.demo_lods
        ]}
        self.dynamic_objects={
            'FX_FlipReset.FlipReset_P':self.flip_reset_ps,
            'Vehicle_Shared.FX.Demolished_New_PS':self.demo_ps,
        }
        self.reset_mesh()
    def reset_mesh(self,remote=False,shared_tree=False):
        ids=self.ids;outer=ids['Core.Object.Outer'];parent=ids['Engine.MaterialInstance.Parent'];name=ids['Core.Object.Name']
        def shared(shader):return {'type':'mic',outer:None,parent:{'type':'shader',name:shader},'params':{},'scalars':{}}
        self.shared=[shared('MasterChassis_MAT'),shared('MasterPaint_MAT'),shared('WheelShader')]
        self.mesh.update({'materials':self.shared[:2],self.ids['CarMeshComponentBase_TA.bLocalPlayer']:not remote})
        self.wheels=[{ids['Engine.PrimitiveComponent.Rotation']:{ids['Core.Object.Rotator.Pitch']:13,ids['Core.Object.Rotator.Yaw']:29,ids['Core.Object.Rotator.Roll']:0},'materials':[self.shared[2]]} for _ in range(4)]
        self.mesh[ids['CarMeshComponentBase_TA.WheelMeshes']]=self.wheels
        self.mesh[ids['Engine.SkeletalMeshComponent.Attachments']]=[{
            ids['Engine.SkeletalMeshComponent.Attachment.Component']:w,
            ids['Engine.SkeletalMeshComponent.Attachment.RelativeRotation']:dict(w[ids['Engine.PrimitiveComponent.Rotation']]),
            ids['Engine.SkeletalMeshComponent.Attachment.RelativeScale']:(1.0,1.0,1.0),
            ids['Engine.SkeletalMeshComponent.Attachment.RelativeLocation']:(0.0,0.0,0.0),
        } for w in reversed(self.wheels)]
        self.tree={outer:None if shared_tree else self.mesh}
        self.mesh[ids['Engine.SkeletalMeshComponent.Animations']]=self.tree
        self.controls={}
        for corner in ('FL','FR','BL','BR'):
            self.controls[corner+'WheelTranslateControl']={outer:self.tree,ids['Engine.SkelControlSingleBone.BoneRotation']:{ids['Core.Object.Rotator.Roll']:0,ids['Core.Object.Rotator.Pitch']:13,ids['Core.Object.Rotator.Yaw']:29}}
        self.current_mesh=self.mesh
    def run_callback(self,name):
        from test_live_lobby import LobbyDecoder
        index=self.ids[name];raw=self.edits[index];old=self.package.object_data(self.package.exports[index-1])
        size=struct.unpack_from('<I',old,44)[0];new_size=struct.unpack_from('<I',raw,44)[0]
        code=raw[48+size-3:48+new_size-1];base=struct.unpack_from('<I',old,40)[0]-3
        nodes,end=LobbyDecoder(code).statements();pc=base
        for _ in range(2000):
            if pc==base+end:return
            following,node=nodes[pc-base];kind=node[0]
            if kind=='branch':pc=base+following if self.deref(self.expr(node[2])) else node[1]
            elif kind=='return':return self.deref(self.expr(node[1]))
            elif kind=='assign':
                val=self.deref(self.expr(node[2]))
                if isinstance(val,list):val=[dict(x) if isinstance(x,dict) else x for x in val]
                self.expr(node[1]).set(val);pc=base+following
            else:self.expr(node[1]);pc=base+following
        raise AssertionError('Appearance callback did not terminate')
    def expr(self,node,owner=None):
        kind=node[0];ids=self.ids
        if kind=='self':return self.current_mesh
        if kind=='ref' and node[1] in (1,2):return Reference(self.current_mesh if owner is None else owner,node[2])
        if kind=='ref' and node[1]==0x2b and self.paths[node[2]].startswith('CarMeshComponentBase_TA.ApplyPaintSettings.'):
            return Reference(self.locals,node[2])
        if kind=='ref' and node[1]==0x20 and node[2] in self.arena_objects:return self.arena_objects[node[2]]
        if kind=='cast':
            n=self.paths[node[1]];obj=self.deref(self.expr(node[2],owner))
            if n in ('LocalPlayer_TA','UISavedValues_TA'):return obj
            if n in ('Engine.MaterialInstanceConstant','Engine.MaterialInstance'):return obj if obj is not None and obj.get('type')=='mic' else None
            if n=='Engine.MaterialInstanceTimeVarying':return obj if obj is not None and obj.get('type')=='mitv' else None
            if n=='Engine.ParticleSystem':return obj if obj is not None and obj.get('type')=='ps' else None
            if n=='Engine.ParticleEmitter':return obj if obj is not None and obj.get('type')=='em' else None
            if n=='Engine.ParticleLODLevel':return obj if obj is not None and obj.get('type')=='lod' else None
            if n=='Engine.ParticleModuleColor':return obj if obj is not None and obj.get('type')=='pmc' else None
            if n=='Engine.SkelControlSingleBone':return obj
        if kind=='convert':
            v=self.deref(self.expr(node[2],owner))
            return float(v or 0) if node[1]==0x4c else int(v or 0) if node[1]==0x44 else v
        if kind=='find':
            arr=self.deref(self.expr(node[1],owner));target=self.deref(self.expr(node[3],owner))
            return next((i for i,v in enumerate(arr) if v[ids['Engine.SkeletalMeshComponent.Attachment.Component']] is target),-1)
        if kind=='length':return len(self.deref(self.expr(node[1],owner)) or [])
        if kind=='array':return ListRef(self.deref(self.expr(node[2],owner)),int(self.deref(self.expr(node[1],owner))))
        # Contextual rotator evaluation can return a value copy; array element
        # struct fields (Attachments[i].RelativeScale/Location) are writable in place.
        if kind=='structfield':
            target=self.deref(self.expr(node[2],owner))
            return Reference(target if node[2][0]=='array' else dict(target),node[1])
        if kind in ('call','virtual'):
            args=node[2] if kind=='virtual' else node[3]
            values=[self.deref(self.expr(n,owner)) for n in args]
            if kind=='virtual':
                assert self.package.names[node[1][0]].name=='SetVectorParameterValue'
                assert owner[ids['Core.Object.Outer']] is not None
                owner['params'][values[0]]=values[1];self.appearance_writes+=1;return None
            if node[1]==0xe7:return None
            if node[1]==0xd0:return values[0][values[1]:values[1]+values[2]]
            if node[1]==0xcf:return values[0] is values[1]
            if node[1]==0xfe:return values[0]==values[1]
            if node[1]==self.float_ne:return values[0]!=values[1]
            if node[1]==0x96:return values[0]<values[1]
            if node[1]==0xab:return values[0]*values[1]
            if node[1]==0x1c:
                n=self.paths[node[2]]
                if n=='Core.ObjectProvider.GetOrCreate':return self.snapshot
                if n=='UISavedValues_TA.Get':return owner.get(values[0],'')
                if n=='UISavedValues_TA.Set':owner[values[0]]=values[1];self.snapshots+=1;return None
                if n=='Engine.GameInfo.ParseOption' and not values[0].startswith('?'):return ''
                if n=='Engine.GameInfo.ParseOption':return dict(v.split('=',1) for v in values[0].split('?')[1:] if '=' in v).get(values[1],'')
                if n=='Engine.SkeletalMeshComponent.ForceSkelUpdate':
                    for v in owner[ids['Engine.SkeletalMeshComponent.Attachments']]:
                        v[ids['Engine.SkeletalMeshComponent.Attachment.Component']][ids['Engine.PrimitiveComponent.Rotation']]=dict(v[ids['Engine.SkeletalMeshComponent.Attachment.RelativeRotation']])
                    return None
                if n=='Core.Object.MakeRotator':return dict(zip([ids['Core.Object.Rotator.'+k] for k in ('Pitch','Yaw','Roll')],values))
                if n=='Core.Object.MakeVector':return tuple(values)
                if n=='Engine.PrimitiveComponent.SetScale3D':owner['scale3d']=values[0];return None
                if n=='Engine.PrimitiveComponent.SetTranslation':owner['translation']=values[0];return None
                if n=='Engine.PrimitiveComponent.SetRotation':owner[ids['Engine.PrimitiveComponent.Rotation']]=values[0];return None
                if n=='Team_TA.UpdateGameShaderParamColors':owner['shader_calls']+=1;return None
                if n=='GlobalLookupTexture_TA.SetTeamColors':owner['global_calls'].append(tuple(values));return None
                if n=='Core.Object.MakeLinearColor':return tuple(values)
                if n=='Engine.MeshComponent.SetLinearColorParameter':
                    for material in owner['materials']:
                        if material.get(ids['Core.Object.Outer']) is owner:material['params'][values[0]]=values[1]
                    return None
                if n=='Engine.MeshComponent.GetNumElements':return len(owner['materials'])
                if n=='Engine.MeshComponent.ConditionalCreateMIC':return owner['materials'][values[0]]
                if n=='Engine.MeshComponent.CreateAndSetMaterialInstanceConstant':
                    previous=owner['materials'][values[0]]
                    mic={'type':'mic',ids['Core.Object.Outer']:owner,ids['Engine.MaterialInstance.Parent']:previous,'params':{},'scalars':{}}
                    owner['materials'][values[0]]=mic;self.creations+=1;return mic
                if n=='Engine.MeshComponent.CreateAndSetMaterialInstanceTimeVarying':
                    previous=owner['materials'][values[0]]
                    mitv={'type':'mitv',ids['Core.Object.Outer']:owner,ids['Engine.MaterialInstance.Parent']:previous,'curves':{},'starts':{},'duration':None}
                    owner['materials'][values[0]]=mitv;self.creations+=1;return mitv
                if n=='Engine.MaterialInstanceTimeVarying.SetDuration':owner['duration']=values[0];return None
                if n=='Engine.MaterialInstanceTimeVarying.SetVectorCurveParameterValue':owner['curves'][values[0]]=values[1];self.appearance_writes+=1;return None
                if n=='Engine.MaterialInstanceTimeVarying.SetVectorStartTime':owner['starts'][values[0]]=values[1];return None
                if n=='TeamColorScriptedTexture_TA.SetColorsArray':owner['set_calls']+=1;owner['last_colors']=list(values[0]);return None
                if n=='Engine.MaterialInstanceConstant.SetFloatParameter':owner['scalars'][values[0]]=values[1];self.appearance_writes+=1;return None
                if n=='Engine.SkeletalMeshComponent.FindSkelControl':return self.controls.get(values[0])
                if n=='CarMeshComponentBase_TA.ResetMaterials':
                    values[0]['materials']=self.shared[:2] if values[0] is self.mesh else [self.shared[2]];return None
                if n=='Core.Object.DynamicLoadObject':
                    return self.dynamic_objects.get(values[0])
                if n=='CarMeshComponentBase_TA.ApplyPaintSettings':return self.run_callback(n)
        return super().expr(node,owner)


class PreviewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        core=editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Core.plain')
        cls.package=look.prepare_package(editor.parse_decrypted_package(ROOT/'build/lobby-research/verified/TAGame.upk'),editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Engine.plain'),core)
        cls.ops=core_operators(core)
        cls.paths={i:cls.package.resolve_object_path(i) for i in range(1,len(cls.package.exports)+1)}
        cls.paths.update({-i:cls.package.resolve_object_path(-i) for i in range(1,len(cls.package.imports)+1)})
        cls.code=look.script(cls.package,cls.ops)
        cls.runtime=look.runtime_changes(cls.package,cls.ops)
    def test_native_table_and_actual_prefix_validation(self):
        self.assertEqual(self.ops['Concat_StrStr'],0xf8)
        validate(self.code,self.package,self.ops)
        at=self.code.data.index(b'\xf8\x1fRSLOOK3')
        bad=Code(self.code.data[:at]+b'\x70'+self.code.data[at+1:],self.code.memory)
        with self.assertRaisesRegex(ValueError,'opcode 0x70'):validate(bad,self.package,self.ops)
    def test_find_struct_matches_stock_loader_layout(self):
        # Independent source of the byte between the array and skip: the
        # shipped game's own FindStruct in UISavedValues_TA.Get. The loader
        # at RocketLeague.exe RVA 0x3ea03a consumes expr, byte, skip, args.
        ids={s:i for i,s in self.paths.items()}
        raw=self.package.object_data(self.package.exports[ids['UISavedValues_TA.Get']-1])
        stock=raw[48:48+struct.unpack_from('<I',raw,44)[0]]
        at=stock.index(b'\x57\x05')
        self.assertEqual(stock[at+7:at+11],b'\x00\x13\x00\x21')
        b=look.Builder(self.package,self.ops)
        array=b.member(b.self_,'Engine.SkeletalMeshComponent.Attachments')
        key=b'\x21'+struct.pack('<ii',b.names['Component'],0)
        from underglow_package import bytes_code
        args=bytes_code(key)+b.self_+bytes_code(b'\x16')
        prefix=bytes_code(b'\x57\x05')+array
        correct=prefix+bytes_code(b'\x00'+struct.pack('<H',args.memory))+args
        validate(correct,self.package,self.ops)
        broken=prefix+bytes_code(struct.pack('<H',args.memory))+args
        with self.assertRaisesRegex(ValueError,'Find flag'):validate(broken,self.package,self.ops)
    def test_invalid_name_index_is_rejected(self):
        name=next(i for i,n in enumerate(self.package.names) if n.name=='SetVectorParameterValue')
        raw=self.runtime[next(i for i,s in self.paths.items() if s=='CarMeshComponentBase_TA.ApplyPaintSettings')]
        stock=self.package.object_data(self.package.exports[next(i for i,s in self.paths.items() if s=='CarMeshComponentBase_TA.ApplyPaintSettings')-1])
        start=48+struct.unpack_from('<I',stock,44)[0]-3
        code=Code(raw[start:-len(raw)+48+struct.unpack_from('<I',raw,44)[0]-1],struct.unpack_from('<I',raw,40)[0]-struct.unpack_from('<I',stock,40)[0]+2)
        at=code.data.index(b'\x1b'+struct.pack('<ii',name,0))+1
        bad=Code(code.data[:at]+struct.pack('<i',976374607)+code.data[at+4:],code.memory)
        with self.assertRaisesRegex(ValueError,'name reference'):validate(bad,self.package,self.ops)
    def test_read_only_probe_uses_real_local_player(self):
        vm=ProbeVM(self.paths);vm.argument=look.ABI+'probe'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ready:preview.mesh|body|wheel')
        self.assertGreater(vm.getters,0)
    def test_matches_and_wrong_runtime_type_never_reach_getter(self):
        vm=ProbeVM(self.paths);vm.argument=look.ABI+'probe';vm.in_menu=False
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:deferred');self.assertEqual(vm.getters,0)
        vm.in_menu=True;vm.local['type']='OnlinePlayer_TA'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:deferred');self.assertEqual(vm.getters,0);self.assertGreater(vm.casts,0)
    def test_changed_player_contract_stops_generation(self):
        p=self.package;original=p.object_data
        item=next(x for i,x in enumerate(p.exports,1) if self.paths[i]=='CarPreviewSet_TA.GetPlayerCarPreviewActor.P')
        other=next(i for i,s in self.paths.items() if s=='Car_TA')
        def changed(x):
            d=original(x)
            if x is item:d=bytearray(d);struct.pack_into('<i',d,len(d)-12,other);return bytes(d)
            return d
        with patch.object(p,'object_data',side_effect=changed):
            with self.assertRaisesRegex(ValueError,'player contract'):look.script(p,self.ops)
    def test_lobby_snapshot_carries_into_matches_and_defers_new_edits(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        first='?h=1?w=1?d=20?hr=.2?hg=.4?hb=.6?wr=.8?wg=.1?wb=.3?reset=0'
        vm.reset_mesh(remote=True)  # Preview meshes can lack the gameplay ownership flag.
        vm.argument=look.ABI+first
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        for shared in vm.shared:self.assertEqual(shared['params'],{});self.assertEqual(shared['scalars'],{})
        self.assertEqual(vm.mesh['materials'][0]['params']['HeadlightColor'],(.2,.4,.6,1.))
        self.assertEqual(vm.mesh['materials'][0]['scalars']['HeadlightBrightness'],64.)
        self.assertEqual(vm.mesh['materials'][1]['scalars']['HeadlightBrightness'],64.)
        for i,wheel in enumerate(vm.wheels):
            ctl=vm.controls[('FL','FR','BL','BR')[i]+'WheelTranslateControl']
            self.assertTrue(ctl[vm.ids['Engine.SkelControlSingleBone.bApplyRotation']])
            self.assertTrue(ctl[vm.ids['Engine.SkelControlSingleBone.bAddRotation']])
            self.assertEqual(ctl[vm.ids['Engine.SkelControlSingleBone.BoneRotationSpace']],2)
            rot=ctl[vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
            self.assertEqual(rot[vm.ids['Core.Object.Rotator.Pitch']],13)
            self.assertEqual(rot[vm.ids['Core.Object.Rotator.Yaw']],0 if i<2 else 29)
            self.assertAlmostEqual(rot[vm.ids['Core.Object.Rotator.Roll']],int(20*(1 if i%2==0 else -1)*65536/360),delta=1)
        snapshots=vm.snapshots;vm.in_menu=False;vm.argument=look.ABI+first.replace('?d=20','?d=40').replace('?hr=.2','?hr=.9')
        writes=vm.appearance_writes
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:deferred')
        self.assertEqual((vm.snapshots,vm.appearance_writes),(snapshots,writes))
        vm.reset_mesh();vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
        self.assertEqual(vm.mesh['materials'][0]['params']['HeadlightColor'][0],.2)
        for _ in range(3):  # Goal respawns and later paint/control initialization.
            vm.reset_mesh();vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
            vm.run_callback('CarMeshComponent_TA.InitWheelControls')
            self.assertEqual(vm.mesh['materials'][0]['params']['HeadlightColor'],(.2,.4,.6,1.))
            for i,wheel in enumerate(vm.wheels):
                self.assertEqual(wheel['materials'][0]['params']['RimColor'],(.8,.1,.3,1.))
                self.assertAlmostEqual(vm.controls[('FL','FR','BL','BR')[i]+'WheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']][vm.ids['Core.Object.Rotator.Roll']],int(20*(1 if i%2==0 else -1)*65536/360),delta=1)
        vm.in_menu=True;self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        vm.in_menu=False;vm.reset_mesh();vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
        self.assertEqual(vm.mesh['materials'][0]['params']['HeadlightColor'][0],.9)
    def test_remote_cars_and_shared_animation_templates_untouched(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        vm.argument=look.ABI+'?h=1?w=1?d=30?hr=1?hg=0?hb=0?wr=0?wg=1?wb=0'
        vm.run(self.code.data);before=vm.appearance_writes
        vm.in_menu=False;vm.reset_mesh(remote=True);vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
        self.assertEqual(vm.appearance_writes,before)
        vm.reset_mesh(shared_tree=True);vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
        for ctl in vm.controls.values():self.assertEqual(ctl[vm.ids['Engine.SkelControlSingleBone.BoneRotation']][vm.ids['Core.Object.Rotator.Roll']],0)
    def test_off_resets_preview_and_next_match_without_changing_shared_assets(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        vm.argument=look.ABI+'?h=1?w=1?d=30?hr=1?hg=0?hb=0?wr=0?wg=1?wb=0';vm.run(self.code.data)
        vm.argument=look.ABI+'?h=0?w=0?d=0?reset=1';vm.run(self.code.data)
        self.assertIs(vm.mesh['materials'][0],vm.shared[0])
        vm.in_menu=False;vm.reset_mesh();vm.run_callback('CarMeshComponentBase_TA.ApplyPaintSettings')
        self.assertIs(vm.mesh['materials'][0],vm.shared[0])
        self.assertTrue(all(c[vm.ids['Engine.SkelControlSingleBone.BoneRotation']][vm.ids['Core.Object.Rotator.Roll']]==0 for c in vm.controls.values()))

    def test_live_angle_changes_and_missing_controls(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        for degrees in (10,45,5,0):
            vm.argument=look.ABI+'?h=0?w=0?d='+str(degrees)
            self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
            for i,corner in enumerate(('FL','FR','BL','BR')):
                rot=vm.controls[corner+'WheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
                self.assertAlmostEqual(rot[vm.ids['Core.Object.Rotator.Roll']],int(degrees*(1 if i%2==0 else -1)*65536/360),delta=1)
        vm.controls.pop('FLWheelTranslateControl')
        vm.argument=look.ABI+'?h=0?w=0?d=15'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')

    def test_garage_animation_rebuild_reapplies_saved_angle(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        vm.argument=look.ABI+'?h=0?w=0?d=25';vm.run(self.code.data)
        vm.reset_mesh()
        vm.current_mesh=vm.car
        vm.run_callback('CarPreviewActor_TA.PostInitAnimTree')
        for i,corner in enumerate(('FL','FR','BL','BR')):
            rot=vm.controls[corner+'WheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
            self.assertAlmostEqual(rot[vm.ids['Core.Object.Rotator.Roll']],int(25*(1 if i%2==0 else -1)*65536/360),delta=1)

    def test_float_to_int_cast_matches_stock_tagame_and_rejects_int_to_bool(self):
        # Verify CST_FloatToInt == 0x44 directly from stock TAGame bytecode
        # (ClientConnectionTracker_TA.ComputeRollingPacketLossPercent assigns
        # NewPackets = int(float_diff)), and ensure CST_IntToBool (0x3e) is rejected.
        ids={s:i for i,s in self.paths.items()}
        raw=self.package.object_data(self.package.exports[ids['ClientConnectionTracker_TA.ComputeRollingPacketLossPercent']-1])
        stock=raw[48:48+struct.unpack_from('<I',raw,44)[0]]
        self.assertIn(b'\x38\x44',stock)
        self.assertIn(b'\x38\x44',self.code.data)
        validate(self.code,self.package,self.ops)
        at=self.code.data.index(b'\x38\x44')
        bad=Code(self.code.data[:at]+b'\x38\x3e'+self.code.data[at+2:],self.code.memory)
        with self.assertRaisesRegex(ValueError,'Unsupported primitive conversion'):validate(bad,self.package,self.ops)

    def test_live_stance_rainbow_trim_and_lobby_arena_colors(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        vm.argument=look.ABI+'?h=0?w=2?wp=12?d=15?dr=30?dt=5?ws=0.75?ww=0.6?wo=10?a=1?abr=0?abg=0.5?abb=1?aor=1?aog=0.2?aob=0.4?reset=0'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        # Front/rear camber + front toe + wheel size/width/offset
        fl=vm.controls['FLWheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
        fr=vm.controls['FRWheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
        bl=vm.controls['BLWheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
        br=vm.controls['BRWheelTranslateControl'][vm.ids['Engine.SkelControlSingleBone.BoneRotation']]
        self.assertAlmostEqual(fl[vm.ids['Core.Object.Rotator.Roll']],int(15*65536/360),delta=1)
        self.assertAlmostEqual(fr[vm.ids['Core.Object.Rotator.Roll']],int(-15*65536/360),delta=1)
        self.assertAlmostEqual(fl[vm.ids['Core.Object.Rotator.Yaw']],int(5*65536/360),delta=1)
        self.assertAlmostEqual(fr[vm.ids['Core.Object.Rotator.Yaw']],int(-5*65536/360),delta=1)
        self.assertAlmostEqual(bl[vm.ids['Core.Object.Rotator.Roll']],int(30*65536/360),delta=1)
        self.assertAlmostEqual(br[vm.ids['Core.Object.Rotator.Roll']],int(-30*65536/360),delta=1)
        for i,wheel in enumerate(vm.wheels):
            att=next(a for a in vm.mesh[vm.ids['Engine.SkeletalMeshComponent.Attachments']] if a[vm.ids['Engine.SkeletalMeshComponent.Attachment.Component']] is wheel)
            self.assertEqual(att[vm.ids['Engine.SkeletalMeshComponent.Attachment.RelativeScale']],(0.75,0.6,0.75))
            self.assertEqual(att[vm.ids['Engine.SkeletalMeshComponent.Attachment.RelativeLocation']],(0.0,10.0,0.0))
            self.assertNotIn('scale3d',wheel)
            self.assertNotIn('translation',wheel)
            mat=wheel['materials'][0]
            self.assertEqual(mat['type'],'mitv')
            self.assertAlmostEqual(mat['duration'],12.0,places=4)
            self.assertEqual(len(mat['curves']),3)
            vvals=mat[vm.ids['Engine.MaterialInstanceTimeVarying.VectorParameterValues']]
            for slot in vvals:
                self.assertAlmostEqual(slot[vm.ids['Engine.MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime']],12.0,places=4)
        t0=vm.arena_objects[vm.ids['Archetypes.Teams.Team0']]
        t1=vm.arena_objects[vm.ids['Archetypes.Teams.Team1']]
        l0=vm.arena_objects[vm.ids['CustomColors.Team1_ColorLookup']]
        l1=vm.arena_objects[vm.ids['CustomColors.Team2_ColorLookup']]
        self.assertEqual(t0[vm.ids['Team_TA.FontColor']],(0.0,0.5,1.0,1.0))
        self.assertEqual(t1[vm.ids['Team_TA.FontColor']],(1.0,0.2,0.4,1.0))
        self.assertEqual(l0['set_calls'],1);self.assertEqual(l1['set_calls'],1)
        self.assertEqual(t0['shader_calls'],1);self.assertEqual(t1['shader_calls'],1)
        self.assertEqual(len(vm.global_lookup['global_calls']),2)
        # Live rainbow speed change while rainbow stays on (wp=12 -> wp=2.5) must update CycleTime live!
        vm.argument=look.ABI+'?h=0?w=2?wp=2.5?d=15?dr=30?dt=5?ws=0.75?ww=0.6?wo=10?a=1?abr=0?abg=0.5?abb=1?aor=1?aog=0.2?aob=0.4?reset=1'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        mat_fast=vm.wheels[0]['materials'][0]
        self.assertAlmostEqual(mat_fast['duration'],2.5,places=4)
        for slot in mat_fast[vm.ids['Engine.MaterialInstanceTimeVarying.VectorParameterValues']]:
            self.assertAlmostEqual(slot[vm.ids['Engine.MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime']],2.5,places=4)
        # Restore stock arena colors + disable rainbow trim + reset stance live.
        vm.argument=look.ABI+'?h=0?w=0?wp=6?d=0?dr=0?dt=0?ws=1?ww=1?wo=0?a=0?abr=0?abg=0?abb=0?aor=0?aog=0?aob=0?reset=1'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        self.assertIs(vm.wheels[0]['materials'][0],vm.shared[2])
        att0=next(a for a in vm.mesh[vm.ids['Engine.SkeletalMeshComponent.Attachments']] if a[vm.ids['Engine.SkeletalMeshComponent.Attachment.Component']] is vm.wheels[0])
        self.assertEqual(att0[vm.ids['Engine.SkeletalMeshComponent.Attachment.RelativeScale']],(1.0,1.0,1.0))
        self.assertEqual(att0[vm.ids['Engine.SkeletalMeshComponent.Attachment.RelativeLocation']],(0.0,0.0,0.0))
        self.assertNotIn('scale3d',vm.wheels[0])
        self.assertNotIn('translation',vm.wheels[0])
        self.assertNotEqual(t0[vm.ids['Team_TA.FontColor']],(0.0,0.5,1.0,1.0))
        self.assertEqual(t0['shader_calls'],3);self.assertEqual(t1['shader_calls'],3)
        self.assertEqual(len(vm.global_lookup['global_calls']),6)

    def test_wire_bounds_and_invalid_settings(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);self.assertEqual(look.wire(root),'')
            (root/'Profiles').mkdir();f=root/'Profiles/native-underglow.json';f.write_text('{"camberEnabled":true,"camberDegrees":999,"wheelSize":250,"wheelWidth":250}')
            wired=look.wire(root)
            self.assertIn('?d=45',wired);self.assertIn('?ws=1?',wired);self.assertIn('?ww=1?',wired)
            f.write_text('{"camberEnabled":true,"wheelSize":10,"wheelWidth":5}')
            wired_low=look.wire(root)
            self.assertIn('?ws=0.25?',wired_low);self.assertIn('?ww=0.25?',wired_low)
            f.write_text('{"camberEnabled":false,"camberDegrees":45}')
            self.assertIn('?d=0?',look.wire(root));f.write_text('broken');self.assertEqual(look.wire(root),'')

    def test_live_flip_reset_color_and_hide_demo_smoke(self):
        vm=AppearanceVM(self.paths,self.package,self.runtime)
        # Enable custom Flip Reset color (pure red: r=1, g=0, b=0, min=0, max=1) + Hide Demo Smoke (keep BOOM text)
        vm.argument=look.ABI+'?h=0?w=0?d=0?f=1?fr=1?fg=0?fb=0?fn=0?fx=1?ds=1?db=0?reset=0'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        self.assertEqual(vm.flip_reset_table,[0.0,1.0,1.0,0.0,0.0,1.0,0.0,0.0])
        for idx in (7,8,9):
            self.assertFalse(vm.demo_lods[idx][vm.ids['Engine.ParticleLODLevel.bEnabled']])
        self.assertTrue(vm.demo_lods[10][vm.ids['Engine.ParticleLODLevel.bEnabled']])
        for idx in (0,1,2,3,4,5,6,11,12):
            self.assertTrue(vm.demo_lods[idx][vm.ids['Engine.ParticleLODLevel.bEnabled']])
        # Also hide BOOM! text live
        vm.argument=look.ABI+'?h=0?w=0?d=0?f=1?fr=0?fg=1?fb=0.5?fn=0?fx=1?ds=1?db=1?reset=0'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        self.assertEqual(vm.flip_reset_table,[0.0,1.0,0.0,1.0,0.5,0.0,1.0,0.5])
        for idx in (7,8,9,10):
            self.assertFalse(vm.demo_lods[idx][vm.ids['Engine.ParticleLODLevel.bEnabled']])
        # Disable both live -> restores exact stock Flip Reset color and re-enables all demo emitters
        vm.argument=look.ABI+'?h=0?w=0?d=0?f=0?ds=0?db=0?reset=0'
        self.assertEqual(vm.run(self.code.data),'RSLOOK3:ok')
        self.assertAlmostEqual(vm.flip_reset_table[0],0.57444316,places=4)
        self.assertAlmostEqual(vm.flip_reset_table[1],0.99648303,places=4)
        self.assertAlmostEqual(vm.flip_reset_table[3],0.59398204,places=4)
        for idx in range(13):
            self.assertTrue(vm.demo_lods[idx][vm.ids['Engine.ParticleLODLevel.bEnabled']])
        # Wire serialization check
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);(root/'Appearance').mkdir()
            (root/'Appearance/settings.json').write_text('{"flipResetEnabled":true,"flipResetColor":"FF0000","hideDemoSmoke":true,"hideDemoBoomText":true}')
            wired=look.wire(root)
            self.assertIn('?f=1?',wired);self.assertIn('?ds=1?',wired);self.assertIn('?db=1?',wired)
            self.assertIn('?fr=1?',wired);self.assertIn('?fg=0?',wired);self.assertIn('?fb=0?',wired)
            self.assertIn('?fn=0?',wired);self.assertIn('?fx=1',wired)

if __name__=='__main__':unittest.main()
