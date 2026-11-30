"""Decode and execute the actual generated instructions against loader fixtures."""
from pathlib import Path
import struct
import unittest
import rl_upk_editor as editor
import custom_car_runtime as runtime
from test_local_wheel_camber import VM

class CarVM(VM):
    def expr(self):
        op=self.data[self.pos]
        if op==0x20:
            self.take(1);return ('literal',self.p.resolve_object_path(self.ref()))
        if op==0x27:
            self.take(1);return ('literal',True)
        if op==0x2d:
            self.take(1);return self.expr()
        return super().expr()
    def evaluate(self,node,obj):
        if node[0]=='cast' and node[1]=='Engine.SkeletalMesh':
            return self.evaluate(node[2],obj)
        if node[0]=='field':
            fields={'CarMeshComponentBase_TA.bLocalPlayer':'local',
                    'CarMeshComponentBase_TA.BodyAsset':'asset','ProductAsset_TA.Product':'product'}
            if node[1] in fields:return obj[fields[node[1]]]
        if node[0]=='call':
            fn=node[1];args=[self.evaluate(n,obj) for n in node[2]]
            if fn=='Product_TA.GetID':return obj['id']
            if fn=='ProductAsset_TA.GetProduct':return obj['product']
            if fn=='Core.Object.DynamicLoadObject':return self.dynamic
            if fn=='Core.Object.LoadSeekFreeObject':return self.seekfree
            if fn=='Engine.SkeletalMeshComponent.SetSkeletalMesh':
                assert args[0] is not None,'Must never clear the stock mesh'
                self.this['mesh']=args[0];return None
        return super().evaluate(node,obj)

class RuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        source=Path(__file__).resolve().parents[2]/'build/custom-cars-probe/TAGame.plain'
        if not source.exists():raise unittest.SkipTest('TAGame fixture missing')
        cls.p=editor.parse_decrypted_package(source)
        i,changed=next(iter(runtime.build_changes(cls.p,'Mario.kart_SK').items()))
        raw=cls.p.object_data(cls.p.exports[i-1]);memory,size=struct.unpack_from('<II',raw,40)
        new_memory,new_size=struct.unpack_from('<II',changed,40)
        assert raw[48:48+size-3]==changed[48:48+size-3]
        assert raw[48+size:]==changed[48+new_size:]
        cls.code=changed[48+size-3:48+new_size];cls.base=memory-3;cls.end=new_memory
    def run_model(self,dynamic=None,seekfree=None,local=True,body=23):
        vm=CarVM(self.p,self.code,self.base).decode()
        self.assertEqual(vm.mem,self.end)
        vm.dynamic=dynamic;vm.seekfree=seekfree
        car={'mesh':'stock','local':local,'asset':{'product':{'id':body}}}
        vm.run(car);return car['mesh']
    def test_all_models_target_octane_including_koenigsegg(self):
        index,changed=next(iter(runtime.build_changes(self.p,'Koenigsegg.Koenigsegg_SK').items()))
        raw=self.p.object_data(self.p.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
        newsize=struct.unpack_from('<I',changed,44)[0]
        for body,expected in [(23,'custom'),(403,'stock')]:
            vm=CarVM(self.p,changed[48+size-3:48+newsize],memory-3).decode();vm.dynamic='custom';vm.seekfree=None
            car={'mesh':'stock','local':True,'asset':{'product':{'id':body}}};vm.run(car)
            self.assertEqual(car['mesh'],expected)
    def test_failed_load_keeps_stock(self):self.assertEqual(self.run_model(),'stock')
    def test_dynamic_load_swaps_mesh(self):self.assertEqual(self.run_model(dynamic='custom'),'custom')
    def test_seekfree_fallback_swaps_mesh(self):self.assertEqual(self.run_model(seekfree='custom'),'custom')
    def test_remote_car_stays_stock(self):self.assertEqual(self.run_model(dynamic='custom',local=False),'stock')
    def test_other_body_stays_stock(self):self.assertEqual(self.run_model(dynamic='custom',body=403),'stock')

if __name__=='__main__':unittest.main()
