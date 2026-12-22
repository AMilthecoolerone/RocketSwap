"""Cache dependencies, migration provenance and corruption guards."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from appearance_cache import body_cache, LegacyAppearance, LEGACY_STATIC_HELPER
from prepared_cache import PreparedCache
from wheel_camber import selected_bodies


class AppearanceCaches(unittest.TestCase):
    def test_selected_body_is_default_and_whitelisted(self):
        with tempfile.TemporaryDirectory() as temp:
            cooked=Path(temp)
            for name in ['Body_Octane_SF.upk','Body_Backfire_SF.upk']:(cooked/name).touch()
            manifest={'Body_Octane_SF.upk':'octane','Body_Backfire_SF.upk':'backfire'}
            self.assertEqual(selected_bodies({},cooked,manifest),{'Body_Octane_SF.upk':'octane'})
            self.assertEqual(selected_bodies({'camberBody':'Body_Backfire_SF.upk'},cooked,manifest),{'Body_Backfire_SF.upk':'backfire'})
            self.assertEqual(selected_bodies({'camberAllCars':True},cooked,manifest),manifest)
            for config in [{'camberBody':'../escape.upk'},{'camberBody':'Missing.upk'},{'camberAllCars':'true'}]:
                with self.assertRaises(ValueError):selected_bodies(config,cooked,manifest)
            (cooked/'Body_Backfire_SF.upk').unlink()
            with self.assertRaises(ValueError):selected_bodies({'camberBody':'Body_Backfire_SF.upk'},cooked,manifest)

    def test_body_cache_reuses_across_helper_and_glow_changes(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);work=root/'work';work.mkdir();(work/'car.upk').write_bytes(b'validated-car')
            cache=body_cache(root,'car.upk','stock','keys',20);cache.save(work,['car.upk'])
            with patch('prepared_cache.implementation',return_value='different-helper'):
                reused=body_cache(root,'car.upk','stock','keys',20)
                self.assertTrue(reused.load(work,['car.upk']))
            for stock,keys,angle in [('new','keys',20),('stock','new',20),('stock','keys',45)]:
                self.assertFalse(body_cache(root,'car.upk',stock,keys,angle).load(work,['car.upk']))
            (cache.path/'car.upk').write_bytes(b'corrupt')
            self.assertFalse(cache.load(work,['car.upk']))

    def test_migrate_only_known_static_builder_and_matching_settings(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);built=root/'built';built.mkdir();out=root/'out';out.mkdir()
            for name in ['car.upk','glow.upk']:(built/name).write_bytes(name.encode()*10)
            inputs=dict(camber=20,brightness=200)
            old=PreparedCache(root/'cache',inputs,implementation_id=LEGACY_STATIC_HELPER)
            old.save(built,['car.upk','glow.upk'])
            migrate=LegacyAppearance(root/'cache',inputs,['car.upk','glow.upk'])
            self.assertTrue(migrate.load(out,['car.upk']))
            (old.path/'glow.upk').write_bytes(b'bad')
            self.assertFalse(migrate.load(out,['glow.upk']))
            self.assertFalse(LegacyAppearance(root/'cache',dict(camber=45,brightness=200),['car.upk','glow.upk']).load(out,['car.upk']))
            self.assertFalse(migrate.load(out,['../outside']))
            unknown=PreparedCache(root/'other',inputs,implementation_id='failed-vm-builder')
            unknown.save(built,['car.upk','glow.upk'])
            self.assertFalse(LegacyAppearance(root/'other',inputs,['car.upk','glow.upk']).load(out,['car.upk']))

    def test_live_lobby_skips_car_bodies_when_camber_disabled(self):
        from native_underglow import needs_live_body_templates
        self.assertFalse(needs_live_body_templates({}))
        self.assertFalse(needs_live_body_templates({'camberEnabled': False, 'camberDegrees': 20}))
        self.assertTrue(needs_live_body_templates({'camberEnabled': True}))

if __name__=='__main__':unittest.main()
