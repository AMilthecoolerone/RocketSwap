import unittest
import zlib
from pathlib import Path
import reward_level as reward

ROOT = Path(__file__).resolve().parents[2]
MOVIE = ROOT / 'tools/menu-ticker-runtime/work/current-2026-09/0-GFxShell_SF-CodeLibrary.gfx'

class RewardTests(unittest.TestCase):
    def test_wins_and_combined(self):
        original = MOVIE.read_bytes()
        for wins in range(11):
            for level in (-1, 0, 8):
                patched = reward.patch_movie(original, level, wins)
                start, end = reward.doabc_range(patched)
                abc = patched[start:end]
                info = reward.abclib.locate(abc, 'SeasonReward', 'Wins', static=True)
                _, size, offset = info['bodies'][info['target']]
                self.assertEqual(abc[offset+size-3:offset+size], bytes((0x24,wins,0x48)))
                self.assertEqual(reward.patch_movie(patched, level, wins), patched)
                if level == -1:
                    self.assertEqual(patched[:start+offset], original[:start+offset])
                    self.assertEqual(patched[start+offset+size:], original[start+offset+size:])
        for wins in (-1, 11):
            with self.assertRaises(ValueError): reward.patch_movie(original, 8, wins)
    def test_compressed_movie(self):
        original = MOVIE.read_bytes()
        compressed = b'CFX' + original[3:8] + zlib.compress(original[8:], 1) + bytes(4096)
        for level in range(9):
            patched = reward.patch_movie(compressed, level)
            self.assertEqual(len(patched), len(compressed))
            self.assertEqual(zlib.decompress(patched[8:]), reward.patch_movie(original, level)[8:])
    def test_all_levels_and_reapply(self):
        original = MOVIE.read_bytes()
        for level in range(9):
            with self.subTest(level=level):
                patched = reward.patch_movie(original, level)
                self.assertEqual(len(patched), len(original))
                start, end = reward.doabc_range(patched)
                abc = patched[start:end]
                info = reward.abclib.locate(abc, 'SeasonReward', 'Level', static=True)
                _, size, offset = info['bodies'][info['target']]
                self.assertEqual(abc[offset+size-3:offset+size], bytes((0x24,level,0x48)))
                self.assertEqual(reward.patch_movie(patched, level), patched)
                self.assertEqual(reward.patch_movie(patched, 0), reward.patch_movie(original, 0))
                # Every byte outside the one getter must remain unchanged.
                self.assertEqual(patched[:start+offset], original[:start+offset])
                self.assertEqual(patched[start+offset+size:], original[start+offset+size:])
    def test_invalid(self):
        original = MOVIE.read_bytes()
        for value in (-1,9,22):
            with self.assertRaises(ValueError): reward.patch_movie(original, value)
        with self.assertRaises(ValueError): reward.patch_movie(b'bad fixture', 5)

if __name__ == '__main__': unittest.main()
