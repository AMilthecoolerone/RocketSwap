"""End-to-end tests for Map Merge (field of one arena, background of another)."""
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import time
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'native-cosmetics'))
sys.path.insert(0, str(ROOT / 'tools' / 'CarColorsRuntime'))

import map_merge
import match_map
import native_avatar as avatar
import rl_upk_editor as editor
from rocketswap_car_colors_patcher import _arena_boost_actors

def _installed_cooked() -> Path:
    """The installed game's packages: ROCKETSWAP_RL_COOKED, or a default Epic folder."""
    if os.environ.get('ROCKETSWAP_RL_COOKED'):
        return Path(os.environ['ROCKETSWAP_RL_COOKED'])
    candidates = [Path(r'C:\Program Files\Epic Games\rocketleague\rocketleague\TAGame\CookedPCConsole'),
                  # The newer Epic Games Launcher installs into the user folder.
                  Path(os.environ.get('USERPROFILE', '')) / 'Epic Games' / 'rocketleague' / 'TAGame' / 'CookedPCConsole']
    return next((path for path in candidates if path.is_dir()), candidates[0])


INSTALLED_COOKED = _installed_cooked()
KEYS = ROOT / 'assets' / 'tools' / 'custom-textures' / 'keys.txt'
if not KEYS.is_file():
    # A developer checkout has no staged assets; RocketSwap keeps a copy here.
    KEYS = Path(os.environ.get('LOCALAPPDATA', '')) / 'RocketSwapRS' / 'Keys' / 'keys.txt'

FIELD = 'Stadium_P.upk'
BACKGROUND = 'NeoTokyo_Standard_P.upk'      # keeps most scenery in its own sublevels
OTHER = 'Park_P.upk'
# One of the few arenas with its own AES key (most use DEFAULT_KEY).
KEYED_BACKGROUND = 'Woods_Night_P.upk'
NOT_SOCCAR = 'HoopsStadium_P.upk'


def _boost_netindices(path: Path, provider) -> dict:
    ss, sm, _se, _sk, sp, _spr, pkg = match_map._parse_header_only(path, provider)
    rep = match_map._arena_replicated_actors(pkg)
    nis = match_map._read_source_replicated_netindices(path, ss, sm, sp, pkg, rep)
    return {key[1]: value for key, value in nis.items() if key[0] == 'boost'}


@unittest.skipUnless(INSTALLED_COOKED.is_dir() and KEYS.is_file(), 'Requires installed RL maps')
class MapMergeTests(unittest.TestCase):
    def test_split_keeps_gameplay_with_the_field(self):
        with tempfile.TemporaryDirectory(prefix='rs-mapmerge-split-') as folder:
            _, pkg, _, _, _ = editor.resolve_input_package(INSTALLED_COOKED / FIELD, Path(folder), KEYS.parent)
            layout = map_merge.analyze_level(pkg)
        by_verdict = {}
        for slot in layout.slots:
            by_verdict.setdefault(slot.verdict, []).append(slot.label)
        field = ' '.join(by_verdict['field'])
        background = ' '.join(by_verdict['background'])
        for gameplay in ('VehiclePickup_Boost_TA', 'GoalVolume_TA', 'PlayerStart_TA', 'Pylon_Soccar_TA',
                         'Field_STD_Collision_Corner', 'Goal_STD_Collision'):
            self.assertIn(gameplay, field)
            self.assertNotIn(gameplay, background)
        for scenery in ('ExponentialHeightFog', 'Stadium_Base'):
            self.assertIn(scenery, background)

    def test_prepare_installs_merge_online_safe_and_restores(self):
        with tempfile.TemporaryDirectory(prefix='rs-mapmerge-test-') as tmpdir:
            root = Path(tmpdir)
            game = root / 'game'
            cooked = game / 'TAGame' / 'CookedPCConsole'
            cooked.mkdir(parents=True)
            state = root / 'state'
            profiles = root / 'Profiles'
            profiles.mkdir()
            provider = editor.DecryptionProvider(str(KEYS))

            fixtures = [FIELD, BACKGROUND, OTHER, NOT_SOCCAR]
            originals, guids, keys, boosts = {}, {}, {}, {}
            for name in fixtures:
                shutil.copy2(INSTALLED_COOKED / name, cooked / name)
                originals[name] = avatar.digest(cooked / name)
                guids[name] = match_map.read_guid(cooked / name)
                keys[name] = editor.find_valid_key(cooked / name, provider)[3]
                if name != NOT_SOCCAR:
                    boosts[name] = _boost_netindices(cooked / name, provider)
            # Sublevels the background brings along must stay untouched.
            for extra in ('NeoTokyo_Buildings_S.upk', 'NeoTokyo_Lights_S.upk'):
                if (INSTALLED_COOKED / extra).is_file():
                    shutil.copy2(INSTALLED_COOKED / extra, cooked / extra)

            config = profiles / 'match-map.json'
            config.write_text(json.dumps({'enabled': False, 'donor': 'Stadium_P.upk'}), encoding='utf-8')
            (profiles / 'map-merge.json').write_text(json.dumps(
                {'enabled': True, 'field': FIELD, 'background': BACKGROUND}), encoding='utf-8')
            args = types.SimpleNamespace(game=game, state=state, config=config, keys=KEYS, parent=os.getpid())

            class FakeProc:
                pid = 99999
                def poll(self): return None
                def terminate(self): pass

            def fake_popen(cmd, **kwargs):
                Path(cmd[cmd.index('--ready') + 1]).write_bytes(b'ready')
                return FakeProc()

            with patch.object(avatar, 'closed', return_value=None), \
                 patch.object(match_map.subprocess, 'Popen', side_effect=fake_popen):
                message = match_map.prepare(args)
                self.assertIn('Map Merge prepared (3 arenas', message)

                # Every Soccar arena, the field arena itself included, now holds
                # the merged field under its own identity.
                for name in (FIELD, BACKGROUND, OTHER):
                    live = cooked / name
                    self.assertNotEqual(avatar.digest(live), originals[name])
                    self.assertEqual(match_map.read_guid(live), guids[name])
                    self.assertEqual(editor.find_valid_key(live, provider)[3], keys[name])
                    self.assertEqual(_boost_netindices(live, provider), boosts[name])
                    _, pkg, _, _, encrypted = editor.resolve_input_package(live, root / ('check_' + name), KEYS.parent)
                    self.assertTrue(encrypted)
                    layout = map_merge.analyze_level(pkg)
                    loaded = [s.package_name for s in layout.streaming if s.always_loaded]
                    self.assertEqual(loaded[0], map_merge.BACKGROUND_PACKAGE)
                    self.assertIn('neotokyo_buildings_s', [n.lower() for n in loaded])
                    self.assertNotIn('stadium_oob_audio_map', [n.lower() for n in loaded])
                self.assertEqual(avatar.digest(cooked / NOT_SOCCAR), originals[NOT_SOCCAR])

                # The background sublevel is a plain package with no match logic.
                background = cooked / (map_merge.BACKGROUND_PACKAGE + '.upk')
                self.assertTrue(background.is_file())
                # The game decrypts every package header and uses DEFAULT_KEY
                # for file names it has no key for.
                self.assertEqual(editor.find_valid_key(background, provider)[3], editor.DEFAULT_KEY)
                summary, meta, chunks, entry_size = map_merge._chunk_table(background, provider)
                encrypted_size = summary.total_header_size - meta.garbage_size - summary.name_offset
                physical_gap = chunks[0].compressed_offset - summary.name_offset - ((encrypted_size + 15) & ~15)
                self.assertEqual(summary.total_header_size, chunks[0].compressed_offset)
                self.assertEqual(encrypted_size, meta.compressed_chunks_offset + 4 + len(chunks) * entry_size)
                self.assertEqual(meta.last_block_size, physical_gap % 16)
                _, bg_pkg, _, _, bg_encrypted = editor.resolve_input_package(background, root / 'check_bg', KEYS.parent)
                self.assertTrue(bg_encrypted)
                self.assertNotEqual(match_map.read_guid(background), guids[BACKGROUND])
                failures = [line for line in editor.format_verify_report(editor.verify_package(bg_pkg)).splitlines()
                            if line.startswith('[ERROR]')
                            # Stock encrypted arenas report this too.
                            and 'is before total_header_size' not in line]
                self.assertEqual(failures, [])
                bg_layout = map_merge.analyze_level(bg_pkg)
                bg_classes = {pkg_class for pkg_class in (
                    bg_pkg.export_class_name(bg_pkg.exports[s.target - 1]) for s in bg_layout.slots
                    if s.export_index == bg_layout.level_export)}
                level_raw = bg_pkg.object_data(bg_pkg.exports[bg_layout.level_export])
                live_actors = {bg_pkg.export_class_name(bg_pkg.exports[s.target - 1]) for s in bg_layout.slots
                               if s.export_index == bg_layout.level_export
                               and struct.unpack_from('<i', level_raw, s.offset)[0] != 0}
                self.assertTrue(bg_classes)
                for gameplay in ('VehiclePickup_Boost_TA', 'GoalVolume_TA', 'PlayerStart_TA', 'Pylon_Soccar_TA'):
                    self.assertNotIn(gameplay, live_actors)
                self.assertTrue(all(target == 0 for offset, target in
                                    map_merge.analyze_level(bg_pkg).game_sequences))

                session = json.loads((state / 'session.json').read_text(encoding='utf-8'))
                self.assertEqual(session['merge'], {'field': FIELD, 'background': BACKGROUND})
                self.assertIn(background.name, session['created'])

                match_map.restore(state, game=game)
                self.assertFalse((state / 'session.json').exists())
                self.assertFalse(background.exists())
                for name in fixtures:
                    self.assertEqual(avatar.digest(cooked / name), originals[name])

                # A second launch reuses the cached merge build.
                began = time.monotonic()
                self.assertIn('Map Merge prepared', match_map.prepare(args))
                self.assertLess(time.monotonic() - began, 10.0)
                match_map.restore(state, game=game)
                self.assertFalse(background.exists())
                for name in fixtures:
                    self.assertEqual(avatar.digest(cooked / name), originals[name])

    def test_background_with_its_own_key_reencrypts_with_default_key(self):
        # Regression: the background was decrypted with DEFAULT_KEY instead of
        # its own key, so Map Merge failed with "Failed to parse compressed
        # chunk table (... Invalid compressed chunk count ...)".
        provider = editor.DecryptionProvider(str(KEYS))
        source = INSTALLED_COOKED / KEYED_BACKGROUND
        if not source.is_file():
            self.skipTest(KEYED_BACKGROUND + ' is not installed')
        if editor.find_valid_key(source, provider)[3] == editor.DEFAULT_KEY:
            self.skipTest(KEYED_BACKGROUND + ' uses DEFAULT_KEY in this game version')
        with tempfile.TemporaryDirectory(prefix='rs-mapmerge-keyed-') as tmpdir:
            root = Path(tmpdir)
            field_out = root / 'out' / FIELD
            background_out = root / 'out' / (map_merge.BACKGROUND_PACKAGE + '.upk')
            summary = map_merge.build(INSTALLED_COOKED / FIELD, source, KEYS, root / 'work',
                                      field_out, background_out)
            self.assertEqual(summary['sublevels'][0], map_merge.BACKGROUND_PACKAGE)
            self.assertEqual(editor.find_valid_key(background_out, provider)[3], editor.DEFAULT_KEY)
            _, chunks_meta, chunks, _ = map_merge._chunk_table(background_out, provider)
            self.assertTrue(chunks)
            _, pkg, _, _, encrypted = editor.resolve_input_package(background_out, root / 'check', KEYS.parent)
            self.assertTrue(encrypted)
            map_merge.analyze_level(pkg)

    def test_disabled_merge_falls_back_to_match_map_settings(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            profiles = Path(tmpdir)
            config = profiles / 'match-map.json'
            config.write_text(json.dumps({'enabled': False}), encoding='utf-8')
            (profiles / 'map-merge.json').write_text(json.dumps({'enabled': False, 'field': FIELD,
                                                                'background': BACKGROUND}), encoding='utf-8')
            args = types.SimpleNamespace(game=profiles, state=profiles / 'state', config=config, keys=KEYS, parent=0)
            (profiles / 'state').mkdir()
            with patch.object(avatar, 'closed', return_value=None):
                self.assertEqual(match_map.prepare(args), 'Match map override is disabled.')


if __name__ == '__main__':
    unittest.main()
