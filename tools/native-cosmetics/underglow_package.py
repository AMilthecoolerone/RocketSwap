"""Build the staged native underglow backend; no injection or installation.

The existing preview-color function retains its complete nonnegative-input
behavior. Negative inputs are reserved for the new garage editor's RGB/off
commands. New point lights use the engine's existing team FX states.
"""
from dataclasses import dataclass,replace
from pathlib import Path
import json
import struct
import tempfile
import sys
import native_avatar as avatar
from underglow_brightness import normalize_brightness
import probe_underglow_tab as tab
import rl_upk_editor as editor
from underglow_movie import patch_movie

ROOT = Path(__file__).resolve().parents[2]
OFF = -16777217
LIGHT_BRIGHTNESS = 10.0
LIGHT_RADIUS = 230.0
GARAGE_HASH = 'bac838c520986b538978f46c724f123faf3d874965c022cdbbcfcc80dba377d1'


@dataclass
class Code:
    data: bytes
    memory: int
    def __add__(self, other): return Code(self.data+other.data,self.memory+other.memory)


def bytes_code(data): return Code(data,len(data))
def ref(op,index): return Code(bytes((op,))+struct.pack('<i',index),9)
def integer(value): return bytes_code(b'\x1d'+struct.pack('<i',value))
def number(value): return bytes_code(b'\x1e'+struct.pack('<f',value))
def cat(items):
    out=bytes_code(b'')
    for item in items: out+=item
    return out
def call(index,*args): return ref(0x1c,index)+cat(args)+bytes_code(b'\x16')
def native(op,*args): return bytes_code(bytes((op,)))+cat(args)+bytes_code(b'\x16')
def context(obj,body,prop=0,flag=0):
    return bytes_code(bytes((0x19,flag)))+obj+Code(struct.pack('<HiB',body.memory,prop,0),11)+body
def value(code): return bytes_code(b'\x5e')+code


class Script:
    def __init__(self): self.code=bytes_code(b'');self.labels={};self.jumps=[]
    def add(self,code): self.code+=code
    def mark(self,label): self.labels[label]=self.code.memory
    def unless(self,condition,label):
        self.jumps.append((len(self.code.data)+1,label))
        self.add(bytes_code(b'\x07\x00\x00')+condition)
    def finish(self,base=0):
        data=bytearray(self.code.data)
        for at,label in self.jumps:struct.pack_into('<H',data,at,base+self.labels[label])
        return Code(bytes(data),self.code.memory)


def build_changes(p,dedicated_root=False,brightness=100.0):
    light_brightness = LIGHT_BRIGHTNESS * normalize_brightness(brightness) / 100.0
    paths={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    names={n.name:i for i,n in enumerate(p.names)}
    def fn(name):return struct.pack('<ii',names[name],0)
    def fields(raw,offset):
        end,fs,ok=editor._try_parse_property_stream(p,raw,offset)
        if not ok:raise ValueError('Unsupported native cosmetic properties')
        return end,{f.name:f for f in fs}
    def name_code(name):return bytes_code(b'\x21'+fn(name))
    changes={}
    i,body,_=tab.patch_function(p);changes[i]=body
    # Use the stock body icon for the new car category, before the wheel tab.
    slot=paths['ProductSlots.Underglow'];raw=bytearray(p.object_data(p.exports[slot-1]))
    _,fs=fields(raw,4)
    for n in ['Icon','IconLarge']:
        struct.pack_into('<i',raw,fs[n].value_offset,paths['ProductSlots.Icons.Body'])
    changes[slot]=bytes(raw)
    donors=[paths['ThumbnailRenderers.Body_Scene.Body_Scene_9Arc3.PointLightComponent0'],
            paths['ThumbnailRenderers.Body_Scene.Body_Scene_9Arc4.PointLightComponent0']]
    # Populate only empty, completely unreferenced reserved table records.
    # Counts and all original serialized object offsets stay unchanged.
    free=[]
    # These are the three reserved records verified in both supported builds.
    # Searching down from the last export scanned the entire package thousands
    # of times (64 seconds on build 10897). Recheck the same slots directly;
    # retain every emptiness/reference guard and fail on an unknown layout.
    for index in (122141,122140,122139):
        if index > len(p.exports):continue
        item=p.exports[index-1]
        if (item.class_index==item.super_index==item.outer_index==item.archetype_index==0
                and item.serial_size==item.serial_offset==item.object_flags==0
                and not item.net_objects and p.resolve_name(item.object_name)=='None'
                and struct.pack('<i',index) not in p.file_bytes):
            free.append(index)
            if len(free)==3:break
    if len(free)!=3:raise ValueError('No safe reserved records for isolated underglow assets')
    root_index=free[0];lights=free[1:]
    root_donor=p.exports[paths['FX_LeaveGame.Leave_FXActor']-1]
    if dedicated_root:
        p.exports[root_index-1]=replace(root_donor,table_index=root_index-1,
            outer_index=paths['FXActors'],object_name=editor.FNameRef(names['Underglow'],0),
            archetype_index=paths['Default__FXActor_TA'],export_flags=0)
    else:root_index=paths['Default__FXActor_TA']
    for team,(light_index,donor) in enumerate(zip(lights,donors)):
        original=p.exports[donor-1]
        # Native instancing follows the component's owning archetype. Keeping
        # the thumbnail scene owner here returns a shared preview template
        # instead of creating a component for each spawned gameplay car.
        p.exports[light_index-1]=replace(original,table_index=light_index-1,
            outer_index=paths['FXActors.Car.Car_FXActor'],
            object_name=editor.FNameRef(names['Team'+str(team)],0))
        raw=p.object_data(original);end,fs=fields(raw,8)
        light=bytearray(raw[:8]);items=list(fs.values())
        for j,f in enumerate(items):
            stop=items[j+1].tag_offset if j+1<len(items) else end-8
            if f.name in ['CachedParentToWorld','LightmassSettings','Brightness','Radius','Translation','LightingChannels']:continue
            part=bytearray(raw[f.tag_offset:stop])
            if f.name=='LightColor':part[f.value_offset-f.tag_offset:f.value_offset-f.tag_offset+4]=bytes((255,255,255,255))
            if f.name=='bEnabled':part[24]=1
            light+=part
        if 'bEnabled' not in fs:
            light+=fn('bEnabled')+fn('BoolProperty')+struct.pack('<iiB',0,0,1)
        for n,v in [('Radius',LIGHT_RADIUS),('Brightness',0.0)]:
            light+=fn(n)+fn('FloatProperty')+struct.pack('<iif',4,0,v)
        light+=fn('Translation')+fn('StructProperty')+struct.pack('<ii',12,0)+fn('Vector')+struct.pack('<fff',0,0,0)
        channels=b''.join(fn(n)+fn('BoolProperty')+struct.pack('<iiB',0,0,1)
                          for n in ['bInitialized','BSP','Static','Dynamic'])+fn('None')
        light+=fn('LightingChannels')+fn('StructProperty')+struct.pack('<ii',len(channels),0)+fn('LightingChannelContainer')+channels
        light+=fn('None')+raw[end:]
        changes[light_index]=bytes(light)
    car_index=paths['FXActors.Car.Car_FXActor'];raw=p.object_data(p.exports[car_index-1])
    _,fs=fields(raw,4);array=fs['Attachments'];count=struct.unpack_from('<i',raw,array.value_offset)[0]
    cursor=array.value_offset+4
    for _ in range(count):start=cursor;cursor,af=fields(raw,cursor)
    if cursor!=array.value_offset+array.size or struct.unpack_from('<i',raw,af['Component'].value_offset)[0]!=0:
        raise ValueError('Unexpected empty attachment template')
    attachments=[]
    for team,light_index in enumerate(lights):
        a=bytearray(raw[start:cursor])
        values={'Name':fn('Team'+str(team)),'Component':struct.pack('<i',light_index),
                'AttachAny':struct.pack('<ii',1,paths['FXActorEvents.Team'+str(team)]),
                'SocketOrBoneName':fn('Underglow'),
                'OverrideAttachLocationOffset':struct.pack('<fff',0,0,0)}
        for name,v in values.items():
            f=af[name]
            if len(v)!=f.size:raise ValueError('Unsupported attachment field size')
            at=f.value_offset-start;a[at:at+f.size]=v
        # The stock car template references previously registered attachments.
        # A new light must be instantiated rather than looked up as an existing
        # attachment. Keep this explicit instead of inheriting the donor flag.
        for name in ['bExistingAttachment','bExistingComponent','bCreateDuplicates']:
            f=af[name]
            a[f.tag_offset-start+24]=0
        # Detach the old team light when switching teams.
        f=af['DetachAny'];at=f.value_offset-start
        a[at:at+f.size]=struct.pack('<ii',1,paths['FXActorEvents.Team'+str(1-team)])
        struct.pack_into('<i',a,f.tag_offset-start+16,8)
        attachments.append(bytes(a))
    addition=b''.join(attachments)
    car=bytearray(raw[:cursor]+addition+raw[cursor:])
    struct.pack_into('<i',car,array.tag_offset+16,array.size+len(addition))
    struct.pack_into('<i',car,array.value_offset,count+2);changes[car_index]=bytes(car)
    root=p.object_data(root_donor if dedicated_root else p.exports[root_index-1]);end,rfs=fields(root,4)
    # Garage preview actors activate Preview, independently of the gameplay
    # team's FX state. Keep both preview components present and set visibility
    # through brightness when the preview team changes.
    preview_attachments=[]
    for attachment in attachments:
        a=bytearray(attachment);_,afs=fields(a,0)
        attach=afs['AttachAny'];struct.pack_into('<i',a,attach.value_offset+4,paths['FXActorEvents.Preview'])
        detach=afs['DetachAny'];a[detach.value_offset:detach.value_offset+detach.size]=struct.pack('<i',0)
        struct.pack_into('<i',a,detach.tag_offset+16,4)
        preview_attachments.append(bytes(a))
    preview_addition=b''.join(preview_attachments)
    root_array=fn('Attachments')+fn('ArrayProperty')+struct.pack('<iii',4+len(preview_addition),0,2)+preview_addition
    if dedicated_root:
        if 'Attachments' not in rfs:raise ValueError('Expected a serialized FX archetype attachment array')
        array=rfs['Attachments'];start=array.tag_offset;stop=array.value_offset+array.size
        changes[root_index]=root[:start]+root_array+root[stop:]
    else:
        changes[root_index]=root[:end-8]+root_array+root[end-8:]
        # Preserve the originally empty inherited attachment list for every
        # immediate child class and direct archetype. Only a plain FXActor_TA
        # spawned for the garage receives the Preview-only pair.
        empty=fn('Attachments')+fn('ArrayProperty')+struct.pack('<iii',4,0,0)
        children={i for i,e in enumerate(p.exports,1)
                  if p.export_class_name(e)=='Class' and e.super_index==paths['FXActor_TA']}
        for i,e in enumerate(p.exports,1):
            is_child_default=e.class_index in children and p.resolve_name(e.object_name).startswith('Default__')
            is_direct_template=e.class_index==paths['FXActor_TA'] and i!=root_index
            if not (is_child_default or is_direct_template):continue
            original=p.object_data(e);stop,props=fields(original,4)
            if 'Attachments' not in props:changes[i]=original[:stop-8]+empty+original[stop-8:]
    # Spawn a dedicated archetype; leave the FXActor class default intact.
    init=paths['CarPreviewActor_TA.InitRootFXActor'];raw=p.object_data(p.exports[init-1])
    before=call(-1996,ref(0x20,-1062),bytes_code(b'\x17'),*[bytes_code(b'\x48')]*5).data
    spawn=call(-1996,ref(0x20,paths['FXActor_TA']),bytes_code(b'\x17'),
               bytes_code(b'\x48'),bytes_code(b'\x48'),bytes_code(b'\x48'),
               ref(0x20,root_index) if dedicated_root else bytes_code(b'\x48'),bytes_code(b'\x48'))
    after=spawn.data
    if raw.count(before)!=1:raise ValueError('Unsupported preview FX initialization')
    memory,size=struct.unpack_from('<II',raw,40)
    original_spawn=call(-1996,ref(0x20,-1062),bytes_code(b'\x17'),*[bytes_code(b'\x48')]*5)
    changed=bytearray(raw.replace(before,after))
    struct.pack_into('<II',changed,40,memory+spawn.memory-original_spawn.memory,size+len(after)-len(before))
    # Its sole jump skips initialization and targets the final return.
    struct.pack_into('<H',changed,49,struct.unpack_from('<H',raw,49)[0]+spawn.memory-original_spawn.memory)
    changes[init]=bytes(changed)
    handler=paths['GFxData_Garage_TA.SetPreviewCustomColor'];raw=p.object_data(p.exports[handler-1])
    old_memory,old_size=struct.unpack_from('<II',raw,40);old=raw[48:48+old_size]
    # The original function is a single call and return, with no jumps.
    expected=bytes.fromhex('5e19001901010c83000009009c46000000019c460000130000000000001c763d00002b8283000016040b4c')
    if old!=expected or old_memory!=67:raise ValueError('Unsupported custom-color preview function')
    # Check the expression encoder against the complete existing native
    # function, including the VM's in-memory pointer sizes and context skips.
    original_expr=value(context(context(ref(0x01,33548),ref(0x01,18076),18076,1),
                                call(15734,ref(0x2b,33666))))+bytes_code(b'\x04\x0b\x4c')
    if original_expr.data!=old or original_expr.memory!=old_memory:
        raise ValueError('Native expression layout verification failed')
    color_id=ref(0x2b,paths['GFxData_Garage_TA.SetPreviewCustomColor.ColorID']) if 'GFxData_Garage_TA.SetPreviewCustomColor.ColorID' in paths else ref(0x2b,33666)
    preview_team=ref(0x01,paths['GFxData_Garage_TA.PreviewTeam'])
    root_fx=context(ref(0x01,paths['GFxData_Garage_TA.PreviewActor']),
                    ref(0x01,paths['CarPreviewActor_TA.RootFXActor']),paths['CarPreviewActor_TA.RootFXActor'],1)
    decoded=native(0x9e,native(0x93,native(0x8f,color_id),integer(1)),integer(-16777216))
    color=call(-1840,decoded)
    ret=bytes_code(b'\x04\x0b')
    def live_component(team):
        return ref(0x2e,-806)+value(context(root_fx,call(-2635,ref(0x20,-806),name_code('Team'+str(team))),-1290))
    def log(message):
        return native(0xe7,bytes_code(b'\x1f'+message.encode('ascii')+b'\0'),bytes_code(b'\x48'),bytes_code(b'\x48'))
    def update(team,enabled):
        rgb=color if enabled else call(-1840,integer(-16777216))
        args=(number(light_brightness if enabled else 0.0),rgb,bytes_code(b'\x48'))
        # Templates stay dark: other cars must never inherit our preview color.
        template=bytes_code(b'')
        component=live_component(team)
        instance=value(context(component,call(-2126,*args)))
        other=value(context(live_component(1-team),call(-2126,number(0.0),bytes_code(b'\x48'),bytes_code(b'\x48'))))
        diagnostic=Script()
        diagnostic.unless(native(0xce,component,ref(0x20,0)),'missing')
        diagnostic.add(log('RSUG: preview light component found')+template+instance+other+ret)
        diagnostic.mark('missing');diagnostic.add(log('RSUG: preview light component missing')+template+ret)
        return diagnostic.finish(script.code.memory)
    script=Script()
    script.unless(native(0x99,color_id,bytes_code(b'\x25')),'custom')
    script.add(Code(old[:-1],old_memory-1))
    script.mark('custom')
    script.add(native(0xe7,bytes_code(b'\x1fRSUG: underglow color command\0'),bytes_code(b'\x48'),bytes_code(b'\x48')))
    script.unless(native(0x9a,preview_team,bytes_code(b'\x25')),'orange')
    script.unless(native(0x9a,color_id,integer(OFF)),'blueOn')
    script.add(update(0,False));script.mark('blueOn');script.add(update(0,True))
    script.mark('orange')
    script.unless(native(0x9a,color_id,integer(OFF)),'orangeOn')
    script.add(update(1,False));script.mark('orangeOn');script.add(update(1,True))
    script.add(bytes_code(b'\x4c'));code=script.finish()
    changed=bytearray(raw[:48]+code.data+raw[48+old_size:])
    struct.pack_into('<II',changed,40,code.memory,len(code.data));changes[handler]=bytes(changed)
    # Initialize the actual gameplay actor independently of the preview actor.
    # Keep every original control-flow target intact by extending its return.
    gameplay=paths['FXActor_Car_TA.HandleTeamChanged']
    raw=p.object_data(p.exports[gameplay-1])
    memory,size=struct.unpack_from('<II',raw,40);original=raw[48:48+size]
    if not original.endswith(b'\x04\x0b\x4c'):
        raise ValueError('Unexpected gameplay team handler return')
    diagnostic=Script();diagnostic.add(log('RSUG: gameplay team handler'))
    # Read the same native saved-value object used by the garage SaveData API.
    # A newly created component needs its live rendering properties applied;
    # changing the garage's template alone does not initialize that instance.
    controller=ref(0x2e,paths['PlayerControllerBase_TA'])+call(-1964)
    # Reset both per-car instances first, including team changes and Off.
    # Preview must never mutate the shared templates used to spawn remote cars.
    for team in range(2):
        component=ref(0x2e,-806)+call(-2635,ref(0x20,-806),name_code('Team'+str(team)))
        diagnostic.add(value(context(component,call(-2126,number(0.0),bytes_code(b'\x48'),bytes_code(b'\x48')))))
    in_car=ref(0x2b,paths['FXActor_Car_TA.HandleTeamChanged.InCar'])
    local_pawn=value(context(controller,ref(0x01,-3725),-3725))
    diagnostic.unless(native(0xce,in_car,ref(0x20,0)),'done')
    diagnostic.unless(native(0xce,controller,ref(0x20,0)),'done')
    # Possession can assign the vehicle controller before Controller.Pawn is
    # replicated. Both checks still require this exact local controller/car.
    diagnostic.unless(native(0xce,in_car,local_pawn),'owned')
    car_controller=value(context(in_car,ref(0x01,paths['Vehicle_TA.PlayerController']),
                                 paths['Vehicle_TA.PlayerController']))
    diagnostic.unless(native(0xcf,car_controller,controller),'done')
    diagnostic.mark('owned')
    player=value(context(controller,call(paths['PlayerControllerBase_TA.GetLocalPlayer']),
                         paths['PlayerControllerBase_TA.GetLocalPlayer.ReturnValue']))
    manager=context(player,ref(0x01,paths['LocalPlayer_TA.SaveGameManager']),paths['LocalPlayer_TA.SaveGameManager'])
    provider=context(manager,ref(0x01,paths['SaveGameManager_TA.SaveObjectProvider']),paths['SaveGameManager_TA.SaveObjectProvider'])
    saved_values=ref(0x2e,paths['UISavedValues_TA'])+value(context(provider,
        call(-1921,ref(0x20,paths['UISavedValues_TA'])),-3705))
    def saved_integer(key):
        text=bytes_code(b'\x1f'+key.encode('ascii')+b'\0')
        key_name=bytes_code(b'\x38\x60')+text
        result=value(context(saved_values,call(paths['UISavedValues_TA.Get'],key_name),
                             paths['UISavedValues_TA.Get.ReturnValue']))
        return bytes_code(b'\x38\x4a')+result
    for team in range(2):
        component=ref(0x2e,-806)+call(-2635,ref(0x20,-806),name_code('Team'+str(team)))
        diagnostic.unless(native(0xce,component,ref(0x20,0)),'missing'+str(team))
        diagnostic.add(log('RSUG: gameplay light '+str(team)+' found'))
        path_message=native(0xf8,bytes_code(b'\x1fRSUG: gameplay component path \0'),
                            value(context(component,call(-1826),-4400)))
        diagnostic.add(native(0xe7,path_message,bytes_code(b'\x48'),bytes_code(b'\x48')))
        diagnostic.unless(native(0x9a,ref(0x2b,paths['FXActor_Car_TA.HandleTeamChanged.TeamNum']),integer(team)),
                          'missing'+str(team))
        diagnostic.unless(native(0x9a,saved_integer('RocketSwap.Underglow.v1.enabled'+str(team)),integer(1)),
                          'missing'+str(team))
        diagnostic.add(value(context(component,call(-2006))))
        diagnostic.add(value(context(ref(0x2b,paths['FXActor_Car_TA.HandleTeamChanged.InCar']),
                                     call(-1943,component))))
        enable=bytes_code(b'\x1b'+fn('SetEnabled'))+bytes_code(b'\x27\x16')
        diagnostic.add(value(context(component,enable)))
        rgb=call(-1840,native(0x9e,saved_integer('RocketSwap.Underglow.v1.color'+str(team)),integer(-16777216)))
        diagnostic.add(value(context(component,call(-2126,number(light_brightness),rgb,bytes_code(b'\x48')))))
        diagnostic.add(log('RSUG: gameplay saved light applied '+str(team)))
        diagnostic.mark('missing'+str(team))
    diagnostic.mark('done')
    diagnostic.add(bytes_code(b'\x04\x0b\x4c'))
    code=diagnostic.finish(memory-3)
    changed=bytearray(raw[:48]+original[:-3]+code.data+raw[48+size:])
    struct.pack_into('<II',changed,40,memory-3+code.memory,size-3+len(code.data))
    changes[gameplay]=bytes(changed)
    return changes


def build(source=None,output=None,keys=None,module=None,quiet=False,brightness=100.0,camber=0.0,enabled=True):
    brightness = normalize_brightness(brightness)
    source=Path(source) if source is not None else tab.SOURCE
    source_hash=avatar.digest(source)
    if source_hash not in tab.SUPPORTED_HASHES:
        raise ValueError('Unsupported Rocket League version. Update RocketSwap before enabling underglow.')
    output=Path(output) if output is not None else ROOT/'diagnostics/native-cosmetics/underglow-editor-probe'
    output.mkdir(parents=True,exist_ok=True)
    keys=Path(keys) if keys is not None else ROOT/'assets/tools/custom-textures/keys.txt'
    module=Path(module) if module is not None else Path(__file__).with_name('NativeUnderGlowStock.abc')
    provider=editor.DecryptionProvider(str(keys))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder=Path(folder);plain=folder/'original.upk';editor.unpack_package(str(source),str(plain),provider)
        dedicated_root='--dedicated-root-probe' in sys.argv
        p=editor.parse_decrypted_package(plain)
        changes=build_changes(p,dedicated_root,brightness) if enabled else {}
        if camber:
            from local_wheel_camber import build_changes as local_camber_changes
            local_changes=local_camber_changes(p,camber)
            if changes.keys() & local_changes.keys():raise ValueError('Wheel and lighting callbacks overlap')
            changes.update(local_changes)
        data=bytearray(p.file_bytes)
        for i,b in changes.items():
            item=p.exports[i-1];item.serial_offset=len(data);item.serial_size=len(b);data+=b
        table=b''.join(editor.serialize_export_entry(x,p.summary) for x in p.exports)
        if len(table)!=p.summary.depends_offset-p.summary.export_offset:raise ValueError('Loader layout changed')
        data[p.summary.export_offset:p.summary.depends_offset]=table
        target=output/'TAGame.upk';avatar.write_package(source,target,data,provider)
        check=folder/'check.upk';editor.unpack_package(str(target),str(check),provider)
        if check.read_bytes()!=bytes(data):raise ValueError('Backend package roundtrip failed')
        report=dict(status='native-underglow-backend-and-editor',installed=False,sourceSha256=source_hash,
                    outputSha256=avatar.digest(target),modifiedExports=list(changes),brightness=brightness,
                    validation='decrypted-package-roundtrip',
                    liveValidationReport='diagnostics/native-cosmetics/underglow-live-validation.json',
                    isolatedAssets={p.resolve_object_path(i):i for i in changes if i>=122139 and i<=122141},
                    preservedThumbnailTemplates=[78584,78585],preservedFXClassDefault=dedicated_root)
        if not enabled:
            report['files']={target.name:dict(original=source_hash,applied=avatar.digest(target))}
            (output/'verification.json').write_text(json.dumps(report,indent=2))
            return report
        garage=source.parent/'GFx_GarageMenu_SF.upk' 
        if avatar.digest(garage)!=GARAGE_HASH:raise ValueError('Unsupported garage movie package')
        garage_plain=folder/'garage.upk';editor.unpack_package(str(garage),str(garage_plain),provider)
        gp=editor.parse_decrypted_package(garage_plain);gd=bytearray(gp.file_bytes);found=0
        for item in gp.exports:
            if gp.export_class_name(item)!='SwfMovie':continue
            f=next((f for f in editor.parse_serialized_properties(gp,item,None) if f.name=='RawData'),None)
            if f is None:continue
            start=item.serial_offset+f.value_offset
            size=struct.unpack_from('<i',gd,start)[0]
            if size!=f.size-4:raise ValueError('Invalid garage movie allocation')
            gd[start+4:start+4+size]=patch_movie(bytes(gd[start+4:start+4+size]),
                module.read_bytes())
            found+=1
        if found!=1:raise ValueError('Expected one garage editor movie')
        garage_target=output/garage.name;avatar.write_package(garage,garage_target,gd,provider)
        garage_check=folder/'garage-check.upk';editor.unpack_package(str(garage_target),str(garage_check),provider)
        if garage_check.read_bytes()!=bytes(gd):raise ValueError('Garage package roundtrip failed')
        report['files']={target.name:dict(original=source_hash,applied=avatar.digest(target)),
                         garage_target.name:dict(original=GARAGE_HASH,applied=avatar.digest(garage_target))}
        (output/'verification.json').write_text(json.dumps(report,indent=2))
        if not quiet:print(json.dumps(report,indent=2))
        return report


if __name__=='__main__':build()
