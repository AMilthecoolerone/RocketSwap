"""Independently decode and execute the packaged car correction on reset fixtures."""
from pathlib import Path
from copy import deepcopy
import struct,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'CarColorsRuntime'))
import rl_upk_editor as e

original=e.parse_decrypted_package(Path(sys.argv[1]))
folder=Path(sys.argv[3]);folder.mkdir(exist_ok=True)
_,package,_,_,_=e.resolve_input_package(Path(sys.argv[2]),folder,Path(sys.argv[4]))
def export(p,path):return next(x for i,x in enumerate(p.exports,1) if p.resolve_object_path(i)==path)
old=original.object_data(export(original,'Car_TA.UpdateTeamLoadout'))
new=package.object_data(export(package,'Car_TA.UpdateTeamLoadout'))
old_memory,old_size=struct.unpack_from('<II',old,40);memory,size=struct.unpack_from('<II',new,40)
assert (old_memory,old_size)==(1088,732)
extra=size-old_size;code=new[48+670:48+670+extra]
assert old[:40]==new[:40] and old[48+old_size:]==new[48+size:]
assert old[48:48+670]==new[48:48+670]
assert old[48+670:48+old_size]==new[48+670+extra:48+size]
# The original guard and branches all land at/before the insertion point.
for offset,destination in [(164,285),(289,633),(446,994)]:
 assert struct.unpack_from('<H',new,48+offset+1)[0]==destination
pos=0;mem=994
def take(n):
 global pos,mem
 raw=code[pos:pos+n];assert len(raw)==n
 pos+=n;mem+=n;return raw
def ref():
 global mem
 index=struct.unpack('<i',take(4))[0];mem+=4
 return package.resolve_object_path(index)
def expression():
 op=take(1)[0]
 if op in (1,2,0x2b,0x20):return ({1:'field',2:'default',0x2b:'local',0x20:'class'}[op],ref())
 if op in (0x2d,0x5e):return expression()
 if op==0x2e:return ('cast',ref(),expression())
 if op==0x1d:return ('int',struct.unpack('<i',take(4))[0])
 if op in (0x25,0x27,0x28,0x2a):return ('literal',{0x25:0,0x27:True,0x28:False,0x2a:None}[op])
 if op==0x1c:
  name=ref();args=[]
  while code[pos]!=0x16:args.append(expression())
  take(1);return ('call',name,args)
 if op in (0x19,0x12):
  assert take(1)==b'\0';owner=expression();skip=struct.unpack('<H',take(2))[0];prop=ref();assert take(1)==b'\0'
  start=mem;body=expression();assert mem-start==skip
  return ('context',owner,body)
 if op==0x35:
  member,kind=ref(),ref();flags=take(2);assert flags in (b'\0\0',b'\0\1')
  return ('member',member,expression())
 if op in (0x1a,0x57):
  if op==0x57:assert take(2)==b'\0\0'
  return ('index',expression(),expression())
 if op in (0xce,0x97,0xf2):
  left,right=expression(),expression();assert take(1)==b'\x16'
  return ({0xce:'ne',0x97:'greater',0xf2:'equal'}[op],left,right)
 if op==0x0f:return ('assign',expression(),expression())
 raise AssertionError(('unknown opcode',hex(op),pos))
nodes={}
while pos<len(code):
 start=mem
 if code[pos]==7:
  take(1);destination=struct.unpack('<H',take(2))[0];node=('guard',destination,expression())
 else:node=expression()
 nodes[start]=(mem,node)
end=mem
assert end-994==memory-old_memory
assert all(node[1] in nodes or node[1]==end for _,node in nodes.values() if node[0]=='guard')

PAINT='Car_TA.TeamPaint';PRIMARY='_Types_TA.LoadoutTeamPaint.TeamFinishID';ACCENT='_Types_TA.LoadoutTeamPaint.CustomFinishID'
PRODUCTS='_Types_TA.ClientLoadoutData.Products';MODIFIED='Car_TA.UpdateTeamLoadout.ModifiedLoadout'
def fixture(team=0,local=True,primary=271,accent=4127,profile=True,controller=True,ready=True,has_team=True,forced=False):
 def loadout(primary,accent):
  products=list(range(28));products[7]=primary;products[12]=accent
  # Actual user save: Products[7]=1702 while TeamPaint.TeamFinishID=270.
  return {'Loadout_TA.TeamPaint':{PRIMARY:270,ACCENT:270},'Loadout_TA.Products':products}
 selected=[loadout(primary,accent),loadout(266,273)]
 saved={'ProfileLoadoutSave_TA.EquippedLoadoutSet':{'LoadoutSet_TA.Loadouts':selected}} if profile else None
 return {'team':team,'local':local,'ready':ready,'has_team':has_team,'saved':saved,
  'controller':{'controller':True} if controller else None,'defaults':{'Car_TA.bUseDefaultLoadout':forced},
  'Vehicle_TA.PRI':{'pri':True},PAINT:{PRIMARY:270,ACCENT:270,'TeamColorID':8,'CustomColorID':12,'Team':team,'bSet':True},
  MODIFIED:{PRODUCTS:list(range(18))},'selected':selected}
def execute(state):
 def get(node,scope=None,lvalue=False):
  scope=state if scope is None else scope;kind=node[0]
  if kind=='literal' or kind=='int':return node[1]
  if kind=='class':return state['defaults']
  if kind=='cast':return get(node[2],scope)
  if kind in ('field','default','local'):
   owner=state if kind=='local' else scope
   return (owner,node[1]) if lvalue else owner.get(node[1])
  if kind=='context':
   owner=get(node[1],scope)
   return None if owner is None else get(node[2],owner,lvalue)
  if kind=='member':
   owner=get(node[2],scope)
   return (owner,node[1]) if lvalue else owner[node[1]]
  if kind=='index':
   index=get(node[1],scope);owner=get(node[2],scope)
   return (owner,index) if lvalue else owner[index]
  if kind in ('ne','equal','greater'):
   a,b=get(node[1],scope),get(node[2],scope)
   return a!=b if kind=='ne' else a==b if kind=='equal' else a>b
  if kind=='assign':
   owner,key=get(node[1],scope,True);owner[key]=get(node[2],scope);return
  if kind=='call':
   name=node[1];args=[get(x,scope) for x in node[2]]
   if name=='Engine.Actor.GetALocalPlayerController':assert not args;return state['controller']
   if name=='PlayerControllerBase_TA.GetLocalPlayer':assert not args;return {'player':True}
   if name=='LocalPlayer_TA.GetProfileObject':assert len(args)==1;return state['saved']
   assert not args
   return {'PRI_TA.IsLocalPlayerPRI':state['local'],'PRI_TA.AreLoadoutsSet':state['ready'],
           'Car_TA.HasTeam':state['has_team'],'Car_TA.GetLoadoutTeamIndex':state['team']}[name]
  raise AssertionError(node)
 pc=994
 while pc!=end:
  following,node=nodes[pc]
  if node[0]=='guard':pc=following if get(node[2]) else node[1]
  else:get(node);pc=following
 return state

root=Path(__file__).resolve().parents[2]
finishes=[int(line.split('\t')[0]) for line in (root/'assets/catalog/items.tsv').read_text(encoding='utf-8').splitlines() if line.split('\t')[1]=='Paint Finish']
checks=0
for finish in finishes:
 for team in (0,1):
  for reset in range(5):
   state=fixture(team,primary=finish,accent=finish)
   # Simulate newly created cars starting again with the sanitized finish IDs.
   state['selected'][team]['Loadout_TA.Products'][7]=finish
   state['selected'][team]['Loadout_TA.Products'][12]=finish
   before=deepcopy(state);execute(state)
   expected=before;expected[PAINT][PRIMARY]=expected[PAINT][ACCENT]=finish
   expected[MODIFIED][PRODUCTS][7]=expected[MODIFIED][PRODUCTS][12]=finish
   assert state==expected,(finish,team,reset)
   checks+=1
for options in ({'local':False},{'profile':False},{'controller':False},{'ready':False},{'forced':True}):
 state=fixture(**options);before=deepcopy(state);execute(state);assert state==before,options;checks+=1
state=fixture(primary=0,accent=271);before=deepcopy(state);execute(state)
assert state[PAINT][PRIMARY]==before[PAINT][PRIMARY] and state[MODIFIED][PRODUCTS][7]==before[MODIFIED][PRODUCTS][7]
assert state[PAINT][ACCENT]==271 and state[MODIFIED][PRODUCTS][12]==271;checks+=1
for team,primary,accent in ((0,271,4127),(1,266,273)):
 state=fixture(team);execute(state)
 assert (state[PAINT][PRIMARY],state[PAINT][ACCENT])==(primary,accent);checks+=1
 # Reuse the running session after selecting a different preset.
 state['selected'][team]['Loadout_TA.Products'][7]=277
 state['selected'][team]['Loadout_TA.Products'][12]=280
 execute(state)
 assert (state[PAINT][PRIMARY],state[PAINT][ACCENT])==(277,280);checks+=1
for team in (0,1):
 state=fixture(team,has_team=False,primary=1702,accent=266)
 state['selected'][team]['Loadout_TA.Products'][7]=1702
 state['selected'][team]['Loadout_TA.Products'][12]=266
 execute(state)
 assert (state[PAINT][PRIMARY],state[PAINT][ACCENT])==(1702,266)
 assert state[MODIFIED][PRODUCTS][7]==1702 and state[MODIFIED][PRODUCTS][12]==266
 checks+=1
print(f'PASS: packaged correction executed for {len(finishes)} finishes, both teams and 5 fresh car resets ({checks} checks); remote players, missing state, forced loadouts, colors and unrelated slots preserved.')
