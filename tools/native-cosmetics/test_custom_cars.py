"""Contract checks against the user's imported packs and current Octane copy.

Set CUSTOM_CARS_TEST_LIBRARY and CUSTOM_CARS_TEST_BODY to run asset checks.
All writes stay in temporary directories, never the game installation.
"""
from pathlib import Path
import io
import json
import os
import shutil
import struct
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import custom_cars as c
import rl_upk_editor as u


class PackValidation(unittest.TestCase):
    def test_disabled_loader_cannot_modify_game_files(self):
        from types import SimpleNamespace
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); config=root/'settings.json'
            config.write_text(json.dumps(dict(enabled=False,selected='any-model')))
            with patch('native_avatar.closed'):
                c.prepare(SimpleNamespace(state=root,config=config))
            self.assertFalse((root/'session.json').exists())

    def test_duplicate_filenames_cannot_overwrite(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); archive=root/'bad.zip'
            with zipfile.ZipFile(archive,'w') as z:
                z.writestr('one/Model.upk',b'one')
                z.writestr('two/model.upk',b'two')
            with self.assertRaisesRegex(ValueError,'duplicate'):
                c.import_pack(archive,root/'library')
            self.assertEqual(c.catalog(root/'library'),[])

    def test_zip_executable_is_not_imported(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); archive=root/'bad.zip'
            with zipfile.ZipFile(archive,'w') as z:
                z.writestr('../../run.exe',b'not executable')
            with self.assertRaisesRegex(ValueError,'no supported'):
                c.import_pack(archive,root/'library')
            self.assertFalse((root/'run.exe').exists())


@unittest.skipUnless(os.environ.get('CUSTOM_CARS_TEST_LIBRARY') and os.environ.get('CUSTOM_CARS_TEST_BODY'),
                     'Set the asset fixture paths to run real-package tests')
class RealPacks(unittest.TestCase):
    def test_both_models_and_materials_preserve_stock_handling(self):
        source=Path(os.environ['CUSTOM_CARS_TEST_BODY'])
        root=Path(__file__).resolve().parents[2]
        keys=root/'assets/tools/custom-textures/keys.txt'
        cars=c.catalog(Path(os.environ['CUSTOM_CARS_TEST_LIBRARY']))
        self.assertEqual(len(cars),2)
        self.assertEqual(c.digest(source),c.STOCK_BODY)
        provider=u.DecryptionProvider(str(keys))
        for car in cars:
            with self.subTest(car=car['name']), tempfile.TemporaryDirectory() as temp:
                work=Path(temp); output=work/'body.upk'
                c.build_body(source,Path(car['folder'])/car['package'],car,output,keys,work)
                original=u.parse_decrypted_package(work/'body.plain')
                rebuilt=u.parse_decrypted_package(work/'check.plain')
                self.assertEqual(rebuilt.summary.guid,original.summary.guid)
                self.assertEqual(len(original.exports),len(rebuilt.exports))
                for old,new in zip(original.exports,rebuilt.exports):
                    if original.export_class_name(old)!='ProductAsset_Body_TA':
                        self.assertEqual(original.object_data(old),rebuilt.object_data(new))
                        continue
                    before={f.name:f for f in u.parse_serialized_properties(original,old,None)}
                    after={f.name:f for f in u.parse_serialized_properties(rebuilt,new,None)}
                    for name,prop in before.items():
                        if name in ('Mesh','SkinMaterialIndex','ChassisMaterialIndex','BrakelightMaterialIndex'):
                            continue
                        self.assertEqual(prop.raw_hex,after[name].raw_hex,name)
                    mesh=struct.unpack_from('<i',rebuilt.object_data(new),after['Mesh'].value_offset)[0]
                    self.assertEqual(rebuilt.resolve_object_path(mesh),car['meshPath'])
                    for key,name in [('skinmaterialindex','SkinMaterialIndex'),('chassismaterialindex','ChassisMaterialIndex')]:
                        if key in car['spec']:
                            value=struct.unpack_from('<i',rebuilt.object_data(new),after[name].value_offset)[0]
                            self.assertEqual(value,car['spec'][key])
                # Restoration from journal is idempotent and removes only the
                # owned model; conflicting files must remain untouched.
                cooked=work/'game/TAGame/CookedPCConsole'; cooked.mkdir(parents=True)
                shutil.copyfile(output,cooked/c.BODY)
                model=cooked/'mods/RocketSwapCustomCars'/car['package'];model.parent.mkdir(parents=True)
                shutil.copyfile(Path(car['folder'])/car['package'],model)
                state=work/'state'; (state/'backups').mkdir(parents=True)
                shutil.copyfile(source,state/'backups'/(c.STOCK_BODY+'.upk'))
                journal=dict(kind='customCars',token='test',cooked=str(cooked),bodyHash=c.digest(output),
                             models=[dict(name=model.name,hash=c.digest(model),created=True)])
                (state/'session.json').write_text(json.dumps(journal))
                with patch('native_avatar.closed'):
                    c.restore(state,'wrong-token')
                    self.assertTrue((state/'session.json').exists())
                    c.restore(state,'test'); c.restore(state,'test')
                self.assertEqual(c.digest(cooked/c.BODY),c.STOCK_BODY)
                self.assertFalse(model.exists())
                self.assertFalse((state/'session.json').exists())

    def test_recovery_preserves_unrelated_changes(self):
        import native_avatar
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); cooked=root/'game/TAGame/CookedPCConsole'; cooked.mkdir(parents=True)
            (cooked/c.BODY).write_bytes(b'unrelated changes')
            (root/'session.json').write_text(json.dumps(dict(kind='customCars',token='test',
                cooked=str(cooked),bodyHash='not-the-current-hash',models=[])))
            with patch.object(native_avatar,'closed'), self.assertRaisesRegex(ValueError,'preserved'):
                native_avatar.restore(root,'test')
            self.assertEqual((cooked/c.BODY).read_bytes(),b'unrelated changes')
            self.assertTrue((root/'session.json').exists())

if __name__=='__main__':
    unittest.main()
