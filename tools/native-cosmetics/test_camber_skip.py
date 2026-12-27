"""Underglow and wheel camber skip game files that are not a verified version
instead of failing launch:
- report 22: body_berry_SF.upk changed by the Nov 6 game update;
- report 23: TAGame.upk changed outside RocketSwap (camber only, no underglow).
Disposable fake packages only; never touches an installed game."""
import hashlib
import json
import os
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import native_avatar as avatar
import native_underglow as underglow


def sha(data):
    return hashlib.sha256(data).hexdigest()


class CamberSkip(unittest.TestCase):
    def setUp(self):
        workspace = Path(__file__).resolve().parents[2] / 'build/camber-skip'
        workspace.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=workspace)
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.cooked = root / 'game' / 'TAGame' / 'CookedPCConsole'
        self.cooked.mkdir(parents=True)
        (self.cooked / 'body_berry_SF.upk').write_bytes(b'game-updated berry')
        (self.cooked / 'TAGame.upk').write_bytes(b'stock tagame')
        (self.cooked / 'GFx_GarageMenu_SF.upk').write_bytes(b'stock garage')
        self.expected = {'body_berry_SF.upk': sha(b'old berry')}
        self.state = root / 'NativeUnderglow'
        self.config = root / 'native-underglow.json'
        for target, name, value in ((avatar, 'closed', lambda: None),
                                    (underglow, 'BODY_STOCK', self.expected),
                                    (underglow, 'STOCK', {'TAGame.upk': sha(b'stock tagame'),
                                                          'GFx_GarageMenu_SF.upk': sha(b'stock garage')}),
                                    (underglow, 'UPDATED_TAGAME', frozenset())):
            patcher = patch.object(target, name, value)
            patcher.start(); self.addCleanup(patcher.stop)

    def run_prepare(self, **config):
        settings = dict(enabled=False, camberEnabled=True, camberDegrees=3.0)
        settings.update(config)
        self.config.write_text(json.dumps(settings))
        args = SimpleNamespace(state=self.state, config=self.config, game=self.cooked.parent.parent,
                               keys=Path('unused'), parent=os.getpid())
        return underglow.prepare(args)

    def assertNothingChanged(self):
        self.assertFalse((self.state / 'session.json').exists())
        self.assertEqual((self.cooked / 'body_berry_SF.upk').read_bytes(), b'game-updated berry')
        self.assertEqual((self.cooked / 'GFx_GarageMenu_SF.upk').read_bytes(), b'stock garage')

    def test_selected_car_changed_by_a_game_update_is_skipped_not_fatal(self):
        message = self.run_prepare(camberBody='body_berry_SF.upk')
        self.assertTrue(message.startswith('Underglow and wheel camber were not prepared.\n'))
        self.assertIn('[RS-P05]', message)
        self.assertNotIn('[RS-P04]', message)
        self.assertIn('package=body_berry_SF.upk observed_sha256=' + sha(b'game-updated berry'), message)
        self.assertNothingChanged()

    def test_all_cars_with_only_changed_cars_is_skipped_not_fatal(self):
        message = self.run_prepare(camberAllCars=True)
        self.assertIn('skipped 1 car(s)', message)
        self.assertIn('stage=appearance_compatibility features=wheel_camber', message)

    def test_camber_only_with_an_unknown_tagame_is_skipped_not_fatal(self):
        # Report 23: wheel camber alone used to fail with "before enabling underglow".
        (self.cooked / 'TAGame.upk').write_bytes(b'tagame changed by another tool')
        message = self.run_prepare(camberBody='body_berry_SF.upk')
        public, technical = message.split('\nTechnical cause:\n')
        self.assertIn('Wheel camber was skipped because the game file TAGame.upk', public)
        self.assertIn('Verify game files', public)
        self.assertNotIn('Underglow and wheel camber were skipped', public)
        self.assertIn('features=wheel_camber skipped=1 package=TAGame.upk observed_sha256=' +
                      sha(b'tagame changed by another tool'), technical)
        self.assertNothingChanged()
        self.assertEqual((self.cooked / 'TAGame.upk').read_bytes(), b'tagame changed by another tool')

    def test_underglow_and_camber_with_an_unknown_tagame_are_skipped(self):
        (self.cooked / 'TAGame.upk').write_bytes(b'damaged tagame')
        message = self.run_prepare(enabled=True, camberBody='body_berry_SF.upk')
        self.assertIn('Underglow and wheel camber were skipped because the game file TAGame.upk', message)
        self.assertIn('features=underglow,wheel_camber', message)
        self.assertNothingChanged()

    def test_unknown_garage_menu_skips_underglow_and_reports_every_file(self):
        (self.cooked / 'GFx_GarageMenu_SF.upk').write_bytes(b'other garage')
        message = self.run_prepare(enabled=True, camberBody='body_berry_SF.upk')
        self.assertIn('Underglow was skipped because the game file GFx_GarageMenu_SF.upk', message)
        self.assertIn('Wheel camber skipped 1 car(s)', message)
        self.assertEqual(message.count('[RS-P05]'), 1)
        self.assertIn('features=underglow,wheel_camber skipped=2', message)
        self.assertEqual((self.cooked / 'GFx_GarageMenu_SF.upk').read_bytes(), b'other garage')
        self.assertFalse((self.state / 'session.json').exists())

    def test_unknown_lobby_menu_is_skipped_not_fatal(self):
        # Issue 158: this stopped every launch, even with all features off.
        for name in ('MENU_Main_p.upk', 'Core.upk', 'Engine.upk'):
            (self.cooked / name).write_bytes(b'unknown ' + name.encode())
        self.config.write_text(json.dumps(dict(enabled=False, camberEnabled=False)))
        message = underglow.prepare(SimpleNamespace(state=self.state, config=self.config, game=self.cooked.parent.parent,
                                                    keys=Path('unused'), parent=os.getpid(), live_lobby=True))
        public, technical = message.split('\nTechnical cause:\n')
        self.assertTrue(public.startswith('Underglow and wheel camber were not prepared.\n'))
        self.assertIn('Live appearance changes were skipped because the game file MENU_Main_p.upk', public)
        self.assertIn('[RS-P05]', public)
        self.assertIn('features=live_appearance skipped=1 package=MENU_Main_p.upk observed_sha256=' +
                      sha(b'unknown MENU_Main_p.upk'), technical)
        self.assertNothingChanged()
        self.assertEqual((self.cooked / 'MENU_Main_p.upk').read_bytes(), b'unknown MENU_Main_p.upk')
        self.assertEqual((self.cooked / 'TAGame.upk').read_bytes(), b'stock tagame')

    def test_notice_lists_every_skipped_car_by_name_and_hash(self):
        notice = underglow.camber_skip_notice([('a_SF.upk', 'a' * 64), ('b_SF.upk', 'b' * 64)])
        public, technical = notice.split('\nTechnical cause:\n')
        self.assertIn('a_SF.upk, b_SF.upk', public)
        self.assertIn('package=a_SF.upk observed_sha256=' + 'a' * 64, technical)
        self.assertEqual(underglow.camber_skip_notice([]), '')

    def test_berry_manifest_holds_the_current_game_version(self):
        import wheel_camber
        manifest = wheel_camber.supported_bodies()
        self.assertEqual(manifest['body_berry_SF.upk'],
                         '8cc16c172f76b5f18bd0e09958d10664297b79aa3bd46c5e1e5969bc8af478c9')
        self.assertTrue(all(len(value) == 64 for value in manifest.values()))


if __name__ == '__main__':
    unittest.main()
