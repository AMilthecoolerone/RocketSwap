"""Every helper must accept the same original TAGame.upk files.

A file missing from one list makes only that helper treat a normal Rocket League
update as an unknown change, while the others keep working.
"""
from pathlib import Path
import re
import sys
import unittest

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS/'native-cosmetics'), str(TOOLS/'CarColorsRuntime'),
                str(TOOLS/'custom-texture-runtime/Backend')]
import car_color_session  # noqa: E402
import native_underglow  # noqa: E402
import probe_underglow_tab  # noqa: E402


def swapper_hashes():
    source = (TOOLS/'SwapperBridge/Program.cs').read_text('utf-8')
    body = source.split('static bool IsVerifiedStockTagame(', 1)[1].split('.Contains(hash', 1)[0]
    return set(re.findall(r'"([0-9a-f]{64})"', body))


class StockTagameListTests(unittest.TestCase):
    def test_every_helper_knows_the_same_files(self):
        expected = set(car_color_session.STOCK_HASHES)
        self.assertEqual(swapper_hashes(), expected, 'tools/SwapperBridge/Program.cs')
        self.assertEqual({native_underglow.STOCK['TAGame.upk'], *native_underglow.UPDATED_TAGAME}, expected,
                         'tools/native-cosmetics/native_underglow.py')
        self.assertEqual(probe_underglow_tab.SUPPORTED_HASHES, expected,
                         'tools/native-cosmetics/probe_underglow_tab.py')


if __name__ == '__main__':
    unittest.main()
