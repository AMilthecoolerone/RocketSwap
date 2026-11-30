"""Brightness validation; integration uses only copied packages and its own watcher."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
from underglow_brightness import normalize_brightness

ROOT = Path(__file__).resolve().parents[2]


class BrightnessTests(unittest.TestCase):
    def test_existing_settings_default_to_original_intensity(self):
        self.assertEqual(normalize_brightness(), 100.0)

    def test_percentage_bounds_and_intermediate_values(self):
        for value, expected in [(-1, 0), (0, 0), (25, 25), (50.5, 50.5), (100, 100), (150, 150), (200, 200), (500, 200)]:
            self.assertEqual(normalize_brightness(value), expected)

    def test_invalid_settings_rejected(self):
        for value in (True, False, None, '50', float('nan'), float('inf'), -float('inf')):
            with self.assertRaises(ValueError): normalize_brightness(value)


def stop_fixture_watcher(pid, runtime):
    """Stop only the watcher started by this isolated preparation command."""
    from ctypes import wintypes
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    kernel.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x1000 | 1 | 0x100000, False, pid)
    if not handle: return
    try:
        buffer = ctypes.create_unicode_buffer(32768); count = wintypes.DWORD(len(buffer))
        assert kernel.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(count))
        assert Path(buffer.value).resolve() == runtime.resolve(), 'Unexpected watcher executable'
        assert kernel.TerminateProcess(handle, 0)
        kernel.WaitForSingleObject(handle, 5000)
    finally:
        kernel.CloseHandle(handle)


def integration(runtime, assets, originals, quick=False):
    fixture_parent = ROOT / 'build/underglow-brightness-fix/fixtures'
    fixture_parent.mkdir(parents=True, exist_ok=True)
    assert fixture_parent.resolve().is_relative_to(ROOT.resolve())
    reports = []
    with tempfile.TemporaryDirectory(prefix='brightness-', dir=fixture_parent) as directory:
        folder = Path(directory).resolve()
        assert folder.is_relative_to(fixture_parent.resolve())
        game = folder / 'game'; cooked = game / 'TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        baseline = {'TAGame.upk': '6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
                    'GFx_GarageMenu_SF.upk': 'bac838c520986b538978f46c724f123faf3d874965c022cdbbcfcc80dba377d1'}
        for name, digest in baseline.items(): shutil.copy2(originals / (digest + '.upk'), cooked / name)
        os.environ['ROCKETSWAP_GAME_ROOT'] = str(game)
        import native_avatar as avatar
        import rl_upk_editor as editor
        from test_local_car import VM
        assert not avatar.running(), 'Close Rocket League before package validation'
        assert {name: avatar.digest(cooked / name) for name in baseline} == baseline
        provider = editor.DecryptionProvider(str(assets / 'tools/custom-textures/keys.txt'))
        source_plain = folder / 'stock.upk'
        editor.unpack_package(str(cooked / 'TAGame.upk'), str(source_plain), provider)
        stock = editor.parse_decrypted_package(source_plain)
        paths = {stock.resolve_object_path(i): i for i in range(1, len(stock.exports) + 1)}
        gameplay = paths['FXActor_Car_TA.HandleTeamChanged']
        preview = paths['GFxData_Garage_TA.SetPreviewCustomColor']
        memory, size = struct.unpack_from('<II', stock.object_data(stock.exports[gameplay - 1]), 40)
        state = folder / 'state'; config = folder / 'config.json'
        def invoke(*arguments):
            result = subprocess.run([str(runtime), '--underglow', '--state', str(state), *arguments],
                capture_output=True, text=True, timeout=180, creationflags=0x08000000)
            value = json.loads(result.stdout)
            assert result.returncode == 0 and value['success'], result.stdout + result.stderr
        previous = None
        # Missing brightness proves compatibility with users' existing settings.
        for percent in ((200,) if quick else (0, 100, None, 150, 150, 200)):
            settings = dict(enabled=True)
            if percent is not None: settings['brightness'] = percent
            expected = 100 if percent is None else percent
            config.write_text(json.dumps(settings))
            watcher = None
            try:
                invoke('--game', str(game), '--config', str(config), '--keys', str(assets / 'tools/custom-textures/keys.txt'),
                       '--parent', str(os.getpid()))
                journal = json.loads((state / 'session.json').read_text())
                watcher = journal['watcher']
                assert journal['brightness'] == expected
                timing = json.loads((state / 'preparation-timing.json').read_text())
                assert timing['brightness'] == expected
                assert timing['cachedFiles'] == (2 if expected == previous else 0), timing
                plain = folder / 'prepared.upk'
                editor.unpack_package(str(cooked / 'TAGame.upk'), str(plain), provider)
                prepared = editor.parse_decrypted_package(plain)
                handler = prepared.object_data(prepared.exports[gameplay - 1])
                new_size = struct.unpack_from('<I', handler, 44)[0]
                code = handler[48 + size - 3:48 + new_size]
                for local, enabled, pawn_ready in [(True, True, True), (True, True, False), (False, True, True), (True, False, True)]:
                    vm = VM(prepared, code, memory - 3, local, enabled, pawn_ready)
                    vm.run()
                    assert vm.brightness == {'Team0': expected / 10 if local and enabled else 0.0, 'Team1': 0.0}
                # Inspect actual compiled preview calls, including both teams'
                # on/off branches, rather than only testing a scaling formula.
                raw = prepared.object_data(prepared.exports[preview - 1])
                needle = b'\x1c' + struct.pack('<i', -2126) + b'\x1e'
                values = []; start = 0
                while (start := raw.find(needle, start)) >= 0:
                    values.append(struct.unpack_from('<f', raw, start + len(needle))[0]); start += len(needle) + 4
                assert values == [0, 0, expected / 10, 0, 0, 0, expected / 10, 0], values
                reports.append(dict(setting=percent, effectiveBrightness=expected, cachedFiles=timing['cachedFiles'],
                                    seconds=timing['seconds'], previewBrightnessCalls=values,
                                    packageHash=avatar.digest(cooked / 'TAGame.upk')))
                invoke('--restore')
                assert {name: avatar.digest(cooked / name) for name in baseline} == baseline
                assert not (state / 'session.json').exists()
                previous = expected
                print(f'PASS frozen helper {percent if percent is not None else "legacy default"}%: garage + owned/remote gameplay, cache and exact two-file restore', flush=True)
            finally:
                if (state / 'session.json').exists(): invoke('--restore')
                if watcher is not None: stop_fixture_watcher(watcher, runtime)
    report = 'packaged-brightness-validation.json' if quick else 'brightness-validation.json'
    (ROOT / 'build/underglow-brightness-fix' / report).write_text(json.dumps(reports, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--runtime', type=Path)
    parser.add_argument('--quick', action='store_true')
    parser.add_argument('--assets', type=Path, default=ROOT / 'assets')
    parser.add_argument('--originals', type=Path, default=Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS/NativeUnderglow/backups')
    args = parser.parse_args()
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(BrightnessTests))
    if not result.wasSuccessful(): raise SystemExit(1)
    if args.runtime: integration(args.runtime.resolve(), args.assets.resolve(), args.originals.resolve(), args.quick)
