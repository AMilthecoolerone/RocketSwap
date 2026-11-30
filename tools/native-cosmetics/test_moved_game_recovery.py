"""Recovery when the game folder recorded by a session was moved, reinstalled
or removed (report 21: GFx_GarageMenu_SF.upk missing, every launch blocked).
Uses disposable fake packages only; never touches an installed game."""
import hashlib
import json
import os
import string
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import native_avatar as avatar

NAME = next(iter(avatar.STOCK))


def sha(data):
    return hashlib.sha256(data).hexdigest()


class MovedGameRecovery(unittest.TestCase):
    def setUp(self):
        workspace = Path(__file__).resolve().parents[2] / 'build/moved-game-recovery'
        workspace.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=workspace)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        # Keep the real Settings game folder out of the test.
        local = self.root / 'local'
        local.mkdir()
        environment = patch.dict(os.environ, {'LOCALAPPDATA': str(local)})
        environment.start()
        self.addCleanup(environment.stop)
        closed = patch.object(avatar, 'closed', lambda: None)
        closed.start()
        self.addCleanup(closed.stop)
        self.state = self.root / 'NativeUnderglow'
        (self.state / 'backups').mkdir(parents=True)
        self.original = b'original package bytes'
        self.applied = b'rocketswap changed package bytes'
        (self.state / 'backups' / (sha(self.original) + '.upk')).write_bytes(self.original)

    def cooked(self, base):
        folder = base / 'TAGame' / 'CookedPCConsole'
        folder.mkdir(parents=True, exist_ok=True)
        return folder

    def journal(self, cooked):
        record = {'before': sha(self.original), 'original': sha(self.original), 'applied': sha(self.applied)}
        (self.state / 'session.json').write_text(json.dumps(
            {'cooked': str(cooked), 'token': 't', 'files': {NAME: record}}), encoding='utf-8')

    def test_missing_package_in_recorded_game_is_retired_and_backup_kept(self):
        self.journal(self.cooked(self.root / 'old-game'))
        retired = avatar.restore(self.state)
        self.assertEqual(retired, [NAME])
        self.assertFalse((self.state / 'session.json').exists())
        self.assertTrue((self.state / 'backups' / (sha(self.original) + '.upk')).exists())

    def test_removed_game_folder_is_retired_when_the_drive_exists(self):
        self.journal(self.root / 'uninstalled-game' / 'TAGame' / 'CookedPCConsole')
        self.assertEqual(avatar.restore(self.state), [NAME])
        self.assertFalse((self.state / 'session.json').exists())

    def test_moved_game_with_changed_copy_is_restored_in_its_new_folder(self):
        self.journal(self.root / 'old-game' / 'TAGame' / 'CookedPCConsole')
        moved = self.cooked(self.root / 'new-game')
        (moved / NAME).write_bytes(self.applied)
        self.assertEqual(avatar.restore(self.state, game=self.root / 'new-game'), [])
        self.assertEqual((moved / NAME).read_bytes(), self.original)
        self.assertFalse((self.state / 'session.json').exists())

    def test_settings_game_folder_is_used_when_the_app_passes_none(self):
        self.journal(self.root / 'old-game' / 'TAGame' / 'CookedPCConsole')
        moved = self.cooked(self.root / 'new-game')
        (moved / NAME).write_bytes(self.applied)
        settings = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS'
        settings.mkdir(parents=True)
        (settings / 'game-path.txt').write_text(str(self.root / 'new-game'), encoding='utf-8')
        avatar.restore(self.state)
        self.assertEqual((moved / NAME).read_bytes(), self.original)

    def test_unknown_bytes_in_the_moved_game_are_preserved(self):
        self.journal(self.root / 'old-game' / 'TAGame' / 'CookedPCConsole')
        moved = self.cooked(self.root / 'new-game')
        (moved / NAME).write_bytes(b'someone else changed this')
        with self.assertRaises(avatar.RecoveryError):
            avatar.restore(self.state, game=self.root / 'new-game')
        self.assertEqual((moved / NAME).read_bytes(), b'someone else changed this')
        self.assertTrue((self.state / 'session.json').exists())

    def test_disconnected_drive_keeps_recovery_pending(self):
        letters = [d for d in string.ascii_uppercase[3:] if not Path(d + ':\\').exists()]
        if not letters:
            self.skipTest('every drive letter is in use')
        self.journal(Path(letters[-1] + ':\\Games\\rocketleague\\TAGame\\CookedPCConsole'))
        with self.assertRaises(avatar.RecoveryError) as raised:
            avatar.restore(self.state)
        self.assertIn('location=drive_unavailable', raised.exception.technical_reason)
        self.assertTrue((self.state / 'session.json').exists())

    def test_present_package_is_restored_as_before(self):
        cooked = self.cooked(self.root / 'game')
        (cooked / NAME).write_bytes(self.applied)
        self.journal(cooked)
        self.assertEqual(avatar.restore(self.state), [])
        self.assertEqual((cooked / NAME).read_bytes(), self.original)


if __name__ == '__main__':
    unittest.main()
