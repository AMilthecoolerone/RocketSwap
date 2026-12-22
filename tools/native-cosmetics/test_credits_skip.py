"""Credits skip a TAGame.upk they cannot read instead of failing launch (issue 128).
Disposable fake packages only; never touches an installed game."""
import hashlib
import json
import os
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import appearance

DAMAGED = b'damaged tagame'


class CreditsSkip(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.package = root / 'game/TAGame/CookedPCConsole/TAGame.upk'
        self.package.parent.mkdir(parents=True)
        self.package.write_bytes(DAMAGED)
        config = root / 'settings.json'
        config.write_text(json.dumps(dict(creditsEnabled=True, creditsAmount=500)))
        keys = root / 'keys.txt'
        keys.write_text('')
        self.state = root / 'Appearance'
        self.args = SimpleNamespace(state=self.state, config=config, game=root / 'game',
                                    keys=keys, parent=os.getpid(), live_lobby=True)
        patcher = patch.object(appearance.avatar, 'closed', lambda: None)
        patcher.start(); self.addCleanup(patcher.stop)

    def assertSkipped(self, message, reason):
        public, technical = message.split('\nTechnical cause:\n')
        self.assertIn('\nCredits were skipped because the game file TAGame.upk', public)
        self.assertIn('Verify game files', public)
        self.assertTrue(public.endswith('[RS-P05]'))
        self.assertIn('features=credits skipped=1 package=TAGame.upk observed_sha256=' +
                      hashlib.sha256(DAMAGED).hexdigest(), technical)
        self.assertIn('reason=' + reason, technical)
        self.assertNothingChanged()

    def assertNothingChanged(self):
        self.assertEqual(self.package.read_bytes(), DAMAGED)
        self.assertFalse((self.state / 'session.json').exists())

    def test_a_file_that_is_not_a_package_is_skipped(self):
        self.assertSkipped(appearance.prepare(self.args), 'ValueError')

    def test_a_damaged_chunk_table_is_skipped_and_reported(self):
        # Both layouts are named; the second one says what is really wrong.
        reason = ('Failed to parse compressed chunk table (24-byte entries: Compressed chunk table leaves 1011 bytes '
                  'before the encrypted-header boundary; 36-byte entries: Compressed chunk 5 overlaps the previous compressed range)')
        error = ValueError(reason)
        with patch.object(appearance, 'build_native_changes', side_effect=error):
            message = appearance.prepare(self.args)
        self.assertSkipped(message, 'ValueError')
        self.assertTrue(message.endswith(' detail=' + reason))

    def test_a_version_without_the_wallet_display_is_skipped(self):
        with patch.object(appearance, 'build_native_changes',
                          side_effect=KeyError('GFxData_WalletCurrency_TA.Init')):
            self.assertSkipped(appearance.prepare(self.args), 'KeyError')

    def test_a_disk_problem_still_stops_the_launch(self):
        with patch.object(appearance, 'build_native_changes', side_effect=PermissionError('locked')):
            with self.assertRaises(PermissionError):
                appearance.prepare(self.args)
        self.assertNothingChanged()

    def test_a_failure_after_the_file_was_read_still_stops_the_launch(self):
        changes = {('TAGame.upk', 0, len(DAMAGED)): (DAMAGED, b'edited')}
        watcher = SimpleNamespace(poll=lambda: 1)
        with patch.object(appearance, 'build_native_changes', return_value=changes), \
                patch.object(appearance.subprocess, 'Popen', return_value=watcher):
            with self.assertRaisesRegex(ValueError, 'recovery could not start'):
                appearance.prepare(self.args)
        self.assertNothingChanged()


if __name__ == '__main__':
    unittest.main()
