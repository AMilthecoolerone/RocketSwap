"""Verify Products/UnlockContainer bytecode only intercepts RocketSwap-tagged fake drops."""
import os
import re
import struct
import tempfile
import unittest
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'native-cosmetics'))
sys.path.insert(0, str(ROOT / 'tools' / 'CarColorsRuntime'))
sys.path.insert(0, str(ROOT / 'tools' / 'SaveDataBridge'))

import inventory_package
import spawn_item


def _find_projectx_and_keys():
    local_app = Path(os.environ.get('LOCALAPPDATA', '')) / 'RocketSwapRS'
    keys = local_app / 'Keys' / 'keys.txt'
    game_path_file = local_app / 'game-path.txt'
    if keys.is_file() and game_path_file.is_file():
        game_root = Path(game_path_file.read_text('utf-8').strip())
        px = game_root / 'TAGame' / 'CookedPCConsole' / 'ProjectX.upk'
        if px.is_file():
            return px, keys
    return None, None


class DropUnlockRoutingTests(unittest.TestCase):
    def test_drop_prefix_matches_across_python_and_csharp(self):
        prefix = inventory_package.LOCAL_DROP_INSTANCE_PREFIX
        self.assertEqual(len(prefix), 16)
        self.assertRegex(prefix, r'^[0-9a-f]{16}$')
        self.assertEqual(spawn_item.LOCAL_DROP_INSTANCE_PREFIX, prefix)
        self.assertEqual(spawn_item.LOCAL_DROP_UPPER_BITS, int(prefix, 16))

        cs_path = ROOT / 'tools' / 'TitleProxyHost' / 'LocalDropHandler.cs'
        cs_text = cs_path.read_text('utf-8')
        match = re.search(r'LocalDropInstancePrefix\s*=\s*"([0-9a-fA-F]+)"', cs_text)
        self.assertIsNotNone(match, 'LocalDropInstancePrefix constant missing from LocalDropHandler.cs')
        self.assertEqual(match.group(1).lower(), prefix)

    def test_send_message_bytecode_positive_matches_local_drop_prefix(self):
        px_path, keys_path = _find_projectx_and_keys()
        if px_path is None:
            self.skipTest('Local Rocket League ProjectX.upk / keys.txt not available in this environment')

        import rl_upk_editor as editor
        provider = editor.DecryptionProvider(str(keys_path))
        with tempfile.TemporaryDirectory() as td:
            plain = Path(td) / 'ProjectX.plain'
            editor.unpack_package(str(px_path), str(plain), provider)

            for shop_enabled in (False, True):
                pkg = editor.parse_decrypted_package(plain)
                paths = {pkg.resolve_object_path(i): i for i in range(1, len(pkg.exports) + 1)}
                edits = inventory_package.changes(pkg, '0123456789abcdef0123456789abcdef', shop_enabled=shop_enabled)
                send_idx = paths['PsyNetConnection_X.SendMessage']
                send_raw = edits[send_idx]
                _, code_size = struct.unpack_from('<II', send_raw, 40)
                code = send_raw[48:48 + code_size]

                # Must NOT use the broken negative check against 16 zeros (real Psyonix 128-bit drops have non-zero UpperBits).
                self.assertNotIn(b'0000000000000000\x00', code)

                # Must positive-match (0x9b = NotEqual_IntInt against -1) case-insensitively (0x28, 0x27)
                # on RocketSwap's dedicated 64-bit drop prefix.
                prefix_needle = (
                    b'\x1f' + inventory_package.LOCAL_DROP_INSTANCE_PREFIX.encode('ascii') + b'\x00'
                    + b'\x28\x27\x1d\xff\xff\xff\xff\x16'
                    + b'\x1d\xff\xff\xff\xff\x16'
                )
                pos = code.find(prefix_needle)
                self.assertGreater(pos, 0, f'Missing case-insensitive prefix InStr check (shop_enabled={shop_enabled})')
                # Ensure the enclosing comparison is NotEqual_IntInt (0x9b), not EqualEqual_IntInt (0x9a),
                # right before the InStr call (0xd1).
                window = code[max(0, pos - 40):pos]
                self.assertIn(b'\x9b\xd1', window, f'Expected positive InStr != -1 check (shop_enabled={shop_enabled})')
                self.assertNotIn(b'\x9a\xd1', window, f'Found inverted InStr == -1 check (shop_enabled={shop_enabled})')


if __name__ == '__main__':
    unittest.main()
