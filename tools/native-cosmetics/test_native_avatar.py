"""Offline package roundtrips and recovery contracts; never installs game files."""
from pathlib import Path
import json
import tempfile
import unittest
import zlib
from PIL import Image
from unittest.mock import patch

import native_avatar as avatar
from avatar_movie import portrait

ROOT=Path(__file__).resolve().parents[2]


class PixelTests(unittest.TestCase):
    def test_argb_payload_retains_color_and_alpha(self):
        with tempfile.TemporaryDirectory() as folder:
            image=Path(folder)/'portrait.png'
            Image.new('RGBA',(96,96),(11,37,201,123)).save(image)
            payload=portrait(image)
            self.assertEqual(zlib.decompress(payload),bytes((123,11,37,201))*(96*96))

    def test_portrait_retains_full_96_pixel_detail(self):
        with tempfile.TemporaryDirectory() as folder:
            image=Path(folder)/'noisy.png'
            rgba=bytes((i*73+i//4*17)%256 for i in range(96*96*4))
            Image.frombytes('RGBA',(96,96),rgba).save(image)
            argb=zlib.decompress(portrait(image))
            expected=bytearray(len(rgba))
            expected[0::4]=rgba[3::4];expected[1::4]=rgba[0::4]
            expected[2::4]=rgba[1::4];expected[3::4]=rgba[2::4]
            self.assertEqual(argb,bytes(expected))

    def test_compiled_renderer_has_no_pixel_loop_or_bitmap_allocation(self):
        import avatar_movie
        module=Path(__file__).with_name('NativeAvatar.abc').read_bytes()
        info=avatar_movie.abclib.locate(module,'','')
        self.assertEqual(info['end'],len(module))
        self.assertIn('gfx_shared.Underglow',info['strings'])
        for name in ['NativePortrait','BitmapData','drawRect','beginFill','uncompress','ByteArray','cacheAsBitmap','__ROCKETSWAP_AVATAR_ARGB__']:
            self.assertNotIn(name,info['strings'])


class GameStateGuardTests(unittest.TestCase):
    @patch.object(avatar, 'running', return_value=True)
    def test_match_map_restore_reports_shared_game_file_guard(self, _):
        import match_map
        with tempfile.TemporaryDirectory() as folder:
            state=Path(folder)
            journal=state/'session.json'
            journal.write_text(json.dumps({'files':{},'created':{}}),encoding='utf-8')
            with self.assertRaisesRegex(
                    ValueError, 'Close Rocket League before changing or restoring game files\\.'):
                match_map.restore(state)
            self.assertTrue(journal.exists())


class TextureTests(unittest.TestCase):
    def test_private_texture_preserves_all_existing_objects(self):
        import struct
        from io import BytesIO
        from avatar_texture import add_private_texture,SLOT,TEXTURE_PATH
        import rl_upk_editor as editor
        source=ROOT/'diagnostics/native-cosmetics/startup/Startup_decrypted.upk'
        package=editor.parse_decrypted_package(source)
        originals=[package.object_data(e) for e in package.exports]
        payload=zlib.compress(bytes((123,11,37,201))*(96*96))
        result=add_private_texture(package,source.read_bytes(),payload)
        with tempfile.TemporaryDirectory() as folder:
            output=Path(folder)/'Startup.upk';output.write_bytes(result)
            rebuilt=editor.parse_decrypted_package(output)
            self.assertEqual(rebuilt.resolve_object_path(SLOT),TEXTURE_PATH)
            for index,export in enumerate(rebuilt.exports):
                if index!=SLOT-1:self.assertEqual(rebuilt.object_data(export),originals[index])
            raw=rebuilt.object_data(rebuilt.exports[SLOT-1])
            end,_,valid=editor._try_parse_property_stream(rebuilt,raw,4)
            self.assertTrue(valid)
            # Reconstruct a DDS header to verify the inline mip's actual pixels.
            header=BytesIO();Image.new('RGBA',(128,128)).save(header,format='DDS',pixel_format='DXT5')
            decoded=Image.open(BytesIO(header.getvalue()[:128]+raw[end+28:end+28+16384])).convert('RGBA')
            for actual,expected in zip(decoded.getpixel((64,64)),(11,37,201,123)):
                self.assertLessEqual(abs(actual-expected),5)

    def test_occupied_private_slot_is_rejected(self):
        from avatar_texture import add_private_texture,SLOT
        import rl_upk_editor as editor
        source=ROOT/'diagnostics/native-cosmetics/startup/Startup_decrypted.upk'
        package=editor.parse_decrypted_package(source)
        package.exports[SLOT-1].serial_size=1
        with self.assertRaisesRegex(ValueError,'no longer empty'):
            add_private_texture(package,source.read_bytes(),b'')



class RecoveryTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=ROOT/'diagnostics/native-cosmetics')
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.cooked=self.root/'game/TAGame/CookedPCConsole';self.cooked.mkdir(parents=True)
        self.state=self.root/'state';(self.state/'backups').mkdir(parents=True)
        self.file=self.cooked/'Startup.upk';self.file.write_bytes(b'applied avatar')
        backup=self.state/'original.upk';backup.write_bytes(b'original')
        self.original=avatar.digest(backup)
        backup.rename(self.state/'backups'/(self.original+'.upk'))
        self.journal={'cooked':str(self.cooked),'token':'current','files':{
            'Startup.upk':{'original':self.original,'applied':avatar.digest(self.file),'before':self.original}}}
        self.save()
    def save(self):
        (self.state/'session.json').write_text(json.dumps(self.journal),encoding='utf-8')
    @patch.object(avatar,'closed')
    def test_recovers_exact_owned_file(self,_):
        avatar.restore(self.state)
        self.assertEqual(self.file.read_bytes(),b'original')
        self.assertFalse((self.state/'session.json').exists())
    @patch.object(avatar,'closed')
    def test_preserves_external_update(self,_):
        self.file.write_bytes(b'game update')
        with self.assertRaises(ValueError):avatar.restore(self.state)
        self.assertEqual(self.file.read_bytes(),b'game update')
        self.assertTrue((self.state/'session.json').exists())
    @patch.object(avatar,'closed')
    def test_rejects_corrupt_backup(self,_):
        (self.state/'backups'/(self.original+'.upk')).write_bytes(b'bad')
        with self.assertRaises(ValueError):avatar.restore(self.state)
        self.assertEqual(self.file.read_bytes(),b'applied avatar')
    @patch.object(avatar,'closed')
    def test_stale_watcher_cannot_restore_new_session(self,_):
        avatar.restore(self.state,'previous')
        self.assertEqual(self.file.read_bytes(),b'applied avatar')
        self.assertTrue((self.state/'session.json').exists())
    @patch.object(avatar,'closed')
    def test_uncommitted_original_is_idempotent(self,_):
        self.file.write_bytes(b'original')
        avatar.restore(self.state)
        avatar.restore(self.state)
        self.assertEqual(self.file.read_bytes(),b'original')
    @patch.object(avatar,'closed')
    def test_arbitrary_filename_is_rejected(self,_):
        self.journal['files']['unrelated.txt']=self.journal['files'].pop('Startup.upk');self.save()
        with self.assertRaises(ValueError):avatar.restore(self.state)


def package_roundtrips():
    from probe_underglow_tab import SOURCE
    game=SOURCE.parent
    out=ROOT/'diagnostics/native-cosmetics/avatar-packages';out.mkdir(exist_ok=True)
    jpeg=portrait(ROOT/'assets/catalog-icons/antennas/(Beta Reward) Gold Nugget.png')
    module=Path(__file__).with_name('NativeAvatar.abc').read_bytes()
    keys=ROOT/'assets/tools/custom-textures/keys.txt'
    results=[]
    sources=[game/name for name in avatar.STOCK]+[ROOT/'assets/tools/menu-ticker/GFxShell_SF.upk']
    for index,source in enumerate(sources):
        before=avatar.digest(source)
        output=out/(str(index)+'-'+source.name)
        with tempfile.TemporaryDirectory(dir=out) as work:
            movies=avatar.build(source,output,keys,jpeg,module,Path(work))
        assert avatar.digest(source)==before,'The source changed during the offline test'
        results.append({'source':str(source),'sourceSha256':before,'outputSha256':avatar.digest(output),'movies':movies})
        print('PASS encrypted package roundtrip:',source,'movies=',movies,flush=True)
    (out/'verification.json').write_text(json.dumps(results,indent=2),encoding='utf-8')


if __name__=='__main__':
    import sys
    suite=unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    if not unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful():raise SystemExit(1)
    package_roundtrips()
