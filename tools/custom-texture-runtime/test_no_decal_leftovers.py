"""Private No Decal files left in the game folder without a recovery record.

Every test works in a temporary folder. The last class needs real packages and
only copies them: set RS_TEST_COOKED to a CookedPCConsole folder and
RS_TEST_KEYS to a keys.txt. It is skipped without them.
"""
import contextlib
import hashlib
import io
import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).parent / 'Backend'))
import rocketswap_custom_texture_injector as runtime
import no_decal_slot as slot

FENNEC = 'body_grain_SF.upk'
OTHER = 'body_other_SF.upk'
PRIVATE = 'RSND_0000.tfc'


def digest(data):
    return hashlib.sha256(data).hexdigest()


class FakePackages:
    """Packages as 'PKG' + key + names, where the names are XOR-ed with the key."""

    class DecryptionProvider:
        def __init__(self, path):
            self.decryption_keys = [b'\x11', b'\x22']

        @staticmethod
        def decrypt_ecb(key, data):
            return bytes(value ^ key[0] for value in data)

    @staticmethod
    def build(names, key=b'\x22'):
        return b'PKG' + key + FakePackages.DecryptionProvider.decrypt_ecb(key, names)

    @staticmethod
    def parse_file_summary(stream):
        data = stream.read()
        if data[:3] != b'PKG':
            raise ValueError('Not a valid Unreal Engine package')
        return SimpleNamespace(total_header_size=len(data))

    @staticmethod
    def find_valid_key(path, provider):
        data = Path(path).read_bytes()
        if data[3:4] not in provider.decryption_keys:
            raise ValueError('Unknown Decryption key')
        return None, None, data[4:], data[3:4]


STOCK = FakePackages.build(b'None\0Body_Grain_D\0Textures7\0')
PATCHED = FakePackages.build(b'None\0RSND_BodyDiffuse\0RSND_0000\0')


class FakeRuntime:
    upk = FakePackages

    @staticmethod
    def common_paths(config):
        return (Path(config['cookedDir']), Path(config['backupDir']), Path(config['workDir']),
                Path(config['workDir']) / 'keys.txt', None)

    @staticmethod
    def sha256_bytes(data):
        return digest(data)

    @staticmethod
    def result(success, message):
        return {'success': success, 'message': message}


class LeftoverTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.cooked = self.install('Epic')
        self.backup = self.root / 'backup'
        self.stage = self.root / 'work'
        for path in (self.backup, self.stage):
            path.mkdir()
        self.running = False
        for name, value in (('prepare', self.prepare),
                            ('_verified_stock_body_hashes', lambda body: {digest(STOCK)}),
                            ('_game_running', lambda: self.running)):
            patcher = mock.patch.object(slot, name, value, create=True)
            patcher.start()
            self.addCleanup(patcher.stop)

    def install(self, name):
        cooked = self.root / name / 'CookedPCConsole'
        cooked.mkdir(parents=True)
        for body in (FENNEC, OTHER, 'Startup.upk'):
            (cooked / body).write_bytes(STOCK)
        return cooked

    def prepare(self, _runtime, config):
        # Real packages that are already patched cannot be prepared again.
        if (Path(config['cookedDir']) / config['bodyPackage']).read_bytes() == PATCHED:
            raise ValueError('Default Diffuse is ambiguous.')
        output, private = self.stage / config['bodyPackage'], self.stage / PRIVATE
        output.write_bytes(PATCHED)
        private.write_bytes(b'new texture')
        return output, [private], None

    def config(self, cooked=None):
        return dict(skinId=0, bodyId=4284, bodyPackage=FENNEC, cookedDir=str(cooked or self.cooked),
                    backupDir=str(self.backup), workDir=str(self.stage))

    def apply(self, cooked=None):
        return slot.apply(FakeRuntime, self.config(cooked))

    def restore(self, cooked=None):
        return slot.restore(FakeRuntime, self.config(cooked))

    def files(self, cooked=None):
        return {path.name: path.read_bytes() for path in (cooked or self.cooked).iterdir()}

    def set_aside(self):
        return sorted(path.read_bytes() for path in self.backup.rglob('RSND_*'))

    def assert_refused(self, message):
        before = self.files()
        with self.assertRaisesRegex(ValueError, message):
            self.apply()
        self.assertEqual(self.files(), before)
        self.assertEqual(self.set_aside(), [])
        self.assertFalse((self.backup / slot.RECORD).exists())

    def test_apply_and_restore(self):
        before = self.files()
        self.assertTrue(self.apply()['success'])
        self.assertEqual(self.files(), {**before, FENNEC: PATCHED, PRIVATE: b'new texture'})
        self.assertTrue(self.restore()['success'])
        self.assertEqual(self.files(), before)
        self.assertEqual(list(self.backup.iterdir()), [])

    def test_leftover_without_record_is_kept_in_the_backup_folder(self):
        before = self.files()
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        self.assertTrue(self.apply()['success'])
        self.assertEqual((self.cooked / PRIVATE).read_bytes(), b'new texture')
        self.assertEqual(self.set_aside(), [b'old texture'])
        self.assertTrue(self.restore()['success'])
        self.assertEqual(self.files(), before)

        # A second one must not replace the first.
        (self.cooked / PRIVATE).write_bytes(b'older texture')
        self.assertTrue(self.apply()['success'])
        self.assertEqual(self.set_aside(), [b'old texture', b'older texture'])

    def test_modified_body_is_refused(self):
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        for content in (PATCHED, FakePackages.build(b'None\0Changed_By_Something_Else\0')):
            (self.cooked / FENNEC).write_bytes(content)
            self.assert_refused('not confirm that body_grain_SF.upk is the official')

    def test_file_used_by_another_package_is_refused(self):
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        for name in (OTHER, 'Startup.upk'):
            for content in (PATCHED, b'PKG\x99None\0RSND_0000\0'):
                with self.subTest(name=name, encrypted=content is PATCHED):
                    (self.cooked / name).write_bytes(content)
                    self.assert_refused(name + ' still uses it')
            (self.cooked / name).write_bytes(STOCK)

    def test_unreadable_package_is_refused(self):
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        (self.cooked / OTHER).write_bytes(b'damaged')
        self.assert_refused('could not check body_other_SF.upk')

    def test_package_with_a_key_rocketswap_does_not_have_is_accepted(self):
        # The patcher needs the same keys, so it cannot have changed this file.
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        (self.cooked / OTHER).write_bytes(FakePackages.build(b'None\0', key=b'\x99'))
        self.assertTrue(self.apply()['success'])

    def test_running_game_is_refused(self):
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        self.running = True
        self.assert_refused('Close Rocket League')

    def test_similar_names_stay(self):
        others = {'RSND_0000.tfc.bak': b'1', 'RSND_0000 - Copy.tfc': b'2', 'xRSND_0000.tfc': b'3',
                  'RSND_0000.txt': b'4', 'RSND_0001.tfc': b'5'}
        for name, content in others.items():
            (self.cooked / name).write_bytes(content)
        before = self.files()
        (self.cooked / PRIVATE).write_bytes(b'old texture')
        self.assertTrue(self.apply()['success'])
        self.assertEqual(self.set_aside(), [b'old texture'])
        self.assertTrue(self.restore()['success'])
        self.assertEqual(self.files(), before)

    def test_switching_game_folder_restores_the_one_that_was_changed(self):
        steam = self.install('Steam')
        before = self.files()
        self.apply()
        self.restore(steam)
        self.assertEqual(self.files(), before)
        self.assertEqual(self.files(steam), before)
        self.assertFalse((self.backup / slot.RECORD).exists())

    def test_moved_game_folder_can_still_be_restored(self):
        before = self.files()
        self.apply()
        moved = self.root / 'Moved'
        self.cooked.rename(moved)
        self.assertTrue(self.restore(moved)['success'])
        self.assertEqual(self.files(moved), before)

    def test_record_from_an_older_version_still_restores(self):
        before = self.files()
        self.apply()
        record = json.loads((self.backup / slot.RECORD).read_text(encoding='utf-8'))
        record.pop('cookedDir', None)
        (self.backup / slot.RECORD).write_text(json.dumps(record), encoding='utf-8')
        self.assertTrue(self.restore()['success'])
        self.assertEqual(self.files(), before)

    def test_interrupted_record_write_does_not_block_the_next_apply(self):
        before = self.files()
        write_text = Path.write_text

        def stop_half_way(path, data, **options):
            write_text(path, data[:len(data) // 2], **options)
            raise KeyboardInterrupt

        with mock.patch.object(Path, 'write_text', stop_half_way), self.assertRaises(KeyboardInterrupt):
            self.apply()
        self.assertEqual(self.files(), before)
        self.assertTrue(self.restore()['success'])
        self.assertTrue(self.apply()['success'])


class PortraitSlotTests(unittest.TestCase):
    """Issue 224: an Octane decal took the export Profile Pictures needs."""

    def test_decals_leave_the_portrait_slot_free(self):
        upk = SimpleNamespace(ParsedPackage=SimpleNamespace(is_placeholder_export=lambda package, e: e.empty))
        package = SimpleNamespace(exports=[
            SimpleNamespace(table_index=index, empty=index in (2082, 3758, 3815, 3816))
            for index in range(3820)])
        self.assertEqual(slot.free_startup_exports(upk, package), [2082, 3758, 3816])

    def test_both_helpers_name_the_same_slot(self):
        source = (Path(__file__).parents[1] / 'native-cosmetics/avatar_texture.py').read_text('utf-8')
        self.assertIn(f'\nSLOT={slot.PORTRAIT_EXPORT_INDEX + 1}\n', source)


COOKED, KEYS = os.environ.get('RS_TEST_COOKED'), os.environ.get('RS_TEST_KEYS')


@unittest.skipUnless(COOKED and KEYS, 'RS_TEST_COOKED and RS_TEST_KEYS are not set')
class RealPackageTests(unittest.TestCase):
    PACKAGES = {FENNEC: 4284, 'Startup.upk': 23}
    chassis = False

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.cooked = self.root / 'CookedPCConsole'
        self.cooked.mkdir()
        for name in self.PACKAGES:
            shutil.copyfile(Path(COOKED) / name, self.cooked / name)
        from PIL import Image
        self.image = self.root / 'diffuse.png'
        Image.new('RGBA', (64, 64), (200, 30, 30, 255)).save(self.image)

    def run_action(self, action, body):
        texconv = Path(KEYS).with_name('texconv.exe')
        config = dict(skinId=0, bodyId=self.PACKAGES[body], bodyPackage=body, cookedDir=str(self.cooked),
                      backupDir=str(self.root / 'backup'), workDir=str(self.root / 'work'), keysPath=KEYS,
                      texconvPath=str(texconv), decalFields={'diffuse': str(self.image)})
        if self.chassis: config['decalFields']['chassisdiffuse'] = str(self.image)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(action(runtime, config), 0, output.getvalue())

    def files(self):
        return {path.name: digest(path.read_bytes()) for path in self.cooked.iterdir()}

    def check(self, body, other):
        before = self.files()
        self.run_action(slot.apply, body)
        applied = self.files()
        self.assertEqual(set(applied) - set(before), {PRIVATE})

        # The record is gone while the car is still patched: never touch the file.
        shutil.rmtree(self.root / 'backup')
        with self.assertRaisesRegex(ValueError, 'is the official'):
            self.run_action(slot.apply, body)
        with self.assertRaisesRegex(ValueError, body + ' still uses it'):
            self.run_action(slot.apply, other)
        self.assertEqual(self.files(), applied)

        # The launcher puts the official package back but leaves the extra file.
        shutil.copyfile(Path(COOKED) / body, self.cooked / body)
        self.run_action(slot.apply, body)
        self.assertEqual(self.files(), applied)
        self.assertEqual(len(list((self.root / 'backup').rglob('RSND_*'))), 1)
        self.run_action(slot.restore, body)
        self.assertEqual(self.files(), before)

    def test_fennec(self):
        self.check(FENNEC, 'Startup.upk')

    def test_octane(self):
        self.check('Startup.upk', FENNEC)

    def test_octane_decal_with_chassis_keeps_the_portrait_slot(self):
        # Only the third texture, the chassis, used to reach the portrait slot.
        self.chassis = True
        self.run_action(slot.apply, 'Startup.upk')
        plain = self.root / 'startup.plain'
        upk = runtime.upk
        upk.unpack_package(str(self.cooked / 'Startup.upk'), str(plain), upk.DecryptionProvider(KEYS))
        package = upk.parse_decrypted_package(plain)
        names = [package.resolve_name(e.object_name) for e in package.exports]
        self.assertEqual(sum(name.startswith('RSND_') for name in names), 3)
        self.assertTrue(package.is_placeholder_export(package.exports[slot.PORTRAIT_EXPORT_INDEX]))


if __name__ == '__main__':
    unittest.main()
