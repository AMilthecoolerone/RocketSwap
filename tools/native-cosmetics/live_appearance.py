"""v3: typed, menu-only updates with verified native operator indices."""
import colorsys
import json
import math
import re
import struct
from underglow_package import Script,Code,bytes_code,ref,integer,number,call,native,context,value
ABI='RocketSwap.Look.v3:'

def wire(root):
    if not any((root/p).exists() for p in ('Appearance/settings.json','WheelTrim/settings.json','Profiles/native-underglow.json','title-swaps.json')):return ''
    def read(path):
        try:
            if path.stat().st_size>2*1024*1024:return None
            obj=json.loads(path.read_text('utf-8'));return obj if isinstance(obj,dict) else None
        except FileNotFoundError:return {}
        except (OSError,ValueError):return None
    a=read(root/'Appearance/settings.json');w=read(root/'WheelTrim/settings.json');c=read(root/'Profiles/native-underglow.json');t=read(root/'title-swaps.json')
    if any(v is None for v in (a,w,c,t)):return ''
    def rgb(s):
        if not isinstance(s,str) or not re.fullmatch('[a-fA-F0-9]{6}',s):return (1.,1.,1.)
        values=[int(s[i:i+2],16)/255 for i in (0,2,4)]
        return tuple(v/12.92 if v<=.04045 else ((v+.055)/1.055)**2.4 for v in values)
    def srgb(s):
        if not isinstance(s,str):return None
        s=s.lstrip('#')
        if not re.fullmatch('[a-fA-F0-9]{6}',s):return None
        return tuple(int(s[i:i+2],16)/255 for i in (0,2,4))
    h=a.get('headlightsEnabled') is True
    w_mode=w.get('mode','solid')
    trim_mode=2 if (w.get('enabled') is True and w_mode=='rainbow') else (1 if (w.get('enabled') is True and w_mode=='solid') else 0)
    period=w.get('period',6.0)
    if isinstance(period,bool) or not isinstance(period,(int,float)) or not math.isfinite(period):period=6.0
    period=max(1.0,min(30.0,float(period)))
    deg=c.get('camberDegrees',0) if c.get('camberEnabled',True) else 0
    if isinstance(deg,bool) or not isinstance(deg,(int,float)) or not math.isfinite(deg):deg=0
    deg=max(-60,min(60,deg))
    link=c.get('camberLinkAxles',True) is not False
    rdeg=deg if link else c.get('camberRearDegrees',deg)
    if not c.get('camberEnabled',True) or isinstance(rdeg,bool) or not isinstance(rdeg,(int,float)) or not math.isfinite(rdeg):rdeg=0
    rdeg=max(-60,min(60,rdeg))
    toe=c.get('wheelToe',0) if c.get('camberEnabled',True) else 0
    if isinstance(toe,bool) or not isinstance(toe,(int,float)) or not math.isfinite(toe):toe=0
    toe=max(-45,min(45,toe))
    wsize=c.get('wheelSize',100.0) if c.get('camberEnabled',True) else 100.0
    if isinstance(wsize,bool) or not isinstance(wsize,(int,float)) or not math.isfinite(wsize):wsize=100.0
    wsize=max(20.0,min(200.0,float(wsize)))/100.0
    wwidth=c.get('wheelWidth',100.0) if c.get('camberEnabled',True) else 100.0
    if isinstance(wwidth,bool) or not isinstance(wwidth,(int,float)) or not math.isfinite(wwidth):wwidth=100.0
    wwidth=max(20.0,min(250.0,float(wwidth)))/100.0
    woffset=c.get('wheelOffset',0.0) if c.get('camberEnabled',True) else 0.0
    if isinstance(woffset,bool) or not isinstance(woffset,(int,float)) or not math.isfinite(woffset):woffset=0.0
    woffset=max(-50.0,min(50.0,float(woffset)))
    arena=t.get('ArenaTheme') if isinstance(t.get('ArenaTheme'),dict) else {}
    blue_srgb=srgb(arena.get('BlueColor')) if arena.get('Enabled') is True else None
    orange_srgb=srgb(arena.get('OrangeColor')) if arena.get('Enabled') is True else None
    arena_on=int(blue_srgb is not None and orange_srgb is not None)
    fr_on=a.get('flipResetEnabled') is True
    fr_rgb=rgb(a.get('flipResetColor','C7CAFF')) if fr_on else (0.57444316,0.59398204,0.99648303)
    ds_on=a.get('hideDemoSmoke') is True
    db_on=a.get('hideDemoBoomText') is True
    ct_on=a.get('carTrimEnabled') is True
    ct_rainbow=a.get('carTrimRainbow') is True
    ct_mode=2 if (ct_on and ct_rainbow) else (1 if ct_on else 0)
    ct_period=a.get('carTrimPeriod',6.0)
    if isinstance(ct_period,bool) or not isinstance(ct_period,(int,float)) or not math.isfinite(ct_period):ct_period=6.0
    ct_period=max(1.0,min(30.0,float(ct_period)))
    bc_on=a.get('boostColorEnabled') is True
    bc_rainbow=a.get('boostColorRainbow') is True
    bc_mode=2 if (bc_on and bc_rainbow) else (1 if bc_on else 0)
    bc_period=a.get('boostColorPeriod',4.0)
    if isinstance(bc_period,bool) or not isinstance(bc_period,(int,float)) or not math.isfinite(bc_period):bc_period=4.0
    bc_period=max(1.0,min(30.0,float(bc_period)))
    ug_on=False
    ug_bright=0.0
    ug_hex='000000'
    values=dict(h=int(h),w=trim_mode,wp=period,ct=ct_mode,ctp=ct_period,bc=bc_mode,bcp=bc_period,ug=int(ug_on),ugbr=ug_bright,d=deg,dr=rdeg,dt=toe,ws=wsize,ww=wwidth,wo=woffset,a=arena_on,f=int(fr_on),ds=int(ds_on),db=int(db_on))
    values.update(zip(('hr','hg','hb'),rgb(a.get('headlightsColor','FFFFFF') if h else 'FFFFFF')))
    values.update(zip(('wr','wg','wb'),rgb(w.get('color','FFFFFF') if trim_mode==1 else 'FFFFFF')))
    values.update(zip(('ctr','ctg','ctb'),rgb(a.get('carTrimColor','FFFFFF') if ct_mode==1 else 'FFFFFF')))
    values.update(zip(('bcr','bcg','bcb'),rgb(a.get('boostColor','FFFFFF') if bc_mode==1 else 'FFFFFF')))
    values.update(zip(('ugr','ugg','ugb'),rgb(ug_hex) if ug_on else (0.,0.,0.)))
    values.update(zip(('abr','abg','abb'),blue_srgb if arena_on else (0.,0.,0.)))
    values.update(zip(('aor','aog','aob'),orange_srgb if arena_on else (0.,0.,0.)))
    values.update(zip(('fr','fg','fb'),fr_rgb))
    values['fn']=min(fr_rgb);values['fx']=max(fr_rgb)
    return ''.join('?'+k+'='+format(v,'.7g') for k,v in values.items())

def prepare_package(p,engine,core=None):
    """Import native wheel-control, MITV, and particle FX fields without adding class members."""
    import rl_upk_editor as editor
    names=list(p.names);imports=list(p.imports)
    paths={p.resolve_object_path(-i):-i for i in range(1,len(imports)+1)}
    paths.update({p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)
                  if p.export_class_name(p.exports[i-1])=='Package'})
    fields={engine.resolve_object_path(i):x for i,x in enumerate(engine.exports,1)}
    engine_paths={engine.resolve_object_path(i):i for i in range(1,len(engine.exports)+1)}
    enum=engine.object_data(fields['SkelControlBase.EBoneControlSpace'])
    component=engine.resolve_name(editor.FNameRef(*struct.unpack_from('<ii',enum,20+2*8)))
    if component!='BCS_ComponentSpace':raise ValueError('Unsupported wheel rotation space enum')
    def unsuffixed(text):return editor.FNameRef(editor._ensure_name_entry(names,text).name_index,-1)
    def ensure_engine_import(path):
        scoped='Engine.'+path if path else 'Engine'
        if scoped in paths:return paths[scoped]
        if path=='':outer=0;cls='Package';name='Engine';class_package='Core'
        else:
            index=engine_paths[path];e=engine.exports[index-1]
            outer=ensure_engine_import(engine.resolve_object_path(e.outer_index)) if e.outer_index else ensure_engine_import('')
            cls=engine.export_class_name(e);name=engine.resolve_name(e.object_name)
            class_package='Engine' if e.class_index>0 else editor._class_package_and_name_for_ref(engine,e.class_index)[0]
        imports.append(editor.ImportEntry(len(imports),unsuffixed(class_package),unsuffixed(cls),outer,unsuffixed(name)))
        paths[scoped]=-len(imports)
        return -len(imports)
    if core is not None:
        core_paths={core.resolve_object_path(i):i for i in range(1,len(core.exports)+1)}
        def ensure_core_import(path):
            scoped='Core.'+path if path else 'Core'
            if scoped in paths:return paths[scoped]
            if path=='':outer=0;cls='Package';name='Core';class_package='Core'
            else:
                index=core_paths[path];e=core.exports[index-1]
                outer=ensure_core_import(core.resolve_object_path(e.outer_index)) if e.outer_index else ensure_core_import('')
                cls=core.export_class_name(e);name=core.resolve_name(e.object_name)
                class_package='Core'
            imports.append(editor.ImportEntry(len(imports),unsuffixed(class_package),unsuffixed(cls),outer,unsuffixed(name)))
            paths[scoped]=-len(imports)
            return -len(imports)
        for path in ('Object.RawDistribution','Object.RawDistribution.LookupTable','Object.RawDistribution.LookupTable.LookupTable','Object.LinearColorToColor','Object.LinearColor','Object.LinearColor.R','Object.LinearColor.G','Object.LinearColor.B','DistributionVector.RawDistributionVector','DistributionVector.RawDistributionVector.Distribution'):
            ensure_core_import(path)
    for field,kind in (('bApplyRotation','BoolProperty'),('bAddRotation','BoolProperty'),('BoneRotationSpace','ByteProperty')):
        name='SkelControlSingleBone.'+field
        if name not in fields or engine.export_class_name(fields[name])!=kind:
            raise ValueError('Unsupported native wheel-control contract: '+name)
        ensure_engine_import(name)
    for path,kind in [
        ('SkeletalMeshComponent.Attachment.RelativeRotation','StructProperty'),
        ('SkeletalMeshComponent.Attachment.RelativeScale','StructProperty'),
        ('SkeletalMeshComponent.Attachment.RelativeLocation','StructProperty'),
        ('SkeletalMeshComponent.ForceSkelUpdate','Function'),
        ('WorldInfo.TimeSeconds','FloatProperty'),
        ('LightComponent.SetEnabled','Function'),
        ('LightComponent.UpdateColorAndBrightness','Function'),
        ('MeshComponent','Class'),
        ('LensFlareComponent','Class'),
        ('LensFlareComponent.SetSourceColor','Function'),
        ('ParticleSystemComponent','Class'),
        ('ParticleSystemComponent.Template','ObjectProperty'),
        ('ParticleSystemComponent.DeactivateSystem','Function'),
        ('ParticleSystemComponent.SetLinearColorParameter','Function'),
        ('ParticleSystemComponent.SetVectorParameter','Function'),
        ('DistributionVectorParameterBase','Class'),
        ('DistributionVectorParameterBase.ParameterName','NameProperty'),
        ('ParticleEmitter','Class'),
        ('ParticleEmitter.LODLevels','ArrayProperty'),
        ('ParticleLODLevel.bEnabled','BoolProperty'),
        ('ParticleLODLevel.Modules','ArrayProperty'),
        ('ParticleModuleColor','Class'),
        ('ParticleModuleColor.StartColor','StructProperty'),
        ('ParticleModuleColorOverLife','Class'),
        ('ParticleModuleColorOverLife.ColorOverLife','StructProperty'),
        ('ParticleModuleColorScaleOverLife.ColorScaleOverLife','StructProperty'),
        ('ParticleSystem.Emitters','ArrayProperty'),
    ]:
        if engine.export_class_name(fields[path])!=kind:raise ValueError('Unexpected engine field: '+path)
        ensure_engine_import(path)
    mitv_required=[
        'MaterialInstanceTimeVarying','Default__MaterialInstanceTimeVarying',
        'MeshComponent.CreateAndSetMaterialInstanceTimeVarying',
        'MeshComponent.CreateAndSetMaterialInstanceTimeVarying.ReturnValue',
        'MaterialInstanceTimeVarying.VectorParameterValues',
        'MaterialInstanceTimeVarying.SetVectorCurveParameterValue',
        'MaterialInstanceTimeVarying.SetVectorStartTime',
        'MaterialInstanceTimeVarying.SetDuration',
        'MaterialInstanceTimeVarying.ParameterValueOverTime',
        'MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime',
        'MaterialInstanceTimeVarying.VectorParameterValueOverTime',
        'MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve',
    ]
    for path in mitv_required:ensure_engine_import(path)
    for word in ('RSWheelTrimCurve','RSCarTrimCurve','VectorParameterValues','ArrayProperty','NameProperty','FloatProperty',
                 'StructProperty','BoolProperty','ByteProperty','ParameterName','RimColor','CustomColor','PaintColor','TrimColor',
                 'Color','CoreColor','InnerColor','OuterColor','Inner_Color','Outer_Color','Color1','Color2',
                 'EmissiveColor','TrailColor','AccentColor','StarColor','RingColor','FlareColor','Cool',
                 'BoostGlowColor','PrimaryColor','Team0','Team1','SetEnabled',
                 'ParameterValueCurve','InterpCurveVector','Points','InterpCurvePointVector','InVal','OutVal',
                 'Vector','ArriveTangent','LeaveTangent','InterpMode','EInterpCurveMode','CIM_Linear',
                 'bLoop','bAutoActivate','bNormalizeTime','CycleTime','StartTime','None'):
        editor._ensure_name_entry(names,word)
    if len(imports)==len(p.imports) and len(names)==len(p.names):return p
    return editor.parse_decrypted_package_bytes(p.file_path,editor._replace_header_tables(p,names,imports))

class Builder:
    def __init__(self,p,operators,bootstrap=''):
        import hashlib
        self.p=p;self.operators=operators
        self.symbols={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
        self.symbols.update({p.resolve_object_path(-i):-i for i in range(1,len(p.imports)+1)})
        self.names={n.name:i for i,n in enumerate(p.names)}
        self.initial=bootstrap or '?h=0?w=0?d=0'
        self.key='RocketSwap.Look.v3.'+hashlib.sha256(self.initial.encode()).hexdigest()[:16]
        self.null=bytes_code(b'\x2a');self.self_=bytes_code(b'\x17')
    def sym(self,n):
        if n not in self.symbols:raise ValueError('Missing preview symbol: '+n)
        return self.symbols[n]
    def text(self,s):return bytes_code(b'\x1f'+s.encode('ascii')+b'\0')
    def op(self,n,*args):return native(self.operators[n],*args)
    def member(self,obj,n):return value(context(obj,ref(1,self.sym(n)),self.sym(n)))
    def invoke(self,obj,n,*args):return value(context(obj,call(self.sym(n),*args),self.symbols.get(n+'.ReturnValue',0)))
    def virtual(self,obj,n,*args):
        code=bytes_code(b'\x1b'+struct.pack('<ii',self.names[n],0))
        for a in args:code+=a
        return value(context(obj,code+bytes_code(b'\x16')))
    def name(self,s):return bytes_code(b'\x38\x60')+self.text(s)
    def saved(self):
        controller=self.invoke(call(self.sym('Engine.WorldInfo.GetWorldInfo')),'Engine.Actor.GetALocalPlayerController')
        local=ref(0x2e,self.sym('LocalPlayer_TA'))+self.member(controller,'Engine.PlayerController.Player')
        manager=self.member(local,'LocalPlayer_TA.SaveGameManager')
        provider=self.member(manager,'SaveGameManager_TA.SaveObjectProvider')
        return ref(0x2e,self.sym('UISavedValues_TA'))+self.invoke(provider,'Core.ObjectProvider.GetOrCreate',ref(0x20,self.sym('UISavedValues_TA')))
    def saved_text(self,obj):return self.invoke(obj,'UISavedValues_TA.Get',self.name(self.key))
    def option(self,source,key):return call(self.sym('Engine.GameInfo.ParseOption'),source,self.text(key))
    def number_option(self,source,key):return bytes_code(b'\x38\x4c')+self.option(source,key)
    def int_option(self,source,key):return bytes_code(b'\x38\x4a')+self.option(source,key)
    def boost_color_attachments(self,out,s_comp,ai_var):
        """Zero-side-effect attachment loop on FXActor_Boost_TA.CreateBoostMeshMaterials(None)."""
        sym,member,invoke,op,null=self.sym,self.member,self.invoke,self.op,self.null
        # Stock calls pass FXActor != None and must return immediately.
        out.unless(op('EqualEqual_ObjectObject',s_comp,null),'done')
        glow_prop=ref(1,sym('FXActor_Boost_TA.CarBoostGlowColor'))
        lc_struct=sym('Core.Object.LinearColor')
        r_val=ref(0x35,sym('Core.Object.LinearColor.R'))+Code(struct.pack('<i',lc_struct)+b'\x00\x00',10)+glow_prop
        g_val=ref(0x35,sym('Core.Object.LinearColor.G'))+Code(struct.pack('<i',lc_struct)+b'\x00\x00',10)+glow_prop
        b_val=ref(0x35,sym('Core.Object.LinearColor.B'))+Code(struct.pack('<i',lc_struct)+b'\x00\x00',10)+glow_prop
        vec=call(sym('Core.Object.MakeVector'),r_val,g_val,b_val)
        atts=ref(1,sym('ProjectX.FXActor_X.Attachments'))
        att_struct=sym('ProjectX.FXActor_X.FXAttachment')
        att_comp_prop=sym('ProjectX.FXActor_X.FXAttachment.Component')
        raw_dist_struct=sym('Core.Object.RawDistribution')
        lt_prop=sym('Core.Object.RawDistribution.LookupTable')
        rdv_struct=sym('Core.DistributionVector.RawDistributionVector')
        rdv_dist_prop=sym('Core.DistributionVector.RawDistributionVector.Distribution')
        out.add(bytes_code(b'\x0f')+ai_var+integer(0))
        out.mark('bcAttLoop')
        out.unless(op('Less_IntInt',ai_var,bytes_code(b'\x57\x01')+atts),'done')
        att=bytes_code(b'\x57\x00\x00')+ai_var+atts
        comp=ref(0x35,att_comp_prop)+Code(struct.pack('<i',att_struct)+b'\x00\x00',10)+att
        out.add(bytes_code(b'\x0f')+s_comp+comp)
        out.unless(op('NotEqual_ObjectObject',s_comp,null),'bcAttNext')
        # 1a. MeshComponent (boost cones & animated boost meshes)
        mc=ref(0x2e,sym('Engine.MeshComponent'))+s_comp
        out.unless(op('NotEqual_ObjectObject',mc,null),'bcCheckFlare')
        for pname in ('CustomColor','Inner_Color','Outer_Color','Color','Color1','Color2','PaintColor','EmissiveColor'):
            out.add(invoke(mc,'Engine.MeshComponent.SetLinearColorParameter',self.name(pname),glow_prop))
        out.jump('bcAttNext')
        # 1b. LensFlareComponent
        out.mark('bcCheckFlare')
        lf=ref(0x2e,sym('Engine.LensFlareComponent'))+s_comp
        out.unless(op('NotEqual_ObjectObject',lf,null),'bcCheckLight')
        out.add(invoke(lf,'Engine.LensFlareComponent.SetSourceColor',glow_prop))
        out.jump('bcAttNext')
        # 1c. LightComponent
        out.mark('bcCheckLight')
        lc=ref(0x2e,sym('Engine.LightComponent'))+s_comp
        out.unless(op('NotEqual_ObjectObject',lc,null),'bcCheckBeam')
        out.add(invoke(lc,'Engine.LightComponent.SetLightProperties',bytes_code(b'\x48'),call(sym('Core.Object.LinearColorToColor'),glow_prop),bytes_code(b'\x48')))
        out.jump('bcAttNext')
        # 1d. BeamTraceComponent_TA (beam boosts: Ion, Plasma, Helios, Tachyon, etc.)
        out.mark('bcCheckBeam')
        beam=ref(0x2e,sym('BeamTraceComponent_TA'))+s_comp
        out.unless(op('NotEqual_ObjectObject',beam,null),'bcCheckPSC')
        beams=member(beam,'BeamTraceComponent_TA.BeamSystems')
        for bi in range(3):
            bl=f'bcBeam{bi}'
            out.unless(op('Less_IntInt',integer(bi),bytes_code(b'\x57\x01')+beams),'bcAttNext')
            bpsc=ref(0x2e,sym('Engine.ParticleSystemComponent'))+bytes_code(b'\x57\x00\x00')+integer(bi)+beams
            out.unless(op('NotEqual_ObjectObject',bpsc,null),bl)
            for pname in ('CustomColor','Color','CoreColor','PaintColor','EmissiveColor'):
                out.add(invoke(bpsc,'Engine.ParticleSystemComponent.SetLinearColorParameter',self.name(pname),glow_prop))
                out.add(invoke(bpsc,'Engine.ParticleSystemComponent.SetVectorParameter',self.name(pname),vec))
            out.mark(bl)
        out.jump('bcAttNext')
        # 1e. ParticleSystemComponent
        out.mark('bcCheckPSC')
        psc=ref(0x2e,sym('Engine.ParticleSystemComponent'))+s_comp
        out.unless(op('NotEqual_ObjectObject',psc,null),'bcAttNext')
        for pname in ('CustomColor','Color','CoreColor','InnerColor','OuterColor','PaintColor','EmissiveColor','TrailColor','AccentColor','StarColor','RingColor','FlareColor','Cool'):
            out.add(invoke(psc,'Engine.ParticleSystemComponent.SetLinearColorParameter',self.name(pname),glow_prop))
            out.add(invoke(psc,'Engine.ParticleSystemComponent.SetVectorParameter',self.name(pname),vec))
        # Cache each emitter's LODLevels[0] in s_comp so module/LUT expressions stay compact (<25 KB).
        psc_att=ref(0x2e,sym('Engine.ParticleSystemComponent'))+comp
        def apply_dist(dist_expr,lbl):
            dist_obj=ref(0x35,rdv_dist_prop)+Code(struct.pack('<i',rdv_struct)+b'\x00\x00',10)+dist_expr
            dvpb=ref(0x2e,sym('Engine.DistributionVectorParameterBase'))+dist_obj
            out.unless(op('NotEqual_ObjectObject',dvpb,null),lbl+'Lut')
            pnm=member(dvpb,'Engine.DistributionVectorParameterBase.ParameterName')
            out.add(invoke(psc_att,'Engine.ParticleSystemComponent.SetVectorParameter',pnm,vec))
            out.jump(lbl+'End')
            out.mark(lbl+'Lut')
            lut=ref(0x35,lt_prop)+Code(struct.pack('<i',raw_dist_struct)+b'\x00\x01',10)+dist_expr
            out.unless(op('Less_IntInt',integer(4),bytes_code(b'\x57\x01')+lut),lbl+'End')
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(0)+lut+number(0.0))
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(1)+lut+number(1.0))
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(2)+lut+r_val)
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(3)+lut+g_val)
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(4)+lut+b_val)
            out.unless(op('Less_IntInt',integer(7),bytes_code(b'\x57\x01')+lut),lbl+'End')
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(5)+lut+r_val)
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(6)+lut+g_val)
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(7)+lut+b_val)
            out.mark(lbl+'End')
        for ei in range(2):
            el=f'bcE{ei}'
            out.add(bytes_code(b'\x0f')+s_comp+member(psc_att,'Engine.ParticleSystemComponent.Template'))
            ps=ref(0x2e,sym('Engine.ParticleSystem'))+s_comp
            out.unless(op('NotEqual_ObjectObject',ps,null),'bcAttNext')
            emitters=member(ps,'Engine.ParticleSystem.Emitters')
            out.unless(op('Less_IntInt',integer(ei),bytes_code(b'\x57\x01')+emitters),'bcAttNext')
            out.add(bytes_code(b'\x0f')+s_comp+bytes_code(b'\x57\x00\x00')+integer(ei)+emitters)
            em=ref(0x2e,sym('Engine.ParticleEmitter'))+s_comp
            out.unless(op('NotEqual_ObjectObject',em,null),el)
            lods=member(em,'Engine.ParticleEmitter.LODLevels')
            out.unless(op('Less_IntInt',integer(0),bytes_code(b'\x57\x01')+lods),el)
            out.add(bytes_code(b'\x0f')+s_comp+bytes_code(b'\x57\x00\x00')+integer(0)+lods)
            lod=ref(0x2e,sym('Engine.ParticleLODLevel'))+s_comp
            out.unless(op('NotEqual_ObjectObject',lod,null),el)
            mods=member(lod,'Engine.ParticleLODLevel.Modules')
            for mi in range(1,11):
                ml=f'{el}M{mi}'
                out.unless(op('Less_IntInt',integer(mi),bytes_code(b'\x57\x01')+mods),el)
                mod_elem=bytes_code(b'\x57\x00\x00')+integer(mi)+mods
                pmc=ref(0x2e,sym('Engine.ParticleModuleColor'))+mod_elem
                out.unless(op('NotEqual_ObjectObject',pmc,null),ml+'ol' if ei==0 else ml)
                apply_dist(member(pmc,'Engine.ParticleModuleColor.StartColor'),ml+'sc')
                if ei==0:
                    out.jump(ml)
                    out.mark(ml+'ol')
                    pmcol=ref(0x2e,sym('Engine.ParticleModuleColorOverLife'))+mod_elem
                    out.unless(op('NotEqual_ObjectObject',pmcol,null),ml)
                    apply_dist(member(pmcol,'Engine.ParticleModuleColorOverLife.ColorOverLife'),ml+'col')
                out.mark(ml)
            out.mark(el)
        out.mark('bcAttNext')
        out.add(bytes_code(b'\x0f')+ai_var+op('Add_IntInt',ai_var,integer(1)))
        out.jump('bcAttLoop')
    def camber(self,out,mesh,options):
        # Rotate per-instance suspension controls, as the working static path
        # does. Attachment transforms are rebuilt by native wheel animation.
        tree=self.member(mesh,'Engine.SkeletalMeshComponent.Animations')
        out.unless(self.op('NotEqual_ObjectObject',tree,self.null),'camberDone')
        out.unless(self.op('EqualEqual_ObjectObject',self.member(tree,'Core.Object.Outer'),mesh),'camberDone')
        for index,corner in enumerate(('FL','FR','BL','BR')):
            end='camberWheel'+str(index)
            ctl=ref(0x2e,self.sym('Engine.SkelControlSingleBone'))+self.invoke(mesh,'Engine.SkeletalMeshComponent.FindSkelControl',self.name(corner+'WheelTranslateControl'))
            out.unless(self.op('NotEqual_ObjectObject',ctl,self.null),end)
            out.unless(self.op('EqualEqual_ObjectObject',self.member(ctl,'Core.Object.Outer'),tree),end)
            for field in ('bApplyRotation','bAddRotation'):
                prop=self.sym('Engine.SkelControlSingleBone.'+field)
                destination=value(context(ctl,bytes_code(b'\x2d')+ref(1,prop),prop))
                out.add(bytes_code(b'\x14')+destination+bytes_code(b'\x27'))
            out.add(bytes_code(b'\x0f')+self.member(ctl,'Engine.SkelControlSingleBone.BoneRotationSpace')+bytes_code(b'\x24\x02'))
            rotation=self.member(ctl,'Engine.SkelControlSingleBone.BoneRotation')
            def component(name):
                return ref(0x35,self.sym('Core.Object.Rotator.'+name))+Code(struct.pack('<i',self.sym('Core.Object.Rotator')),8)+bytes_code(b'\x00\x00')+rotation
            # UE3 ECastToken: 0x44 is CST_FloatToInt (verified in stock TAGame
            # functions such as ComputeRollingPacketLossPercent and
            # FindValidCarSpawnOffset). 0x3e is CST_IntToBool and collapsed any
            # nonzero angle to 1 rotation unit (~0.0055 deg).
            side=1 if index%2==0 else -1
            if index<2:
                roll=bytes_code(b'\x38\x44')+self.op('Multiply_FloatFloat',self.number_option(options,'d'),number(side*65536/360))
                yaw=bytes_code(b'\x38\x44')+self.op('Multiply_FloatFloat',self.number_option(options,'dt'),number(side*65536/360))
                out.add(bytes_code(b'\x0f')+rotation+call(self.sym('Core.Object.MakeRotator'),component('Pitch'),yaw,roll))
            else:
                # Rear wheels use ?dr= when present, falling back to ?d= for legacy strings.
                out.unless(self.op('EqualEqual_StrStr',self.option(options,'dr'),self.text('')),end+'hasRear')
                roll_fallback=bytes_code(b'\x38\x44')+self.op('Multiply_FloatFloat',self.number_option(options,'d'),number(side*65536/360))
                out.add(bytes_code(b'\x0f')+rotation+call(self.sym('Core.Object.MakeRotator'),component('Pitch'),component('Yaw'),roll_fallback))
                out.unless(bytes_code(b'\x28'),end)
                out.mark(end+'hasRear')
                roll_rear=bytes_code(b'\x38\x44')+self.op('Multiply_FloatFloat',self.number_option(options,'dr'),number(side*65536/360))
                out.add(bytes_code(b'\x0f')+rotation+call(self.sym('Core.Object.MakeRotator'),component('Pitch'),component('Yaw'),roll_rear))
            out.mark(end)
        # Apply live wheel size (X/Z), wheel width (Y), and spacing offset (Y)
        # on SkeletalMeshComponent.Attachments[idx].RelativeScale / RelativeLocation
        # instead of PrimitiveComponent.Scale3D / Translation. Rocket League stores
        # each car body's stock wheel dimensions in PrimitiveComponent.Scale3D and
        # Translation (e.g. Fennec's Scale3D != 1.0), whereas Attachment.RelativeScale
        # is stock (1,1,1) and RelativeLocation is stock (0,0,0) on every car body.
        wheels=self.member(mesh,'CarMeshComponentBase_TA.WheelMeshes')
        attachments=self.member(mesh,'Engine.SkeletalMeshComponent.Attachments')
        out.unless(self.op('EqualEqual_StrStr',self.option(options,'ws'),self.text('')),'stanceScaleReady')
        out.unless(bytes_code(b'\x28'),'stanceDone')
        out.mark('stanceScaleReady')
        scale_vec=call(self.sym('Core.Object.MakeVector'),self.number_option(options,'ws'),self.number_option(options,'ww'),self.number_option(options,'ws'))
        offset_vec=call(self.sym('Core.Object.MakeVector'),number(0.0),self.number_option(options,'wo'),number(0.0))
        comp_key=bytes_code(b'\x21'+struct.pack('<ii',self.names['Component'],0))
        att_struct=self.sym('Engine.SkeletalMeshComponent.Attachment')
        att_scale_prop=self.sym('Engine.SkeletalMeshComponent.Attachment.RelativeScale')
        att_loc_prop=self.sym('Engine.SkeletalMeshComponent.Attachment.RelativeLocation')
        for i in range(4):
            wlabel='stanceWheel'+str(i)
            out.unless(self.op('Less_IntInt',integer(i),bytes_code(b'\x57\x01')+wheels),wlabel)
            wheel=bytes_code(b'\x57\x00\x00')+integer(i)+wheels
            out.unless(self.op('NotEqual_ObjectObject',wheel,self.null),wlabel)
            find_args=comp_key+wheel+bytes_code(b'\x16')
            find_idx=bytes_code(b'\x57\x05')+attachments+bytes_code(b'\x00'+struct.pack('<H',find_args.memory))+find_args
            out.unless(self.op('NotEqual_IntInt',find_idx,integer(-1)),wlabel)
            att=bytes_code(b'\x57\x00\x00')+find_idx+attachments
            rel_scale=ref(0x35,att_scale_prop)+Code(struct.pack('<i',att_struct),8)+bytes_code(b'\x00\x01')+att
            rel_loc=ref(0x35,att_loc_prop)+Code(struct.pack('<i',att_struct),8)+bytes_code(b'\x00\x01')+att
            out.add(bytes_code(b'\x0f')+rel_scale+scale_vec)
            out.add(bytes_code(b'\x0f')+rel_loc+offset_vec)
            out.mark(wlabel)
        out.mark('stanceDone')
        out.add(self.invoke(mesh,'Engine.SkeletalMeshComponent.ForceSkelUpdate'))
        out.mark('camberDone')

    def arena(self,out,options):
        """Update in-memory team/arena color archetypes live without touching disk."""
        import rl_upk_editor as editor
        sym,member,invoke,op=self.sym,self.member,self.invoke,self.op
        def linear(rgba):
            return call(sym('Core.Object.MakeLinearColor'),*(number(float(v)) for v in rgba))
        def read_rgba_list(path,prop_name,count=3):
            exp=self.p.exports[sym(path)-1];raw=self.p.object_data(exp)
            props={f.name:f for f in editor.parse_serialized_properties(self.p,exp,None)}
            prop=props[prop_name]
            return [struct.unpack_from('<ffff',raw,prop.value_offset+4+i*16) for i in range(count)]
        def read_rgba(path,prop_name):
            exp=self.p.exports[sym(path)-1];raw=self.p.object_data(exp)
            props={f.name:f for f in editor.parse_serialized_properties(self.p,exp,None)}
            return struct.unpack_from('<ffff',raw,props[prop_name].value_offset)
        def read_car_default(path):
            exp=self.p.exports[sym(path)-1];raw=self.p.object_data(exp)
            props={f.name:f for f in editor.parse_serialized_properties(self.p,exp,None)}
            default_id=struct.unpack_from('<i',raw,props['DefaultId'].value_offset)[0]
            color=struct.unpack_from('<ffff',raw,props['Colors'].value_offset+4+default_id*16)
            return default_id,color
        def set_arr(obj_expr,prop_path,idx,val_expr):
            arr=member(obj_expr,prop_path)
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(idx)+arr+val_expr)
        def set_prop(obj_expr,prop_path,val_expr):
            out.add(bytes_code(b'\x0f')+member(obj_expr,prop_path)+val_expr)
        def class_default(cls_name,prop_name):
            # Stock EX_ClassContext (0x12) + EX_DefaultVariable (0x02) avoids
            # referencing archetype/texture exports directly via 0x20 inside
            # GFxShell_TA (which broke ULinkerLoad preload ordering at startup).
            prop=sym(prop_name);body=ref(0x02,prop)
            return value(bytes_code(b'\x12\x00')+ref(0x20,sym(cls_name))+Code(struct.pack('<HiB',body.memory,prop,0),11)+body)
        teams=('Archetypes.Teams.Team0','Archetypes.Teams.Team1')
        lookups=('CustomColors.Team1_ColorLookup','CustomColors.Team2_ColorLookup')
        carsets=('CarColors.BlueTeamV3','CarColors.OrangeTeamV3')
        blue_id,blue_stock_car=read_car_default(carsets[0])
        orange_id,orange_stock_car=read_car_default(carsets[1])
        stock=[
            dict(
                default=read_rgba_list(teams[0],'DefaultColorList'),
                font=read_rgba(teams[0],'FontColor'),
                cb=read_rgba_list(teams[0],'ColorBlindColorList'),
                cb_font=read_rgba(teams[0],'ColorBlindFontColor'),
                lookup=read_rgba_list(lookups[0],'PixelColorList'),
                car_id=blue_id,car=blue_stock_car,
            ),
            dict(
                default=read_rgba_list(teams[1],'DefaultColorList'),
                font=read_rgba(teams[1],'FontColor'),
                cb=read_rgba_list(teams[1],'ColorBlindColorList'),
                cb_font=read_rgba(teams[1],'ColorBlindFontColor'),
                lookup=read_rgba_list(lookups[1],'PixelColorList'),
                car_id=orange_id,car=orange_stock_car,
            ),
        ]
        team_list=class_default('GameData_TA','GameData_TA.TeamArchetypes')
        global_lookup=class_default('GameData_TA','GameData_TA.GlobalLookupTexture')
        def apply_team(ti,custom,c_expr,s,tag):
            skip_team=f'arena_{tag}_t{ti}'
            out.unless(op('Less_IntInt',integer(ti),bytes_code(b'\x57\x01')+team_list),skip_team)
            team=bytes_code(b'\x57\x00\x00')+integer(ti)+team_list
            out.unless(op('NotEqual_ObjectObject',team,self.null),skip_team)
            for j in range(3):
                set_arr(team,'Team_TA.DefaultColorList',j,c_expr if custom else linear(s['default'][j]))
                set_arr(team,'Team_TA.ColorBlindColorList',j,c_expr if custom else linear(s['cb'][j]))
            set_prop(team,'Team_TA.FontColor',c_expr if custom else linear(s['font']))
            set_prop(team,'Team_TA.ColorBlindFontColor',c_expr if custom else linear(s['cb_font']))
            lookup=member(team,'Team_TA.TeamScriptedTexture')
            skip_lookup=f'arena_{tag}_l{ti}'
            out.unless(op('NotEqual_ObjectObject',lookup,self.null),skip_lookup)
            for j in range(3):
                set_arr(lookup,'TeamColorScriptedTexture_TA.PixelColorList',j,c_expr if custom else linear(s['lookup'][j]))
            out.add(invoke(lookup,'TeamColorScriptedTexture_TA.SetColorsArray',member(team,'Team_TA.DefaultColorList'),bytes_code(b'\x28')))
            out.mark(skip_lookup)
            # Push live global stadium shader parameters and GlobalLookupTexture
            # immediately (matches GameData_TA.SetGlobalTeamColors) so the open
            # lobby arena updates right away, not only in the next match.
            out.add(invoke(team,'Team_TA.UpdateGameShaderParamColors',integer(ti),member(team,'Team_TA.DefaultColorList')))
            skip_global=f'arena_{tag}_g{ti}'
            out.unless(op('NotEqual_ObjectObject',global_lookup,self.null),skip_global)
            c0=c_expr if custom else linear(s['default'][0])
            c1=c_expr if custom else linear(s['default'][1])
            out.add(invoke(global_lookup,'GlobalLookupTexture_TA.SetTeamColors',integer(ti),c0,c1))
            out.mark(skip_global)
            carset=member(team,'Team_TA.CarColorSet')
            skip_car=f'arena_{tag}_c{ti}'
            out.unless(op('NotEqual_ObjectObject',carset,self.null),skip_car)
            set_arr(carset,'ProjectX.ColorPalette_X.Colors',s['car_id'],c_expr if custom else linear(s['car']))
            out.mark(skip_car)
            out.mark(skip_team)
        # Custom arena colors (a=1)
        out.unless(op('EqualEqual_StrStr',self.option(options,'a'),self.text('1')),'arenaCheckOff')
        team_colors=(
            call(sym('Core.Object.MakeLinearColor'),*[self.number_option(options,k) for k in ('abr','abg','abb')],number(1.)),
            call(sym('Core.Object.MakeLinearColor'),*[self.number_option(options,k) for k in ('aor','aog','aob')],number(1.)),
        )
        for ti in (0,1):
            apply_team(ti,True,team_colors[ti],stock[ti],'on')
        out.unless(bytes_code(b'\x28'),'arenaDone')
        out.mark('arenaCheckOff')
        out.unless(op('EqualEqual_StrStr',self.option(options,'a'),self.text('0')),'arenaDone')
        for ti in (0,1):
            apply_team(ti,False,None,stock[ti],'off')
        out.mark('arenaDone')

    def flip_reset(self,out,options,scratch):
        """Update FX_FlipReset.FlipReset_P.ParticleModuleColor.StartColor.LookupTable live."""
        import rl_upk_editor as editor
        if 'FX_FlipReset.FlipReset_P' not in self.symbols or 'Core.Object.RawDistribution.LookupTable' not in self.symbols:
            return
        sym,member,op,null=self.sym,self.member,self.op,self.null
        ps_exp=self.p.exports[sym('FX_FlipReset.FlipReset_P')-1]
        ps_raw=self.p.object_data(ps_exp)
        ps_props={f.name:f for f in editor.parse_serialized_properties(self.p,ps_exp,None)}
        em0=struct.unpack_from('<i',ps_raw,ps_props['Emitters'].value_offset+4)[0]
        em_raw=self.p.object_data(self.p.exports[em0-1])
        em_props={f.name:f for f in editor.parse_serialized_properties(self.p,self.p.exports[em0-1],None)}
        lod0=struct.unpack_from('<i',em_raw,em_props['LODLevels'].value_offset+4)[0]
        lod_raw=self.p.object_data(self.p.exports[lod0-1])
        lod_props={f.name:f for f in editor.parse_serialized_properties(self.p,self.p.exports[lod0-1],None)}
        mods_p=lod_props['Modules']
        mcnt=struct.unpack_from('<i',lod_raw,mods_p.value_offset)[0]
        mod_idx=None;pmc_export=None
        for j in range(mcnt):
            mid=struct.unpack_from('<i',lod_raw,mods_p.value_offset+4+j*4)[0]
            if mid>0 and self.p.export_class_name(self.p.exports[mid-1])=='ParticleModuleColor':
                mod_idx=j;pmc_export=self.p.exports[mid-1];break
        if mod_idx is None:return
        pmc_raw=self.p.object_data(pmc_export)
        pmc_props={f.name:f for f in editor.parse_serialized_properties(self.p,pmc_export,None)}
        _,inner,ok=editor._try_parse_property_stream(self.p,pmc_raw,pmc_props['StartColor'].value_offset)
        lt_prop=next((ip for ip in inner if ip.name=='LookupTable'),None)
        if not ok or lt_prop is None:return
        lt_cnt=struct.unpack_from('<i',pmc_raw,lt_prop.value_offset)[0]
        if lt_cnt<8:return
        stock_vals=struct.unpack_from('<8f',pmc_raw,lt_prop.value_offset+4)

        f_opt=self.option(options,'f')
        out.unless(op('EqualEqual_StrStr',f_opt,self.text('1')),'frCheckOff')
        out.unless(bytes_code(b'\x28'),'frLoad')
        out.mark('frCheckOff')
        out.unless(op('EqualEqual_StrStr',f_opt,self.text('0')),'frDone')
        out.mark('frLoad')
        out.add(bytes_code(b'\x0f')+scratch+call(sym('Core.Object.DynamicLoadObject'),
                self.text('FX_FlipReset.FlipReset_P'),ref(0x20,sym('Engine.ParticleSystem')),bytes_code(b'\x27')))
        ps=ref(0x2e,sym('Engine.ParticleSystem'))+scratch
        out.unless(op('NotEqual_ObjectObject',ps,null),'frDone')
        emitters=member(ps,'Engine.ParticleSystem.Emitters')
        out.unless(op('Less_IntInt',integer(0),bytes_code(b'\x57\x01')+emitters),'frDone')
        out.add(bytes_code(b'\x0f')+scratch+bytes_code(b'\x57\x00\x00')+integer(0)+emitters)
        em=ref(0x2e,sym('Engine.ParticleEmitter'))+scratch
        out.unless(op('NotEqual_ObjectObject',em,null),'frDone')
        lods=member(em,'Engine.ParticleEmitter.LODLevels')
        out.unless(op('Less_IntInt',integer(0),bytes_code(b'\x57\x01')+lods),'frDone')
        out.add(bytes_code(b'\x0f')+scratch+bytes_code(b'\x57\x00\x00')+integer(0)+lods)
        lod=ref(0x2e,sym('Engine.ParticleLODLevel'))+scratch
        out.unless(op('NotEqual_ObjectObject',lod,null),'frDone')
        mods=member(lod,'Engine.ParticleLODLevel.Modules')
        out.unless(op('Less_IntInt',integer(mod_idx),bytes_code(b'\x57\x01')+mods),'frDone')
        out.add(bytes_code(b'\x0f')+scratch+bytes_code(b'\x57\x00\x00')+integer(mod_idx)+mods)
        pmc=ref(0x2e,sym('Engine.ParticleModuleColor'))+scratch
        out.unless(op('NotEqual_ObjectObject',pmc,null),'frDone')
        start_color=member(pmc,'Engine.ParticleModuleColor.StartColor')
        lookup=ref(0x35,sym('Core.Object.RawDistribution.LookupTable'))+Code(struct.pack('<i',sym('Core.Object.RawDistribution'))+b'\x00\x01',10)+start_color
        out.unless(op('Less_IntInt',integer(7),bytes_code(b'\x57\x01')+lookup),'frDone')
        out.unless(op('EqualEqual_StrStr',f_opt,self.text('1')),'frRestore')
        for idx,key in enumerate(('fn','fx','fr','fg','fb','fr','fg','fb')):
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(idx)+lookup+self.number_option(options,key))
        out.unless(bytes_code(b'\x28'),'frDone')
        out.mark('frRestore')
        for idx,val in enumerate(stock_vals):
            out.add(bytes_code(b'\x0f')+bytes_code(b'\x57\x00\x00')+integer(idx)+lookup+number(float(val)))
        out.mark('frDone')

    def demo_smoke(self,out,options):
        """Toggle ALL Vehicle_Shared.FX.Demolished_New_PS smoke/sparks/debris/flash/BOOM emitters & Demolition HUD banner live."""
        import rl_upk_editor as editor
        if 'Vehicle_Shared.FX.Demolished_New_PS' not in self.symbols or 'Engine.ParticleLODLevel.bEnabled' not in self.symbols:
            return
        sym,member,op,null=self.sym,self.member,self.op,self.null
        ps_exp=self.p.exports[sym('Vehicle_Shared.FX.Demolished_New_PS')-1]
        ps_raw=self.p.object_data(ps_exp)
        ps_props={f.name:f for f in editor.parse_serialized_properties(self.p,ps_exp,None)}
        ep=ps_props['Emitters']
        ecnt=struct.unpack_from('<i',ps_raw,ep.value_offset)[0]
        smoke_indices=[];boom_indices=[]
        for k in range(ecnt):
            em_idx=struct.unpack_from('<i',ps_raw,ep.value_offset+4+k*4)[0]
            if em_idx<=0:continue
            em_exp=self.p.exports[em_idx-1];em_raw=self.p.object_data(em_exp)
            em_props={f.name:f for f in editor.parse_serialized_properties(self.p,em_exp,None)}
            ename=self.p.resolve_name(editor.FNameRef(*struct.unpack_from('<ii',em_raw,em_props['EmitterName'].value_offset))) if 'EmitterName' in em_props else ''
            if ename=='Text':boom_indices.append(k)
            else:smoke_indices.append(k)
        benabled_prop=sym('Engine.ParticleLODLevel.bEnabled')
        ps=ref(0x2e,sym('Engine.ParticleSystem'))+call(sym('Core.Object.DynamicLoadObject'),
                self.text('Vehicle_Shared.FX.Demolished_New_PS'),ref(0x20,sym('Engine.ParticleSystem')),bytes_code(b'\x27'))
        emitters=member(ps,'Engine.ParticleSystem.Emitters')
        def toggle_group(tag,key,indices):
            if not indices:return
            k_opt=self.option(options,key)
            out.unless(op('EqualEqual_StrStr',k_opt,self.text('1')),tag+'CheckOff')
            out.jump(tag+'Run')
            out.mark(tag+'CheckOff')
            out.unless(op('EqualEqual_StrStr',k_opt,self.text('0')),tag+'Done')
            out.mark(tag+'Run')
            for em_slot in indices:
                skip=f'{tag}E{em_slot}'
                out.unless(op('Less_IntInt',integer(em_slot),bytes_code(b'\x57\x01')+emitters),skip)
                em=ref(0x2e,sym('Engine.ParticleEmitter'))+bytes_code(b'\x57\x00\x00')+integer(em_slot)+emitters
                lods=member(em,'Engine.ParticleEmitter.LODLevels')
                out.unless(op('Less_IntInt',integer(0),bytes_code(b'\x57\x01')+lods),skip)
                lod=ref(0x2e,sym('Engine.ParticleLODLevel'))+bytes_code(b'\x57\x00\x00')+integer(0)+lods
                dest=value(context(lod,bytes_code(b'\x2d')+ref(1,benabled_prop),benabled_prop))
                out.unless(op('EqualEqual_StrStr',k_opt,self.text('1')),skip+'Show')
                out.add(bytes_code(b'\x14')+dest+bytes_code(b'\x28'))
                out.jump(skip)
                out.mark(skip+'Show')
                out.add(bytes_code(b'\x14')+dest+bytes_code(b'\x27'))
                out.mark(skip)
            out.mark(tag+'Done')
        toggle_group('dsSmoke','ds',smoke_indices)
        toggle_group('dsBoom','db',boom_indices)
        # Also suppress the "DEMOLITION" / "EXTERMINATION" HUD popup banner when Hide Demo Smoke or Hide BOOM! Text is enabled.
        if 'StatEvent_TA' in self.symbols and 'StatEvent_TA.bShowOnHUD' in self.symbols:
            show_prop=sym('StatEvent_TA.bShowOnHUD')
            for si,spath in enumerate(('TAGame.StatEvents.Events.Demolish','TAGame.StatEvents.Events.Demolition')):
                sl=f'dsHud{si}'
                se=ref(0x2e,sym('StatEvent_TA'))+call(sym('Core.Object.DynamicLoadObject'),
                        self.text(spath),ref(0x20,sym('StatEvent_TA')),bytes_code(b'\x27'))
                out.unless(op('NotEqual_ObjectObject',se,null),sl)
                sdest=value(context(se,bytes_code(b'\x2d')+ref(1,show_prop),show_prop))
                out.unless(op('EqualEqual_StrStr',self.option(options,'ds'),self.text('1')),sl+'ChkB')
                out.jump(sl+'Hide')
                out.mark(sl+'ChkB')
                out.unless(op('EqualEqual_StrStr',self.option(options,'db'),self.text('1')),sl+'Show')
                out.mark(sl+'Hide')
                out.add(bytes_code(b'\x14')+sdest+bytes_code(b'\x28'))
                out.jump(sl)
                out.mark(sl+'Show')
                out.add(bytes_code(b'\x14')+sdest+bytes_code(b'\x27'))
                out.mark(sl)


def _rainbow_template(p,symbols,channels=('RimColor','CustomColor','PaintColor'),template_name='RSWheelTrimCurve',exclude=()):
    """Build one normalized [0..1] rainbow MITV template in a free reserved slot."""
    import rl_upk_editor as editor
    ni={n.name:n.index for n in p.names}
    def fn(n):return struct.pack('<ii',ni[n],0)
    def prop(n,t,data,extra=b''):return fn(n)+fn(t)+struct.pack('<ii',len(data),0)+extra+data
    def boolean(n):return fn(n)+fn('BoolProperty')+struct.pack('<iiB',0,0,1)
    # 7-stop HSV rainbow normalized over [0.0, 1.0]; SetDuration(period) scales speed live.
    points=[]
    for i in range(7):
        rgb=colorsys.hsv_to_rgb((i%6)/6.0,1.0,1.0)
        point=prop('InVal','FloatProperty',struct.pack('<f',i/6.0))
        point+=prop('OutVal','StructProperty',struct.pack('<fff',*rgb),fn('Vector'))
        for name in ('ArriveTangent','LeaveTangent'):
            point+=prop(name,'StructProperty',struct.pack('<fff',0,0,0),fn('Vector'))
        point+=prop('InterpMode','ByteProperty',fn('CIM_Linear'),fn('EInterpCurveMode'))+fn('None')
        points.append(point)
    curve_data=prop('Points','ArrayProperty',struct.pack('<i',len(points))+b''.join(points))+fn('None')
    params=[]
    for channel in channels:
        item=(prop('ParameterName','NameProperty',fn(channel))+boolean('bLoop')+boolean('bAutoActivate')
              +boolean('bNormalizeTime')+prop('CycleTime','FloatProperty',struct.pack('<f',1.0))
              +prop('ParameterValueCurve','StructProperty',curve_data,fn('InterpCurveVector'))+fn('None'))
        params.append(item)
    # Avoid underglow's 3 reserved slots (122139..122141) and any already-claimed slot.
    reserved={122139,122140,122141}|set(exclude)
    def is_free(i):
        if i in reserved or not 1<=i<=len(p.exports):return False
        e=p.exports[i-1]
        return (e.class_index==e.super_index==e.outer_index==e.archetype_index==0 and
                e.serial_size==e.serial_offset==e.object_flags==0 and not e.net_objects and
                p.resolve_name(e.object_name)=='None' and struct.pack('<i',i) not in p.file_bytes)
    template=next((i for i in range(min(122138,len(p.exports)),max(0,min(122138,len(p.exports))-64),-1) if is_free(i)),None)
    if template is None:
        template=next((i for i in range(len(p.exports),0,-1) if is_free(i)),None)
    if template is None:raise ValueError('No unused template slot for live rainbow trim.')
    e=p.exports[template-1]
    e.class_index=symbols['Engine.MaterialInstanceTimeVarying']
    e.archetype_index=symbols['Engine.Default__MaterialInstanceTimeVarying']
    e.object_name=editor.FNameRef(ni[template_name],-1)
    donor_flags=next(x.object_flags for x in p.exports if p.export_class_name(x)=='MaterialInstanceConstant' and x.serial_size>12)
    e.object_flags=donor_flags
    data=struct.pack('<i',-1)+prop('VectorParameterValues','ArrayProperty',struct.pack('<i',len(params))+b''.join(params))+fn('None')
    return template,data



def preview_chain(b):
    sym,member,invoke=b.sym,b.member,b.invoke
    world=call(sym('Engine.WorldInfo.GetWorldInfo'))
    menu=ref(0x2e,sym('GameInfo_GFxMenu_TA'))+member(world,'Engine.WorldInfo.Game')
    controller=invoke(world,'Engine.Actor.GetALocalPlayerController')
    local=ref(0x2e,sym('Engine.LocalPlayer'))+member(controller,'Engine.PlayerController.Player')
    previews=member(menu,'GameInfo_GFxMenu_TA.CarPreviewSet')
    car=invoke(previews,'CarPreviewSet_TA.GetPlayerCarPreviewActor',local)
    mesh=member(car,'CarPreviewActor_TA.CarMesh')
    return menu,controller,local,previews,car,mesh


def script(p,operators,bootstrap=''):
    b=Builder(p,operators,bootstrap);sym=b.sym;op=b.op;member=b.member;invoke=b.invoke;text=b.text;null=b.null
    param=p.object_data(p.exports[sym('CarPreviewSet_TA.GetPlayerCarPreviewActor.P')-1])
    if p.resolve_object_path(struct.unpack_from('<i',param,len(param)-12)[0])!='Engine.LocalPlayer':raise ValueError('Unsupported preview player contract')
    arg=ref(0x2b,sym('GFxShell_TA.ReplaceHtmlEntities.Text'))
    menu,controller,local,previews,car,mesh=preview_chain(b)
    out=Script();out.unless(op('EqualEqual_StrStr',op('Left',arg,integer(len(ABI))),text(ABI)),'stock')
    for obj in (menu,controller,local,previews,car,mesh,member(mesh,'Engine.SkeletalMeshComponent.SkeletalMesh'),member(mesh,'CarMeshComponentBase_TA.WheelAsset')):out.unless(op('NotEqual_ObjectObject',obj,null),'deferred')
    out.unless(op('EqualEqual_StrStr',arg,text(ABI+'probe')),'apply')
    token=op('Concat_StrStr',text('RSLOOK3:ready:'),invoke(mesh,'Core.Object.GetPathName'))
    for obj in (member(mesh,'Engine.SkeletalMeshComponent.SkeletalMesh'),member(mesh,'CarMeshComponentBase_TA.WheelAsset')):
        token=op('Concat_StrStr',op('Concat_StrStr',token,text('|')),invoke(obj,'Core.Object.GetPathName'))
    out.add(bytes_code(b'\x04')+token);out.mark('apply')
    saved=b.saved();out.unless(op('NotEqual_ObjectObject',saved,null),'deferred')
    # This is the only write to the in-game settings snapshot. It sits after
    # the menu guard; queued desktop edits cannot change a match's look.
    options=op('Mid',arg,integer(len(ABI)),integer(2048))
    out.add(invoke(saved,'UISavedValues_TA.Set',b.name(b.key),options))
    out.unless(op('EqualEqual_StrStr',b.option(options,'reset'),text('1')),'paint')
    out.add(call(sym('CarMeshComponentBase_TA.ResetMaterials'),mesh))
    wheels=member(mesh,'CarMeshComponentBase_TA.WheelMeshes')
    for i in range(4):
        out.unless(op('Less_IntInt',integer(i),bytes_code(b'\x57\x01')+wheels),'resetwheel'+str(i))
        wheel=bytes_code(b'\x57\x00\x00')+integer(i)+wheels
        out.unless(op('NotEqual_ObjectObject',wheel,null),'resetwheel'+str(i))
        out.add(call(sym('CarMeshComponentBase_TA.ResetMaterials'),wheel));out.mark('resetwheel'+str(i))
    out.mark('paint');out.add(invoke(mesh,'CarMeshComponentBase_TA.ApplyPaintSettings'))
    # Apply the command directly to the resolved preview. A stock paint
    # refresh may overwrite overrides, so finish the edit after that refresh.
    def tint(target,keys,channels):
        color=call(sym('Core.Object.MakeLinearColor'),*[b.number_option(options,k) for k in keys],number(1.))
        for channel in channels:
            out.add(invoke(target,'Engine.MeshComponent.SetLinearColorParameter',b.name(channel),color))
    out.unless(op('EqualEqual_StrStr',b.option(options,'h'),text('1')),'previewCarTrim')
    tint(mesh,('hr','hg','hb'),('HeadlightColor',))
    out.mark('previewCarTrim')
    out.unless(op('EqualEqual_StrStr',b.option(options,'ct'),text('1')),'previewTrim')
    tint(mesh,('ctr','ctg','ctb'),('TrimColor','PaintColor'))
    out.mark('previewTrim')
    out.unless(op('EqualEqual_StrStr',b.option(options,'w'),text('1')),'previewCamber')
    wcolor=call(sym('Core.Object.MakeLinearColor'),*[b.number_option(options,k) for k in ('wr','wg','wb')],number(1.))
    for i in range(4):
        label='tintedWheel'+str(i)
        out.unless(op('Less_IntInt',integer(i),bytes_code(b'\x57\x01')+wheels),label)
        wheel=bytes_code(b'\x57\x00\x00')+integer(i)+wheels
        out.unless(op('NotEqual_ObjectObject',wheel,null),label)
        out.unless(op('Less_IntInt',integer(0),invoke(wheel,'Engine.MeshComponent.GetNumElements')),label)
        wmic=ref(0x2e,sym('Engine.MaterialInstanceConstant'))+invoke(wheel,'Engine.MeshComponent.ConditionalCreateMIC',integer(0))
        out.unless(op('NotEqual_ObjectObject',wmic,null),label)
        for channel in ('RimColor','CustomColor'):
            out.add(b.virtual(wmic,'SetVectorParameterValue',b.name(channel),wcolor))
        out.mark(label)
    out.mark('previewCamber');b.camber(out,mesh,options)
    b.arena(out,options)
    # Live boost color preview update (calls safe HandleUpdatedPaintSettings(None); never SetAttachmentActor)
    out.unless(op('EqualEqual_StrStr',b.option(options,'bc'),text('1')),'previewBoostCheckRb')
    out.jump('previewBoostRun')
    out.mark('previewBoostCheckRb')
    out.unless(op('EqualEqual_StrStr',b.option(options,'bc'),text('2')),'previewBoostDone')
    out.mark('previewBoostRun')
    pbfx=ref(0x2e,sym('FXActor_Boost_TA'))+member(car,'CarPreviewActor_TA.BoostFX')
    out.unless(op('NotEqual_ObjectObject',pbfx,null),'previewBoostDone')
    out.add(invoke(pbfx,'FXActor_Boost_TA.HandleUpdatedPaintSettings',null))
    out.mark('previewBoostDone')
    # Record what the engine resolved during a real edit. Acknowledging the
    # request alone gives no evidence about the rendered component.
    def trace(label,expr):
        out.add(native(operators['LogInternal'],op('Concat_StrStr',text('RSPreview '+label+' '),expr),bytes_code(b'\x48'),bytes_code(b'\x48')))
    trace('target',invoke(mesh,'Core.Object.GetPathName'))
    trace('snapshot',b.saved_text(saved))
    for key in ('d','h','w','ct'):trace(key,b.option(options,key))
    out.unless(op('Less_IntInt',integer(0),bytes_code(b'\x57\x01')+wheels),'traceDone')
    wheel=bytes_code(b'\x57\x00\x00')+integer(0)+wheels
    out.unless(op('NotEqual_ObjectObject',wheel,null),'traceDone')
    trace('wheel',invoke(wheel,'Core.Object.GetPathName'))
    out.mark('traceDone')
    out.add(bytes_code(b'\x04')+text('RSLOOK3:ok'))
    out.mark('deferred');out.add(bytes_code(b'\x04')+text('RSLOOK3:deferred'))
    out.mark('stock');return out.finish()


def runtime_changes(p,operators,bootstrap=''):
    """Apply the lobby snapshot once during native local-car setup callbacks."""
    from script_validation import validate
    b=Builder(p,operators,bootstrap);sym=b.sym;op=b.op;member=b.member;invoke=b.invoke;null=b.null
    edits={}
    def append(name,out):
        index=sym(name);raw=p.object_data(p.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
        stock=raw[48:48+size]
        if not stock.endswith(b'\x04\x0b\x4c'):raise ValueError('Unsupported appearance initialization callback: '+name)
        out.mark('done');out.add(bytes_code(b'\x04\x0b'))
        code=out.finish(memory-3)
        # Validate with relative branch positions before appending to the
        # stock function. The original return/end marker remains the exit.
        validate(out.finish(),p,operators)
        if memory-3+code.memory>=65536:raise ValueError('Appearance callback exceeds VM jump range')
        new=bytearray(raw[:48]+stock[:-3]+code.data+b'\x4c'+raw[48+size:])
        struct.pack_into('<II',new,40,memory-3+code.memory+1,size-3+len(code.data)+1);edits[index]=bytes(new)
    # Use two existing pointer-sized locals only after the stock body finished.
    # Broaden their reflected class, preserving stack layout and native offsets.
    cache_id=sym('CarMeshComponentBase_TA.ApplyPaintSettings.ForcedAxle')
    mic_id=sym('CarMeshComponentBase_TA.ApplyPaintSettings._0x1')
    for index in (cache_id,mic_id):
        raw=bytearray(p.object_data(p.exports[index-1]))
        if p.export_class_name(p.exports[index-1])!='ObjectProperty' or struct.unpack_from('<i',raw,16)[0]!=1:raise ValueError('Unsupported appearance scratch local')
        struct.pack_into('<i',raw,len(raw)-12,sym('Core.Object'));edits[index]=bytes(raw)
    cache=ref(0x2b,cache_id);scratch=ref(0x2b,mic_id)
    def guard_local(out):
        out.unless(bytes_code(b'\x2d')+ref(1,sym('CarMeshComponentBase_TA.bLocalPlayer')),'checkPreview')
        out.unless(bytes_code(b'\x28'),'localReady')
        out.mark('checkPreview')
        menu,controller,local,previews,car,preview_mesh=preview_chain(b)
        for obj in (menu,controller,local,previews,car):
            out.unless(op('NotEqual_ObjectObject',obj,null),'done')
        out.unless(op('EqualEqual_ObjectObject',preview_mesh,b.self_),'done')
        out.mark('localReady')
    out=Script();mesh=b.self_
    guard_local(out)
    out.add(bytes_code(b'\x0f')+cache+b.saved())
    out.unless(op('NotEqual_ObjectObject',cache,null),'done')
    saved=ref(0x2e,sym('UISavedValues_TA'))+cache
    current=b.saved_text(saved)
    # A key derived from the launch settings prevents an older session's
    # snapshot overriding preferences changed while the game was closed.
    # Seed this launch's key once, using the settings compiled at preparation.
    out.unless(op('EqualEqual_StrStr',op('Left',current,integer(1)),b.text('?')),'initial')
    out.unless(bytes_code(b'\x28'),'haveSettings');out.mark('initial')
    out.add(invoke(saved,'UISavedValues_TA.Set',b.name(b.key),b.text(b.initial)))
    out.mark('haveSettings')
    mic=ref(0x2e,sym('Engine.MaterialInstanceConstant'))+scratch
    def materials(target,channels,keys,label,count):
        color=call(sym('Core.Object.MakeLinearColor'),*[b.number_option(current,k) for k in keys],number(1.))
        for i in range(count):
            out.unless(op('Less_IntInt',integer(i),invoke(target,'Engine.MeshComponent.GetNumElements')),label+str(i))
            out.add(bytes_code(b'\x0f')+scratch+invoke(target,'Engine.MeshComponent.ConditionalCreateMIC',integer(i)))
            out.unless(op('NotEqual_ObjectObject',mic,null),label+str(i))
            out.unless(op('NotEqual_ObjectObject',member(mic,'Core.Object.Outer'),target),label+'owned'+str(i))
            out.add(bytes_code(b'\x0f')+scratch+invoke(target,'Engine.MeshComponent.CreateAndSetMaterialInstanceConstant',integer(i)))
            out.mark(label+'owned'+str(i))
            out.unless(op('NotEqual_ObjectObject',mic,null),label+str(i))
            out.unless(op('EqualEqual_ObjectObject',member(mic,'Core.Object.Outer'),target),label+str(i))
            for channel in channels:out.add(b.virtual(mic,'SetVectorParameterValue',b.name(channel),color))
            if channels==('HeadlightColor',):
                # Apply HeadlightBrightness across all body MICs rather than only
                # MasterChassis_MAT so cars with custom chassis shaders (e.g.
                # Fennec's MAT_Chassis_Grain) also light up; shaders without
                # HeadlightBrightness ignore the parameter.
                out.add(invoke(mic,'Engine.MaterialInstanceConstant.SetFloatParameter',b.name('HeadlightBrightness'),number(64.)))
            out.mark(label+str(i))
    template_id,template_data=_rainbow_template(p,b.symbols,channels=('RimColor','CustomColor'))
    edits[template_id]=template_data
    car_template_id,car_template_data=_rainbow_template(
        p,b.symbols,channels=('TrimColor','PaintColor'),template_name='RSCarTrimCurve',exclude=(template_id,))
    edits[car_template_id]=car_template_data
    mitv_field='Engine.MaterialInstanceTimeVarying.VectorParameterValues'
    template_values=member(ref(0x20,template_id),mitv_field)
    car_template_values=member(ref(0x20,car_template_id),mitv_field)
    mitv=ref(0x2e,sym('Engine.MaterialInstanceTimeVarying'))+scratch
    out.unless(op('EqualEqual_StrStr',b.option(current,'h'),b.text('1')),'carTrim')
    materials(mesh,('HeadlightColor',),('hr','hg','hb'),'head',8)
    out.mark('carTrim')
    out.unless(op('EqualEqual_StrStr',b.option(current,'ct'),b.text('1')),'carTrimRainbow')
    materials(mesh,('TrimColor','PaintColor'),('ctr','ctg','ctb'),'ctrim',8)
    out.unless(bytes_code(b'\x28'),'trim')
    out.mark('carTrimRainbow')
    out.unless(op('EqualEqual_StrStr',b.option(current,'ct'),b.text('2')),'trim')
    ct_period_expr=b.number_option(current,'ctp')
    for mslot in range(8):
        clabel='rctrim_'+str(mslot)
        out.unless(op('Less_IntInt',integer(mslot),invoke(mesh,'Engine.MeshComponent.GetNumElements')),clabel)
        out.add(bytes_code(b'\x0f')+scratch+invoke(mesh,'Engine.MeshComponent.CreateAndSetMaterialInstanceTimeVarying',integer(mslot)))
        out.unless(op('NotEqual_ObjectObject',mitv,null),clabel)
        out.add(bytes_code(b'\x0f')+member(mitv,mitv_field)+car_template_values)
        out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetDuration',ct_period_expr))
        for slot_idx,channel in enumerate(('TrimColor','PaintColor')):
            entry=bytes_code(b'\x57\x00\x00')+integer(slot_idx)+car_template_values
            prop_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve')
            struct_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime')
            curve_expr=ref(0x35,prop_id)+Code(struct.pack('<i',struct_id)+b'\x00\x00',10)+entry
            cname=bytes_code(b'\x21'+struct.pack('<ii',b.names[channel],0))
            out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetVectorCurveParameterValue',cname,curve_expr))
            mitv_entry=bytes_code(b'\x57\x00\x00')+integer(slot_idx)+member(mitv,mitv_field)
            cycle_prop=sym('Engine.MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime')
            base_struct=sym('Engine.MaterialInstanceTimeVarying.ParameterValueOverTime')
            cycle_lval=ref(0x35,cycle_prop)+Code(struct.pack('<i',base_struct)+b'\x00\x01',10)+mitv_entry
            out.add(bytes_code(b'\x0f')+cycle_lval+ct_period_expr)
            out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetVectorStartTime',cname,number(0.0)))
        out.mark(clabel)
    out.mark('trim')
    wheels=member(mesh,'CarMeshComponentBase_TA.WheelMeshes')
    out.unless(op('EqualEqual_StrStr',b.option(current,'w'),b.text('1')),'trimRainbow')
    for i in range(4):
        out.unless(op('Less_IntInt',integer(i),bytes_code(b'\x57\x01')+wheels),'wheel'+str(i))
        wheel=bytes_code(b'\x57\x00\x00')+integer(i)+wheels
        out.unless(op('NotEqual_ObjectObject',wheel,null),'wheel'+str(i))
        # Paint only material slot 0 (rim) with RimColor/CustomColor; slot 1 is the tire tread on multi-material wheels.
        materials(wheel,('RimColor','CustomColor'),('wr','wg','wb'),'rim'+str(i),1)
        out.mark('wheel'+str(i))
    out.unless(bytes_code(b'\x28'),'camber')
    out.mark('trimRainbow')
    out.unless(op('EqualEqual_StrStr',b.option(current,'w'),b.text('2')),'camber')
    period_expr=b.number_option(current,'wp')
    for i in range(4):
        out.unless(op('Less_IntInt',integer(i),bytes_code(b'\x57\x01')+wheels),'rwheel'+str(i))
        wheel=bytes_code(b'\x57\x00\x00')+integer(i)+wheels
        out.unless(op('NotEqual_ObjectObject',wheel,null),'rwheel'+str(i))
        for mslot in range(1):
            rlabel='rrim'+str(i)+'_'+str(mslot)
            out.unless(op('Less_IntInt',integer(mslot),invoke(wheel,'Engine.MeshComponent.GetNumElements')),rlabel)
            out.add(bytes_code(b'\x0f')+scratch+invoke(wheel,'Engine.MeshComponent.CreateAndSetMaterialInstanceTimeVarying',integer(mslot)))
            out.unless(op('NotEqual_ObjectObject',mitv,null),rlabel)
            out.add(bytes_code(b'\x0f')+member(mitv,mitv_field)+template_values)
            out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetDuration',period_expr))
            for slot_idx,channel in enumerate(('RimColor','CustomColor')):
                entry=bytes_code(b'\x57\x00\x00')+integer(slot_idx)+template_values
                prop_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve')
                struct_id=sym('Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime')
                curve_expr=ref(0x35,prop_id)+Code(struct.pack('<i',struct_id)+b'\x00\x00',10)+entry
                cname=bytes_code(b'\x21'+struct.pack('<ii',b.names[channel],0))
                out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetVectorCurveParameterValue',cname,curve_expr))
                # Update CycleTime on the MITV's own VectorParameterValues[slot_idx] so
                # normalized-time curve evaluation scales live when the speed slider moves.
                mitv_entry=bytes_code(b'\x57\x00\x00')+integer(slot_idx)+member(mitv,mitv_field)
                cycle_prop=sym('Engine.MaterialInstanceTimeVarying.ParameterValueOverTime.CycleTime')
                base_struct=sym('Engine.MaterialInstanceTimeVarying.ParameterValueOverTime')
                cycle_lval=ref(0x35,cycle_prop)+Code(struct.pack('<i',base_struct)+b'\x00\x01',10)+mitv_entry
                out.add(bytes_code(b'\x0f')+cycle_lval+period_expr)
                out.add(invoke(mitv,'Engine.MaterialInstanceTimeVarying.SetVectorStartTime',cname,number(0.0)))
            out.mark(rlabel)
        out.mark('rwheel'+str(i))
    out.mark('camber');b.camber(out,mesh,current)
    b.flip_reset(out,current,scratch)
    append('CarMeshComponentBase_TA.ApplyPaintSettings',out)
    out=Script();mesh=b.self_
    guard_local(out)
    saved=b.saved();out.unless(op('NotEqual_ObjectObject',saved,null),'done')
    b.camber(out,mesh,b.saved_text(saved))
    append('CarMeshComponent_TA.InitWheelControls',out)
    # Garage body/wheel changes rebuild the animation tree after paint setup.
    out=Script()
    menu,controller,local,previews,car,mesh=preview_chain(b)
    for obj in (menu,controller,local,previews,car,mesh):
        out.unless(op('NotEqual_ObjectObject',obj,null),'done')
    out.unless(op('EqualEqual_ObjectObject',car,b.self_),'done')
    saved=b.saved();out.unless(op('NotEqual_ObjectObject',saved,null),'done')
    post_cur=b.saved_text(saved)
    out.unless(op('EqualEqual_StrStr',op('Left',post_cur,integer(1)),b.text('?')),'postSeed')
    out.jump('postReady')
    out.mark('postSeed')
    out.add(invoke(saved,'UISavedValues_TA.Set',b.name(b.key),b.text(b.initial)))
    out.mark('postReady')
    b.camber(out,mesh,post_cur)
    append('CarPreviewActor_TA.PostInitAnimTree',out)
    # Possession can arrive after material initialization. Refresh exactly
    # this local player's mesh at that native event, never a frame/tick hook.
    out=Script();controller=member(b.self_,'Vehicle_TA.PlayerController')
    out.unless(op('NotEqual_ObjectObject',controller,null),'done')
    out.unless(invoke(controller,'Engine.Controller.IsLocalPlayerController'),'done')
    mesh=ref(0x2e,sym('CarMeshComponentBase_TA'))+member(b.self_,'Engine.Pawn.Mesh')
    out.unless(op('NotEqual_ObjectObject',mesh,null),'done')
    out.add(invoke(mesh,'CarMeshComponentBase_TA.ApplyPaintSettings'))
    ds_saved=b.saved()
    out.unless(op('NotEqual_ObjectObject',ds_saved,null),'occBoost')
    b.demo_smoke(out,b.saved_text(ds_saved))
    out.mark('occBoost')
    cbcomp=member(b.self_,'Vehicle_TA.BoostComponent')
    out.unless(op('NotEqual_ObjectObject',cbcomp,null),'done')
    cbfx=ref(0x2e,sym('FXActor_Boost_TA'))+member(cbcomp,'CarComponent_TA.FXActor')
    out.unless(op('NotEqual_ObjectObject',cbfx,null),'done')
    out.add(invoke(cbfx,'FXActor_Boost_TA.HandleUpdatedPaintSettings',null))
    append('Car_TA.OnControllerChanged',out)

    # Suppress the "DEMOLISHED" camera/screen overlay when Hide Demo Smoke or Hide BOOM! Text is enabled.
    out=Script()
    cd_saved=b.saved()
    out.unless(op('NotEqual_ObjectObject',cd_saved,null),'done')
    cd_cur=b.saved_text(cd_saved)
    out.unless(op('EqualEqual_StrStr',b.option(cd_cur,'ds'),b.text('1')),'cdChkDb')
    out.jump('cdClear')
    out.mark('cdChkDb')
    out.unless(op('EqualEqual_StrStr',b.option(cd_cur,'db'),b.text('1')),'done')
    out.mark('cdClear')
    out.add(bytes_code(b'\x14')+bytes_code(b'\x2d')+ref(1,sym('Camera_TA.bDemolished'))+bytes_code(b'\x28'))
    append('Camera_TA.Demolished',out)

    # Zero-side-effect attachment loop hosted in FXActor_Boost_TA.CreateBoostMeshMaterials(None).
    # Exact 13-file-byte / 17-mem-byte swap: 'cf' (==) -> 'ce' (!=), target 17 -> mem-3, '04 0b' -> '0b 0b'.
    # Zero stock bytes shifted, zero OutParms, zero 0x38 casts!
    fx_parm_id=sym('FXActor_Boost_TA.CreateBoostMeshMaterials.FXActor')
    raw=bytearray(p.object_data(p.exports[fx_parm_id-1]))
    if p.export_class_name(p.exports[fx_parm_id-1])!='ObjectProperty' or struct.unpack_from('<i',raw,16)[0]!=1:
        raise ValueError('Unsupported boost attachment scratch local')
    struct.pack_into('<i',raw,len(raw)-12,sym('Core.Object'));edits[fx_parm_id]=bytes(raw)
    cb_idx=sym('FXActor_Boost_TA.CreateBoostMeshMaterials')
    cb_raw=p.object_data(p.exports[cb_idx-1]);cb_mem,cb_sz=struct.unpack_from('<II',cb_raw,40)
    cb_stock=cb_raw[48:48+cb_sz]
    expected_head=b'\x07\x11\x00\xcf\x2b'+struct.pack('<i',fx_parm_id)+b'\x2a\x16\x04\x0b'
    if not cb_stock.startswith(expected_head) or not cb_stock.endswith(b'\x04\x0b\x4c'):
        raise ValueError('Unsupported CreateBoostMeshMaterials host signature')
    swapped_head=b'\x07'+struct.pack('<H',cb_mem-3)+b'\xce\x2b'+struct.pack('<i',fx_parm_id)+b'\x2a\x16\x0b\x0b'
    out=Script()
    b.boost_color_attachments(out,ref(0x2b,fx_parm_id),ref(0x2b,sym('FXActor_Boost_TA.CreateBoostMeshMaterials.I')))
    out.mark('done');out.add(bytes_code(b'\x04\x0b'))
    cb_code=out.finish(cb_mem-3)
    validate(out.finish(),p,operators)
    if cb_mem-3+cb_code.memory>=65536:raise ValueError('Boost attachment worker exceeds VM jump range')
    cb_new=bytearray(cb_raw[:48]+swapped_head+cb_stock[len(expected_head):-3]+cb_code.data+b'\x4c'+cb_raw[48+cb_sz:])
    struct.pack_into('<II',cb_new,40,cb_mem-3+cb_code.memory+1,cb_sz-3+len(cb_code.data)+1)
    edits[cb_idx]=bytes(cb_new)

    # Zero-stock-edit boost color controller on FXActor_Boost_TA.HandleUpdatedPaintSettings.
    # Stock already jumps directly to mem-3 when CarMeshComponent == None!
    out=Script()
    out.unless(op('NotEqual_ObjectObject',ref(1,sym('FXActor_Boost_TA.CarPreview')),null),'bcCheckVeh')
    out.jump('bcLocalOk')
    out.mark('bcCheckVeh')
    bveh=ref(1,sym('FXActor_Boost_TA.Vehicle'))
    out.unless(op('NotEqual_ObjectObject',bveh,null),'done')
    bvctrl=member(bveh,'Vehicle_TA.PlayerController')
    out.unless(op('NotEqual_ObjectObject',bvctrl,null),'done')
    out.unless(invoke(bvctrl,'Engine.Controller.IsLocalPlayerController'),'done')
    out.mark('bcLocalOk')
    bc_saved=b.saved()
    out.unless(op('NotEqual_ObjectObject',bc_saved,null),'done')
    bc_cur=b.saved_text(bc_saved)
    out.unless(op('EqualEqual_StrStr',op('Left',bc_cur,integer(1)),b.text('?')),'bcSeed')
    out.jump('bcReady')
    out.mark('bcSeed')
    out.add(invoke(bc_saved,'UISavedValues_TA.Set',b.name(b.key),b.text(b.initial)))
    out.mark('bcReady')
    glow_prop=ref(1,sym('FXActor_Boost_TA.CarBoostGlowColor'))
    out.unless(op('EqualEqual_StrStr',b.option(bc_cur,'bc'),b.text('1')),'bcCheckRb')
    out.add(bytes_code(b'\x0f')+glow_prop+call(sym('Core.Object.MakeLinearColor'),
            b.number_option(bc_cur,'bcr'),b.number_option(bc_cur,'bcg'),b.number_option(bc_cur,'bcb'),number(1.)))
    out.jump('bcApplyColor')
    out.mark('bcCheckRb')
    out.unless(op('EqualEqual_StrStr',b.option(bc_cur,'bc'),b.text('2')),'done')
    wtime=member(call(sym('Engine.WorldInfo.GetWorldInfo')),'Engine.WorldInfo.TimeSeconds')
    angle=op('Divide_FloatFloat',op('Multiply_FloatFloat',wtime,number(6.2831853)),b.number_option(bc_cur,'bcp'))
    r_rb=op('Add_FloatFloat',number(0.5),op('Multiply_FloatFloat',number(0.5),op('Sin',angle)))
    g_rb=op('Add_FloatFloat',number(0.5),op('Multiply_FloatFloat',number(0.5),op('Sin',op('Add_FloatFloat',angle,number(2.0943951)))))
    b_rb=op('Add_FloatFloat',number(0.5),op('Multiply_FloatFloat',number(0.5),op('Sin',op('Add_FloatFloat',angle,number(4.1887902)))))
    out.add(bytes_code(b'\x0f')+glow_prop+call(sym('Core.Object.MakeLinearColor'),r_rb,g_rb,b_rb,number(1.)))
    out.mark('bcApplyColor')
    cmesh=ref(1,sym('FXActor_Boost_TA.CarMesh'))
    out.unless(op('NotEqual_ObjectObject',cmesh,null),'bcNoCarMesh')
    out.add(invoke(cmesh,'Engine.MeshComponent.SetLinearColorParameter',b.name('BoostGlowColor'),glow_prop))
    out.mark('bcNoCarMesh')
    out.add(call(sym('FXActor_Boost_TA.CreateBoostMeshMaterials'),null))
    append('FXActor_Boost_TA.HandleUpdatedPaintSettings',out)

    # Lightweight 1-call boost recolor triggers on SetAttachmentActor & ApplyPaint.
    for fn_name in ('FXActor_Boost_TA.SetAttachmentActor','FXActor_Boost_TA.ApplyPaint'):
        out=Script()
        out.add(call(sym('FXActor_Boost_TA.HandleUpdatedPaintSettings'),null))
        append(fn_name,out)

    # Apply boost color immediately whenever the local player begins boosting (both solid & rainbow).
    out=Script()
    bcar=member(b.self_,'CarComponent_TA.Car')
    out.unless(op('NotEqual_ObjectObject',bcar,null),'done')
    bctrl=member(bcar,'Vehicle_TA.PlayerController')
    out.unless(op('NotEqual_ObjectObject',bctrl,null),'done')
    out.unless(invoke(bctrl,'Engine.Controller.IsLocalPlayerController'),'done')
    bbfx=ref(0x2e,sym('FXActor_Boost_TA'))+member(b.self_,'CarComponent_TA.FXActor')
    out.unless(op('NotEqual_ObjectObject',bbfx,null),'done')
    out.add(invoke(bbfx,'FXActor_Boost_TA.HandleUpdatedPaintSettings',null))
    append('CarComponent_Boost_TA.Active.BeginState',out)

    # Live Rainbow Boost cycling every frame in Lobby & Garage preview!
    out=Script()
    menu,pctrl,plocal,ppreviews,pcar,_=preview_chain(b)
    for obj in (menu,pctrl,plocal,ppreviews,pcar):
        out.unless(op('NotEqual_ObjectObject',obj,null),'done')
    out.unless(op('EqualEqual_ObjectObject',pcar,b.self_),'done')
    lbfx=ref(0x2e,sym('FXActor_Boost_TA'))+ref(1,sym('CarPreviewActor_TA.BoostFX'))
    out.unless(op('NotEqual_ObjectObject',lbfx,null),'done')
    lrb_saved=b.saved()
    out.unless(op('NotEqual_ObjectObject',lrb_saved,null),'done')
    lrb_cur=b.saved_text(lrb_saved)
    out.unless(op('EqualEqual_StrStr',b.option(lrb_cur,'bc'),b.text('2')),'done')
    out.add(invoke(lbfx,'FXActor_Boost_TA.HandleUpdatedPaintSettings',null))
    append('CarPreviewActor_TA.Tick',out)

    # Live Rainbow Boost cycling in Freeplay, Training, and Online Matches.
    # Skip immediately when the boost component is not active so ordinary
    # non-boosting frames never touch UISavedValues_TA or particle parameters.
    out=Script()
    out.unless(call(sym('Engine.Controller.IsLocalPlayerController')),'done')
    pveh=ref(0x2e,sym('Vehicle_TA'))+ref(1,sym('Engine.Controller.Pawn'))
    out.unless(op('NotEqual_ObjectObject',pveh,null),'done')
    pbcomp=member(pveh,'Vehicle_TA.BoostComponent')
    out.unless(op('NotEqual_ObjectObject',pbcomp,null),'done')
    if 'CarComponent_TA.bActive' in b.symbols and p.export_class_name(p.exports[sym('CarComponent_TA.bActive')-1])=='BoolProperty':
        bactive_prop=sym('CarComponent_TA.bActive')
        out.unless(value(context(pbcomp,bytes_code(b'\x2d')+ref(1,bactive_prop),bactive_prop)),'done')
    pbfx=ref(0x2e,sym('FXActor_Boost_TA'))+member(pbcomp,'CarComponent_TA.FXActor')
    out.unless(op('NotEqual_ObjectObject',pbfx,null),'done')
    rb_saved=b.saved()
    out.unless(op('NotEqual_ObjectObject',rb_saved,null),'done')
    rb_cur=b.saved_text(rb_saved)
    out.unless(op('EqualEqual_StrStr',b.option(rb_cur,'bc'),b.text('2')),'done')
    out.add(invoke(pbfx,'FXActor_Boost_TA.HandleUpdatedPaintSettings',null))
    append('PlayerController_TA.PlayerTick',out)
    return edits
