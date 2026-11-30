from pathlib import Path
import unittest,math
import struct
import rl_upk_editor as u
import wheel_trim as trim

class SettingsTests(unittest.TestCase):
    def test_release_uses_validated_runtime(self):
        from unittest.mock import patch
        from types import SimpleNamespace
        args=SimpleNamespace()
        with patch.object(trim,'prepare_experimental',return_value='prepared') as run:
            self.assertEqual(trim.prepare(args),'prepared')
            run.assert_called_once_with(args)
    def test_rejects_bad_settings(self):
        for data in (dict(period=float('nan')),dict(period=0),dict(color='bad'),dict(mode='oops'),dict(enabled='yes')):
            with self.subTest(data=data),self.assertRaises(ValueError):trim.settings(data)
    def test_rainbow_closes_without_a_jump(self):
        points=trim.curve(trim.settings(dict(mode='rainbow',period=6)))
        self.assertEqual(points[0][1],points[-1][1]);self.assertEqual(points[-1][0],6)
        self.assertEqual(len(set(rgb for _,rgb in points)),6)
    def test_solid_color_has_no_animation_delta(self):
        points=trim.curve(trim.settings(dict(color='FF8000')))
        self.assertEqual(points[0][1],points[-1][1]);self.assertEqual(points[0][1][0],1)
        self.assertAlmostEqual(points[0][1][1],.21586,places=4)

class PackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root=Path(__file__).resolve().parents[2]
        source=root/'build/custom-cars-probe/TAGame.plain';engine=root/'build/wheel-trim-probe/Engine.plain'
        if not source.exists() or not engine.exists():raise unittest.SkipTest('Game fixtures unavailable')
        cls.original=u.parse_decrypted_package(source);cls.engine=u.parse_decrypted_package(engine)
        cls.package,cls.data=trim.build_changes(cls.original,cls.engine,trim.settings(dict(mode='rainbow')))
        cls.final=u.parse_decrypted_package_bytes(source,cls.data)
    def test_only_callback_scratch_type_and_private_template_change(self):
        changes=[]
        for i,(before,after) in enumerate(zip(self.original.exports,self.final.exports),1):
            if self.original.object_data(before)!=self.final.object_data(after):changes.append(i)
        self.assertEqual(len(changes),3)
        self.assertEqual({self.final.resolve_object_path(i) for i in changes},
            {'CarMeshComponentBase_TA.ApplyAttributes','CarMeshComponentBase_TA.ApplyAttributes.Product','RSWheelTrimCurve'})
        self.assertEqual(self.final.summary.guid,self.original.summary.guid)
    def test_native_imports_resolve_to_real_engine_exports(self):
        engine_paths={self.engine.resolve_object_path(i) for i in range(1,len(self.engine.exports)+1)}
        for i in range(len(self.original.imports)+1,len(self.final.imports)+1):
            path=self.final.resolve_object_path(-i)
            if path.startswith('Engine.'):
                self.assertIn(path[7:],engine_paths)
        default=next(e for i,e in enumerate(self.final.imports,1)
                     if self.final.resolve_object_path(-i)=='Engine.Default__MaterialInstanceTimeVarying')
        self.assertEqual(self.final.resolve_name(default.class_package),'Engine')
    def test_import_names_have_no_numeric_suffix_and_reuse_engine_root(self):
        engine_root=next(i for i,e in enumerate(self.original.exports,1)
                         if self.original.resolve_object_path(i)=='Engine')
        for item in self.final.imports[len(self.original.imports):]:
            for name in (item.object_name,item.class_name,item.class_package):
                self.assertEqual(name.instance_number,-1)
                self.assertEqual(struct.unpack_from('<i',u.serialize_fname(name,self.final.summary),4)[0],0)
            if self.final.resolve_name(item.object_name)=='MaterialInstanceTimeVarying':
                self.assertEqual(item.outer_index,engine_root)
    def test_material_template_has_three_looping_channels(self):
        index=next(i for i in range(1,len(self.final.exports)+1) if 'RSWheelTrimCurve' in self.final.resolve_object_path(i))
        item=self.final.exports[index-1];raw=self.final.object_data(item)
        _,props,valid=u._try_parse_property_stream(self.final,raw,4)
        self.assertTrue(valid)
        vector=next(f for f in props if f.name=='VectorParameterValues')
        import struct
        self.assertEqual(struct.unpack_from('<i',raw,vector.value_offset)[0],3)
        at=vector.value_offset+4
        channels=[]
        for _ in range(3):
            at,fields,ok=u._try_parse_property_stream(self.final,raw,at)
            self.assertTrue(ok)
            fs={f.name:f for f in fields}
            channels.append(fs['ParameterName'].value)
            self.assertTrue(fs['bLoop'].bool_value)
            self.assertTrue(fs['bAutoActivate'].bool_value)
            self.assertIn('ParameterValueCurve',fs)
        self.assertEqual(at,vector.value_offset+vector.size)
        self.assertEqual(len(channels),3)
    def test_array_access_matches_an_authored_game_expression(self):
        # Anchor the encoder to actual shipped bytecode, independently of the
        # test decoder. The former 0x10 encoding passed a matching fake decoder
        # but made the real game abort during package loading.
        from underglow_package import ref,Code
        p=self.original
        ids={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
        function=ids['CarMeshComponentBase_TA.SetMaterialParameters']
        raw=p.object_data(p.exports[function-1])
        size=struct.unpack_from('<I',raw,44)[0];stock=raw[48:48+size]
        at=stock.index(b'\x57\x00\x00\x2b')
        index=struct.unpack_from('<i',stock,at+4)[0]
        field,owner=struct.unpack_from('<ii',stock,at+9)
        source=struct.unpack_from('<i',stock,at+20)[0]
        struct_member=ref(0x35,field)+Code(struct.pack('<i',owner)+b'\x00\x00',10)+ref(0x46,source)
        expression=trim.array_element(ref(0x2b,index),struct_member)
        self.assertEqual(expression.data,stock[at:at+len(expression.data)])
        self.assertEqual(expression.data[:3],b'\x57\x00\x00')
        self.assertEqual(p.export_class_name(p.exports[source-1]),'StructProperty')
    def test_injected_instruction_sizes_and_jump_targets(self):
        from test_local_wheel_camber import VM
        class Decoder(VM):
            def expr(self):
                op=self.data[self.pos]
                if op==0x2b:
                    self.take(1);return ('param',self.p.resolve_object_path(self.ref()))
                if op==0x2d:
                    self.take(1);return self.expr()
                if op==0x20:
                    self.take(1);return ('literal',self.p.resolve_object_path(self.ref()))
                if op==0x1e:
                    self.take(1);return ('literal',struct.unpack('<f',self.take(4))[0])
                if op==0x57:
                    self.take(1);assert self.take(2)==b'\x00\x00'
                    return ('element',self.expr(),self.expr())
                if op==0x35:
                    self.take(1);field=self.p.resolve_object_path(self.ref());owner=self.p.resolve_object_path(self.ref())
                    assert field=='Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime.ParameterValueCurve'
                    assert owner=='Engine.MaterialInstanceTimeVarying.VectorParameterValueOverTime'
                    assert self.take(2)==b'\x00\x00'
                    return ('curve',self.expr())
                if op==0x97:
                    self.take(1);args=[]
                    while self.data[self.pos]!=0x16:args.append(self.expr())
                    self.take(1);return ('call',0x97,args)
                return super().expr()
        index=next(i for i in range(1,len(self.original.exports)+1)
                   if self.original.resolve_object_path(i)=='CarMeshComponentBase_TA.ApplyAttributes')
        raw=self.original.object_data(self.original.exports[index-1]);new=self.final.object_data(self.final.exports[index-1])
        memory,size=struct.unpack_from('<II',raw,40);new_memory,new_size=struct.unpack_from('<II',new,40)
        self.assertEqual(raw[48:48+size-3],new[48:48+size-3])
        self.assertEqual(raw[48+size:],new[48+new_size:])
        vm=Decoder(self.final,new[48+size-3:48+new_size],memory-3).decode()
        self.assertEqual(vm.mem,new_memory)

if __name__=='__main__':unittest.main()
