"""RS-H05/RS-E01 regression (reports 17-19): an unsupported GFxShell_SF.upk.

Profile-picture/Instant Suite preparation must return the specific RS-P04
error, record the observed package hash, and leave the game file untouched.
Uses only a disposable fixture game folder. Set ROCKETSWAP_PACKAGE_TEST_RUNTIME
to a frozen RocketSwap.NativeAvatar.exe to run the end-to-end case against it.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import native_avatar as avatar  # noqa: E402

RUNTIME = os.environ.get('ROCKETSWAP_PACKAGE_TEST_RUNTIME')
# Report 17-19's observed shell package; not a verified stock revision.
REPORTED = '46a29e4415bf1dacb3eeb3a7e4de21bfd312dba01dc4bc6bd762acdb240888bc'


class Fixture:
    def __init__(self, root, shell=b'unsupported shell bytes'):
        self.game = root / 'game'
        self.cooked = self.game / 'TAGame/CookedPCConsole'
        self.cooked.mkdir(parents=True)
        self.shell = self.cooked / 'GFxShell_SF.upk'
        self.shell.write_bytes(shell)
        self.state = root / 'RocketSwapRS/NativeAvatar'
        self.state.mkdir(parents=True)
        profiles = root / 'RocketSwapRS/Profiles'
        profiles.mkdir(parents=True)
        (profiles / 'instant-suite.json').write_text(json.dumps({'enabled': True}), encoding='utf-8')
        self.config = root / 'native-avatar.json'
        self.config.write_text('{}', encoding='utf-8')
        self.keys = root / 'keys.txt'
        self.keys.write_text('', encoding='utf-8')
        self.observed = hashlib.sha256(shell).hexdigest()


class InProcess(unittest.TestCase):
    def test_unsupported_shell_reports_hash_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Fixture(Path(folder))
            args = types.SimpleNamespace(game=game.game, state=game.state, config=game.config,
                                         keys=game.keys, parent=0)
            with patch.object(avatar, 'closed'), self.assertRaises(avatar.PackageCompatibilityError) as caught:
                avatar.prepare(args)
            self.assertIn('[RS-P04]', str(caught.exception))
            self.assertNotIn('.upk', str(caught.exception))
            reason = caught.exception.technical_reason
            self.assertIn('stage=package_compatibility package=GFxShell_SF.upk observed_sha256=' + game.observed, reason)
            self.assertIn(avatar.UPDATE60_STOCK['GFxShell_SF.upk'][:12], reason)
            self.assertIn('features=instant_suite', reason)
            self.assertEqual(game.shell.read_bytes(), b'unsupported shell bytes')
            self.assertFalse((game.state / 'session.json').exists())

    def test_reported_hash_is_not_treated_as_supported(self):
        names = {avatar.STOCK['GFxShell_SF.upk'], avatar.UPDATED_STOCK['GFxShell_SF.upk'],
                 avatar.UPDATE60_STOCK['GFxShell_SF.upk'], *avatar.SHELL_ORIGINALS}
        self.assertNotIn(REPORTED, names)


class EndToEnd(unittest.TestCase):
    def test_helper_result_carries_code_and_hash(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Fixture(Path(folder))
            result = Path(folder) / 'result.json'
            command = [RUNTIME] if RUNTIME else [sys.executable, str(HERE / 'native_avatar.py')]
            command += ['--game', str(game.game), '--state', str(game.state), '--config', str(game.config),
                        '--keys', str(game.keys), '--result', str(result)]
            process = subprocess.run(command, capture_output=True, timeout=120)
            self.assertEqual(process.returncode, 1, process.stderr.decode(errors='replace'))
            value = json.loads(result.read_text(encoding='utf-8'))
            self.assertFalse(value['success'])
            self.assertIn('[RS-P04]', value['message'])
            self.assertIn('observed_sha256=' + game.observed, value['technicalReason'])
            self.assertEqual(game.shell.read_bytes(), b'unsupported shell bytes')


if __name__ == '__main__':
    unittest.main()
