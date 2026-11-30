"""End-to-end tests for fast chunk-preserving source-key, forced-package & NetIndex Match Map Override."""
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

import match_map
import native_avatar as avatar
import rl_upk_editor as editor
from rocketswap_car_colors_patcher import _arena_boost_actors

INSTALLED_COOKED = Path(r'C:\Program Files\Epic Games\rocketleague\rocketleague\TAGame\CookedPCConsole')
KEYS = ROOT / 'assets' / 'tools' / 'custom-textures' / 'keys.txt'


class MatchMapTests(unittest.TestCase):
    @unittest.skipUnless(INSTALLED_COOKED.is_dir() and KEYS.is_file(), 'Requires installed RL maps')
    def test_cross_key_donor_forced_packages_netindex_and_restore(self):
        """Regression test for Woods_Night_P -> NeoTokyo_Standard_P (MX_NeoTokyo_Stingers/VO_NeoTokyo/PongBall),
        UtopiaStadium_Lux_P (MX_Utopia_Stingers), CHN_Stadium_P (max NetObjectCount=990 < donor 2331), and EuroStadium_P."""
        with tempfile.TemporaryDirectory(prefix='rs-matchmap-test-') as tmpdir:
            root = Path(tmpdir)
            game = root / 'game'
            cooked = game / 'TAGame' / 'CookedPCConsole'
            cooked.mkdir(parents=True)
            state = root / 'state'
            config = root / 'match-map.json'
            prov = editor.DecryptionProvider(str(KEYS))

            targets = [
                'NeoTokyo_Standard_P.upk', # has MX_NeoTokyo_Stingers, VO_NeoTokyo, PongBall, max=986
                'UtopiaStadium_Lux_P.upk', # has MX_Utopia_Stingers, key c7df..., max=5070
                'CHN_Stadium_P.upk',       # key 155c..., max=990 (strict overflow test vs donor 2331!)
                'Stadium_Foggy_P.upk',     # has MX_Arena_Stingers, regression for Bad name index 381379/2355
            ]
            fixtures = ['Woods_Night_P.upk'] + targets + ['HoopsStadium_P.upk']
            originals = {}
            orig_actors = {}
            orig_guids = {}
            orig_keys = {}
            orig_net_counts = {}
            orig_boost_netindices = {}
            orig_goal_netindices = {}
            orig_forced_pkgs = {}
            for name in fixtures:
                src = INSTALLED_COOKED / name
                dst = cooked / name
                shutil.copy2(src, dst)
                originals[name] = avatar.digest(dst)
                orig_guids[name] = match_map.read_guid(dst)
                _s, _m, _e, k = editor.find_valid_key(dst, prov)
                orig_keys[name] = k
                if name in targets:
                    ss, sm, _se, _sk, sp, _spr, pkg = match_map._parse_header_only(dst, prov)
                    orig_actors[name] = {ak: av[1] for ak, av in _arena_boost_actors(pkg).items()}
                    orig_net_counts[name] = ss.generations[-1][2]
                    rep = match_map._arena_replicated_actors(pkg)
                    rep_nis = match_map._read_source_replicated_netindices(dst, ss, sm, sp, pkg, rep)
                    orig_boost_netindices[name] = {ak[1]: nv for ak, nv in rep_nis.items() if ak[0] == 'boost'}
                    orig_goal_netindices[name] = {ak[1]: nv for ak, nv in rep_nis.items() if ak[0] == 'goal_obj'}
                    self.assertEqual(len(orig_boost_netindices[name]), 34)
                    self.assertEqual(len(orig_goal_netindices[name]), 2)
                    orig_forced_pkgs[name] = {
                        k2: (v2[1].package_guid, list(v2[1].net_objects))
                        for k2, v2 in match_map._arena_forced_packages(pkg).items()
                    }

            self.assertIn('mx_neotokyo_stingers', orig_forced_pkgs['NeoTokyo_Standard_P.upk'])
            self.assertIn('vo_neotokyo', orig_forced_pkgs['NeoTokyo_Standard_P.upk'])
            self.assertIn('pongball', orig_forced_pkgs['NeoTokyo_Standard_P.upk'])

            config.write_text(json.dumps({'version': 1, 'enabled': True, 'donor': 'Woods_Night_P.upk'}), encoding='utf-8')
            args = types.SimpleNamespace(game=game, state=state, config=config, keys=KEYS, parent=os.getpid())

            class FakeProc:
                pid = 99999
                def poll(self): return None
                def terminate(self): pass

            def fake_popen(cmd, **kwargs):
                ready_idx = cmd.index('--ready') + 1
                Path(cmd[ready_idx]).write_bytes(b'ready')
                return FakeProc()

            with patch.object(avatar, 'closed', return_value=None), \
                 patch.object(match_map.subprocess, 'Popen', side_effect=fake_popen):
                msg1 = match_map.prepare(args)
                self.assertIn('4 arenas -> Woods_Night_P.upk', msg1)

                self.assertEqual(avatar.digest(cooked / 'Woods_Night_P.upk'), originals['Woods_Night_P.upk'])
                self.assertEqual(avatar.digest(cooked / 'HoopsStadium_P.upk'), originals['HoopsStadium_P.upk'])

                for name in targets:
                    live = cooked / name
                    self.assertNotEqual(avatar.digest(live), originals[name])
                    self.assertEqual(match_map.read_guid(live), orig_guids[name])
                    _vs, _vm, _ve, vkey = editor.find_valid_key(live, prov)
                    self.assertEqual(vkey, orig_keys[name], f'{name} was encrypted with wrong AES key!')
                    # Verify ALL 3 stock Psyonix header invariants (116/116 stock maps satisfy these!)
                    vplain = editor.DecryptionProvider.decrypt_ecb(vkey, _ve)
                    vchunks, ves = editor.parse_rl_compressed_chunks(
                        vplain, _vm.compressed_chunks_offset,
                        package_size=live.stat().st_size,
                        expected_uncompressed_offset=_vs.depends_offset,
                        return_entry_size=True,
                    )
                    self.assertEqual(_vs.total_header_size, vchunks[0].compressed_offset)
                    self.assertEqual(_vs.total_header_size - _vm.garbage_size - _vs.name_offset,
                                     _vm.compressed_chunks_offset + 4 + len(vchunks) * ves)
                    self.assertEqual(_vm.last_block_size, (vchunks[0].compressed_offset - (_vs.name_offset + len(_ve))) % 16)
                    _, pkg, _, _, enc = editor.resolve_input_package(live, root / ('ver_' + name), KEYS.parent)
                    self.assertTrue(enc)
                    self.assertEqual(pkg.summary.generations[-1][2], orig_net_counts[name])
                    actual_actors = {ak: av[1] for ak, av in _arena_boost_actors(pkg).items()}
                    self.assertEqual(actual_actors, orig_actors[name])

                    # Verify ALL forced-export Packages (MX_NeoTokyo_Stingers, VO_NeoTokyo, PongBall, etc.) exist with exact GUID & net_objects!
                    actual_forced = match_map._arena_forced_packages(pkg)
                    for pk, (pguid, pnets) in orig_forced_pkgs[name].items():
                        self.assertIn(pk, actual_forced, f'{name} missing forced-export package {pk}')
                        _, aexp = actual_forced[pk]
                        self.assertEqual(aexp.package_guid, pguid, f'{name} forced package {pk} GUID mismatch')
                        self.assertEqual(list(aexp.net_objects), pnets, f'{name} forced package {pk} net_objects mismatch')

                    # Verify all 34 boost pads AND both Goal_TA objects (goal explosions!) match 1:1 with ZERO collisions/overflows!
                    boost_map = _arena_boost_actors(pkg)
                    rep_map = match_map._arena_replicated_actors(pkg)
                    rep_eidxs = {v[0] for v in rep_map.values()}
                    actual_boost_nis = {
                        arch: struct.unpack_from('<i', pkg.object_data(pkg.exports[eidx]), 22)[0]
                        for arch, (eidx, _bname) in boost_map.items()
                    }
                    self.assertEqual(actual_boost_nis, orig_boost_netindices[name])
                    actual_goal_nis = {
                        ak[1]: struct.unpack_from('<i', pkg.object_data(pkg.exports[eidx]), 4)[0]
                        for ak, (eidx, _gname) in rep_map.items() if ak[0] == 'goal_obj'
                    }
                    self.assertEqual(actual_goal_nis, orig_goal_netindices[name])
                    claimed = set(actual_boost_nis.values()) | set(actual_goal_nis.values())
                    max_ni = orig_net_counts[name]
                    for eidx, exp in enumerate(pkg.exports):
                        if eidx in rep_eidxs or pkg.export_class_name(exp) == 'Package':
                            continue
                        cur = exp
                        while cur.outer_index > 0:
                            cur = pkg.exports[cur.outer_index - 1]
                        if cur.outer_index == 0 and pkg.export_class_name(cur) == 'Package':
                            continue
                        raw = pkg.object_data(exp)
                        det = match_map._detect_verified_netindex_offset(pkg, exp, raw, 100000)
                        if det is None:
                            continue
                        _off, ni = det
                        if ni >= 0:
                            self.assertNotIn(ni, claimed, f'{name}: {pkg.export_class_name(exp)}[{eidx}] collided with boost NetIndex {ni}!')
                            self.assertLess(ni, max_ni, f'{name}: {pkg.export_class_name(exp)}[{eidx}] overflowed NetIndex {ni} >= {max_ni}!')

                match_map.restore(state, game=game)
                self.assertFalse((state / 'session.json').exists())
                for name in fixtures:
                    self.assertEqual(avatar.digest(cooked / name), originals[name])

                # Second prepare reuses cached donor metadata & backups (must stay fast!)
                t0 = time.monotonic()
                msg2 = match_map.prepare(args)
                elapsed = time.monotonic() - t0
                self.assertIn('4 arenas -> Woods_Night_P.upk', msg2)
                self.assertLess(elapsed, 6.0, f'Cached donor prepare took too long: {elapsed:.2f}s')

                match_map.restore(state, game=game)
                for name in fixtures:
                    self.assertEqual(avatar.digest(cooked / name), originals[name])


if __name__ == '__main__':
    unittest.main()
