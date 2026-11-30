"""Run the shipped restore command on isolated ownership/recovery journals.

Small opaque package fixtures exercise real hash verification and replacement;
no package rewriting is needed when removing the last redirect. Never touches
an installed game or the user's recovery state.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools/native-cosmetics'), str(ROOT / 'tools/CarColorsRuntime'),
               str(ROOT / 'tools/custom-texture-runtime/Backend')]
import native_avatar as avatar


def digest(data):
    return hashlib.sha256(data).hexdigest().upper()


def run(bridge):
    # restore-all also owns legacy global intro cleanup. Refuse to invoke it
    # while an actual intro session could be active, even with --data-root.
    marker = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS/IntroLogo/installed.json'
    assert not marker.exists(), 'Close the game and finish intro recovery first'
    with tempfile.TemporaryDirectory(prefix='rs-restore-') as directory:
        root = Path(directory)
        cooked = root / 'game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        live = cooked / 'TAGame.upk'
        state = root / 'redirects'
        state.mkdir()
        backup = state / 'original.upk'
        original, glow, swapped = b'stock game bytes', b'owned underglow bytes', b'owned title bytes'

        def journal(active, before=glow, after=swapped):
            backup.write_bytes(before)
            live.write_bytes(after)
            value = dict(Version=8, CookedDirectory=str(cooked), BaseHash=digest(before),
                         BaseBackupPath=str(backup), CurrentHash=digest(after),
                         Active=[dict(TargetCode='fixture', DonorCode='fixture')] if active else [],
                         AuxiliaryFiles=[])
            (state / 'state.json').write_text(json.dumps(value))

        def invoke(command='restore-all', executable=bridge, success=True):
            assert not marker.exists(), 'An actual intro session started during the fixture'
            result = subprocess.run([str(executable), command, '--data-root', str(state)],
                                    capture_output=True, text=True, timeout=120)
            assert (result.returncode == 0) == success, result.stdout + result.stderr
            return result

        # Native cleanup has already removed its lower layer. The inactive
        # redirect journal must neither reject nor overwrite those bytes.
        journal(False, glow, original)
        status = json.loads(invoke('status').stdout)
        assert Path(status['cooked']) == cooked and status['active'] == 0
        invoke()
        assert live.read_bytes() == original and backup.read_bytes() == glow
        print('PASS inactive old baseline accepts completed lower-layer cleanup', flush=True)

        # Remove a real active redirect transaction, retaining its precise
        # lower-layer baseline; a later native cleanup returns the stock file.
        journal(True)
        avatar.STOCK['TAGame.upk'] = digest(original).lower()
        native = root / 'native'
        (native / 'backups').mkdir(parents=True)
        (native / 'backups' / (avatar.STOCK['TAGame.upk'] + '.upk')).write_bytes(original)
        native_record = dict(cooked=str(cooked), files={'TAGame.upk': dict(
            original=avatar.digest(native / 'backups' / (avatar.STOCK['TAGame.upk'] + '.upk')),
            before=avatar.STOCK['TAGame.upk'], applied=digest(glow).lower())})
        (native / 'session.json').write_text(json.dumps(native_record))
        try:
            avatar.restore(native)
        except ValueError as error:
            assert 'changed outside avatar preparation' in str(error)
        else:
            raise AssertionError('Native cleanup overwrote an active title layer')
        assert live.read_bytes() == swapped and (native / 'session.json').exists()
        invoke()
        assert live.read_bytes() == glow
        assert json.loads((state / 'state.json').read_text())['Active'] == []
        avatar.restore(native)
        assert not (native / 'session.json').exists() and live.read_bytes() == original
        invoke()
        invoke()
        assert live.read_bytes() == original
        print('PASS native guard preserves active titles; reverse cleanup restores exact stock; repeated cleanup succeeds', flush=True)

        journal(True)
        backup.write_bytes(b'corrupt backup')
        result = invoke(success=False)
        assert 'backup' in result.stderr.lower() and live.read_bytes() == swapped
        assert json.loads((state / 'state.json').read_text())['Active']
        print('PASS corrupt active backup refuses restoration and retains ownership', flush=True)

        # Reports 25/26: a game update replaced TAGame.upk under active
        # redirects. With a verified stock copy (read only from
        # ROCKETSWAP_STOCK_TAGAME, copied into this fixture), both the launch
        # title step and restore-all adopt it instead of blocking or putting
        # the pre-update base back.
        stock_source = os.environ.get('ROCKETSWAP_STOCK_TAGAME')
        if stock_source:
            stock = Path(stock_source).read_bytes()
            # Adoption validates the catalog, which needs each item package to
            # be present by name. Empty placeholders named from a read-only
            # listing of the stock folder give the same result as the real files.
            for package in Path(stock_source).parent.iterdir():
                if package.suffix.lower() == '.upk' and package.name.lower() != 'tagame.upk':
                    (cooked / package.name).touch()
            for command in ('prepare-local-titles', 'restore-all'):
                journal(True)
                live.write_bytes(stock)
                args = [str(bridge), command, '--data-root', str(state)]
                if command == 'prepare-local-titles':
                    args += ['--cooked', str(cooked)]
                result = subprocess.run(args, capture_output=True, text=True, timeout=300)
                assert result.returncode == 0, result.stdout + result.stderr
                assert 'Adopted the verified Rocket League update' in result.stdout, result.stdout
                adopted = json.loads((state / 'state.json').read_text())
                assert adopted['BaseHash'].upper() == digest(stock), adopted['BaseHash']
                assert backup.read_bytes() == glow, 'the pre-update base was not used'
                if command == 'restore-all':
                    assert live.read_bytes() == stock and adopted['Active'] == []
            # Anything that is not verified stock still blocks with RS-R05 and its hashes.
            journal(True)
            live.write_bytes(stock + b'changed by another tool')
            result = subprocess.run([str(bridge), 'prepare-local-titles', '--cooked', str(cooked), '--data-root', str(state)],
                                    capture_output=True, text=True, timeout=300)
            assert result.returncode != 0 and '[RS-R05]' in result.stdout + result.stderr, result.stdout + result.stderr
            assert 'observed_sha256=' in result.stdout + result.stderr
            assert live.read_bytes() == stock + b'changed by another tool'
            print('PASS verified game update is adopted at launch and restore; other changes block with RS-R05', flush=True)
        else:
            print('SKIP game-update adoption (set ROCKETSWAP_STOCK_TAGAME to a verified stock TAGame.upk)', flush=True)

        # A helper unrelated to this session may be missing/blocked. No color
        # journal means no need to run it. An existing journal still requires
        # that helper and must be retained when it is unavailable.
        minimal = root / 'minimal'
        minimal.mkdir()
        for name in (bridge.name, 'items.json', 'keys.txt'):
            shutil.copy2(bridge.parent / name, minimal / name)
        journal(False, glow, original)
        invoke(executable=minimal / bridge.name)
        assert live.read_bytes() == original
        color_record = state / 'GoldRushColor/Active/gold_rush_color_ranges.json'
        color_record.parent.mkdir(parents=True)
        color_record.write_text('{}')
        result = invoke(executable=minimal / bridge.name, success=False)
        assert 'color engine is missing' in result.stderr and color_record.exists()
        assert live.read_bytes() == original
        print('PASS unused color helper is skipped; pending color recovery remains mandatory', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--bridge', type=Path, required=True)
    run(parser.parse_args().bridge.resolve())
