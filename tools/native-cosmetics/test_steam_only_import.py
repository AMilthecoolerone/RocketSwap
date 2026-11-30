"""Steam-only regression: inventory prepare/recovery must not need an Epic install.

Each helper run happens in a child interpreter where Epic discovery is hidden
(no launcher manifests, no default Epic folder) and ROCKETSWAP_GAME_ROOT is
unset, matching a PC with only the Steam copy of the game. Fixtures are
disposable dummy packages in a Steam-style folder; no installed game file is
read or written. The old import-time Epic lookup failed every case here with
'Expected one installed Rocket League package location'.

To check a frozen helper, build it with steam_only_hook.py as a PyInstaller
runtime hook and set ROCKETSWAP_STEAM_TEST_RUNTIME to its exe path.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EPIC_ERROR = 'Expected one installed Rocket League package location'
RUNTIME = os.environ.get('ROCKETSWAP_STEAM_TEST_RUNTIME')

# Hides Epic from probe_underglow_tab.game_source() in the child process only.
NO_EPIC = 'import runpy, sys\nsys.path.insert(0, sys.argv.pop(1))\nimport steam_only_hook\n'


def run(command):
    env = {k: v for k, v in os.environ.items() if k != 'ROCKETSWAP_GAME_ROOT'}
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    return subprocess.run(command, env=env, capture_output=True, text=True, encoding='utf-8',
                          timeout=120, creationflags=0x08000000)


def child(code, *args):
    return run([sys.executable, '-c', NO_EPIC + code, str(HERE), *map(str, args)])


def helper(*args):
    if RUNTIME:
        result = run([RUNTIME, *map(str, args)])
    else:
        result = child("sys.argv = [sys.argv[1]] + sys.argv[2:]; runpy.run_path(sys.argv[0], run_name='__main__')",
                       HERE/'native_avatar.py', *args)
    lines = result.stdout.strip().splitlines()
    assert lines, result.stderr
    return result.returncode, json.loads(lines[-1]), result.stderr


class SteamOnly(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='steam-only-')
        folder = Path(self.temp.name)
        self.game = folder/'steamapps/common/rocketleague'
        self.cooked = self.game/'TAGame/CookedPCConsole'
        self.cooked.mkdir(parents=True)
        self.package = self.cooked/'ProjectX.upk'
        self.package.write_bytes(b'steam-only fixture, not a real package')
        self.digest = hashlib.sha256(self.package.read_bytes()).hexdigest()
        self.state = folder/'state'
        self.config = folder/'config.json'
        self.config.write_text('{}')

    def tearDown(self):
        self.temp.cleanup()

    @unittest.skipIf(RUNTIME, 'source-only import check')
    def test_simulation_hides_epic_and_import_is_lazy(self):
        result = child(
            "import native_avatar, inventory_package, underglow_package, probe_underglow_tab as tab\n"
            "try: tab.SOURCE\n"
            "except ValueError as e: print(e)\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        # The dev-only lookup still reports Epic absence, but only when read.
        self.assertEqual(result.stdout.strip(), EPIC_ERROR)

    def test_prepare_uses_selected_steam_folder(self):
        code, value, stderr = helper('--inventory', '--game', self.game, '--state', self.state,
                                     '--config', self.config, '--keys', ROOT/'assets/tools/custom-textures/keys.txt',
                                     '--parent', os.getpid())
        self.assertNotIn(EPIC_ERROR, value['message'] + stderr)
        # Reaching the stock check proves the selected Steam package was read.
        self.assertEqual(code, 1)
        self.assertEqual(value['message'], 'Update RocketSwap for this game build before spawning items.')
        self.assertEqual(value['technicalReason'],
                         'stage=inventory_stock_check package=ProjectX.upk observed_sha256=' + self.digest)
        self.assertEqual(hashlib.sha256(self.package.read_bytes()).hexdigest(), self.digest)
        self.assertFalse((self.state/'session.json').exists())

    def test_recovery_uses_journal_folder_and_preserves_unknown(self):
        from_stock = '860325bd64cbbfd9094c21518f19ff20058a6d06544cb58f9b91353d0f88094d'
        self.state.mkdir()
        journal = self.state/'session.json'
        record = dict(cooked=str(self.cooked), token='old-session',
                      files={'ProjectX.upk': dict(original=from_stock, before=from_stock, applied='a'*64)})
        journal.write_text(json.dumps(record), encoding='utf-8')
        code, value, stderr = helper('--inventory', '--restore', '--state', self.state)
        self.assertNotIn(EPIC_ERROR, value['message'] + stderr)
        self.assertEqual(code, 1)
        self.assertEqual(value['technicalReason'],
                         'stage=inventory_recovery_check package=ProjectX.upk observed_sha256=' + self.digest)
        self.assertEqual(json.loads(journal.read_text('utf-8')), record)
        self.assertEqual(hashlib.sha256(self.package.read_bytes()).hexdigest(), self.digest)

    def test_recovery_retires_journal_already_at_original(self):
        self.state.mkdir()
        journal = self.state/'session.json'
        journal.write_text(json.dumps(dict(cooked=str(self.cooked), token='old-session',
            files={'ProjectX.upk': dict(original=self.digest, before=self.digest, applied='a'*64)})), encoding='utf-8')
        code, value, stderr = helper('--inventory', '--restore', '--state', self.state)
        self.assertEqual(code, 0, (value, stderr))
        self.assertFalse(journal.exists())
        self.assertEqual(hashlib.sha256(self.package.read_bytes()).hexdigest(), self.digest)


if __name__ == '__main__':
    unittest.main()
