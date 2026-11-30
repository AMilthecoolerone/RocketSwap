"""Exercise actual portrait preparation and exact restoration on copied menus."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile
from types import SimpleNamespace
from unittest.mock import patch
from PIL import Image
import native_avatar as avatar


def run(originals, assets):
    # Every input is read-only. All preparation/recovery targets are temporary.
    for updated in (False, True):
        revision = 'updated' if updated else 'current'
        ticker = assets / ('tools/menu-ticker/GFxShell_SF.' + revision + '.upk')
        baseline = dict(avatar.STOCK)
        if updated: baseline.update(avatar.UPDATED_STOCK)
        with tempfile.TemporaryDirectory(prefix='rs-ticker-avatar-') as directory:
            root = Path(directory); state = root / 'NativeAvatar'
            game = root / 'game'; cooked = game / 'TAGame/CookedPCConsole'; cooked.mkdir(parents=True)
            for name, expected in baseline.items():
                source = originals / (expected + '.upk')
                if avatar.digest(source) != expected: raise ValueError('Unexpected original fixture: ' + name)
                shutil.copy2(source, cooked / name)
            shell_original = baseline['GFxShell_SF.upk']
            backup = root / ('MenuTicker/Backups/GFxShell_SF.' + shell_original[:8] + '.orig.upk')
            backup.parent.mkdir(parents=True)
            shutil.copy2(cooked / 'GFxShell_SF.upk', backup)
            shutil.copy2(ticker, cooked / 'GFxShell_SF.upk')
            ticker_hash = avatar.digest(ticker)
            image = root / 'portrait.png'; Image.new('RGBA', (96, 96), (80, 120, 190, 255)).save(image)
            config = root / 'config.json'; config.write_text(json.dumps(dict(enabled=True, image=str(image))))
            args = SimpleNamespace(state=state, game=game, config=config,
                keys=assets / 'tools/custom-textures/keys.txt', parent=1, developer_titles=False)
            class Watcher:
                pid = 123
                def poll(self): return None
            def start_watcher(command, **kwargs):
                Path(command[command.index('--ready') + 1]).touch()
                return Watcher()
            with patch.object(avatar, 'closed'), patch.object(avatar.subprocess, 'Popen', side_effect=start_watcher):
                avatar.prepare(args)
                journal = json.loads((state / 'session.json').read_text())
                record = journal['files']['GFxShell_SF.upk']
                assert record['before'] == ticker_hash and record['original'] == shell_original
                assert avatar.digest(cooked / 'GFxShell_SF.upk') == record['applied']
                avatar.restore(state)
                for name, expected in baseline.items():
                    assert avatar.digest(cooked / name) == expected, name
                # A wrong-revision backup must be rejected before installation.
                shutil.copy2(ticker, cooked / 'GFxShell_SF.upk')
                backup.write_bytes(b'wrong original revision')
                before = {name: avatar.digest(cooked / name) for name in baseline}
                try: avatar.prepare(args)
                except ValueError as error: assert 'original game package failed verification' in str(error)
                else: raise AssertionError('A wrong menu backup was accepted')
                assert {name: avatar.digest(cooked / name) for name in baseline} == before
            print('PASS: ' + revision + ' ticker + actual portrait build; four exact original restores; wrong-revision backup refused')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--originals', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    args = parser.parse_args()
    run(args.originals.resolve(), args.assets.resolve())
