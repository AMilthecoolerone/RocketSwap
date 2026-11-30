"""Decode generated visual cleanup and check custom/stock isolation."""
from pathlib import Path
import struct,unittest
import rl_upk_editor as u
import custom_car_runtime as runtime
from test_custom_car_runtime import CarVM
class VisualVM(CarVM):
 def run(self,obj):
  self.this=obj;at=min(self.nodes)
  for _ in range(len(self.nodes)+1):
   node,next_at=self.nodes[at]
   if node[0]=='return':return
   if node[0]=='jump':at=next_at if self.evaluate(node[2],obj) else node[1]
   else:self.evaluate(node,obj);at=next_at
  raise AssertionError('Unexpected loop in custom-car visual callback')
 def expr(self):
  if self.data[self.pos]==0x1e:
   self.take(1);return ('literal',struct.unpack('<f',self.take(4))[0])
  if self.data[self.pos]==0x57:
   self.take(1);op=self.take(1)[0]
   if op==1:return ('length',self.expr())
   assert op==0 and self.take(1)==b'\0'
   return ('element',self.expr(),self.expr())
  return super().expr()
 def evaluate(self,node,obj):
  kind=node[0]
  if kind=='cast' and node[1]=='Engine.StaticMeshComponent':return self.evaluate(node[2],obj)
  if kind=='length':return len(self.evaluate(node[1],obj))
  if kind=='element':return self.evaluate(node[2],obj)[self.evaluate(node[1],obj)]
  if kind=='field':
   field={'Engine.SkeletalMeshComponent.SkeletalMesh':'mesh','Engine.SkeletalMesh.Materials':'materials','CarMeshComponentBase_TA.WheelMeshes':'wheels'}
   if node[1] in field:return obj[field[node[1]]]
  if kind=='call':
   fn=node[1]
   if fn=='Engine.StaticMeshComponent.SetStaticMesh':obj['renderMesh']=self.evaluate(node[2][0],obj);return
   if fn=='Engine.MeshComponent.SetMaterial':
    index,material=[self.evaluate(n,obj) for n in node[2]]
    while len(self.this['materials'])<=index:self.this['materials'].append(None)
    self.this['materials'][index]=material;return
   if fn=='Engine.PrimitiveComponent.SetScale':obj['scale']=self.evaluate(node[2][0],obj);return
   if fn=='Engine.PrimitiveComponent.SetHidden':obj['hidden']=self.evaluate(node[2][0],obj);return
  return super().evaluate(node,obj)
class VisualTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  root=Path(__file__).resolve().parents[2]
  cls.stock=u.parse_decrypted_package(root/'build/custom-cars-probe/TAGame.plain')
  engine=u.parse_decrypted_package(root/'build/wheel-trim-probe/Engine.plain')
  cls.p,cls.changes=runtime.finish_visuals(cls.stock,engine,'spongebob3.spongebob3_SK',{'hidewheels':True})
 def exercise(self,local=True,loaded=True,wheel_count=4):
  custom={'materials':['sponge','patrick','bun']};stock={'materials':['octane']}
  car={'local':local,'mesh':custom if loaded else stock,'materials':['paint','paint','paint'],'wheels':[{'hidden':False,'scale':1.0,'renderMesh':'stockWheel'} for _ in range(wheel_count)]}
  for index,changed in self.changes.items():
   raw=self.p.object_data(self.p.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
   newmemory,newsize=struct.unpack_from('<II',changed,40)
   self.assertEqual(raw[48:48+size-3],changed[48:48+size-3])
   vm=VisualVM(self.p,changed[48+size-3:48+newsize],memory-3).decode()
   self.assertEqual(vm.mem,newmemory);vm.dynamic=custom;vm.seekfree=None;vm.run(car)
  return car
 def test_custom_materials_replace_stock_paint_and_hide_wheels(self):
  car=self.exercise();self.assertEqual(car['materials'],['sponge','patrick','bun']);self.assertTrue(all(w['hidden'] and w['scale']==0 and w['renderMesh'] is None for w in car['wheels']))
 def test_empty_partial_and_extra_wheel_arrays(self):
  for count in (0,2,8,16):
   car=self.exercise(wheel_count=count)
   self.assertTrue(all(w['renderMesh'] is None and w['hidden'] for w in car['wheels']))
 def test_remote_car_is_unchanged(self):
  car=self.exercise(local=False);self.assertEqual(car['materials'],['paint']*3);self.assertFalse(any(w['hidden'] for w in car['wheels']))
 def test_failed_load_keeps_stock_visuals(self):
  car=self.exercise(loaded=False);self.assertEqual(car['materials'],['paint']*3);self.assertFalse(any(w['hidden'] for w in car['wheels']))
 def test_imports_match_engine_and_have_no_numeric_suffix(self):
  for e in self.p.imports[len(self.stock.imports):]:self.assertEqual(e.object_name.instance_number,-1)
if __name__=='__main__':unittest.main()
