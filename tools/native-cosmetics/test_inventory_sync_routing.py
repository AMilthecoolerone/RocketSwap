"""The game reports its official inventory, so spawned items are sent after it and not before."""
import struct
import tempfile
import unittest
from pathlib import Path

from test_drop_unlock_routing import ROOT, _find_projectx_and_keys
import inventory_package

RELAY = ROOT / 'tools' / 'TitleProxyHost' / 'HttpInventoryDelivery.cs'


def text(value):
    return b'\x1f' + value.encode('ascii') + b'\0'


class InventorySyncRoutingTests(unittest.TestCase):
    def test_script_and_relay_use_the_same_names(self):
        relay = RELAY.read_text('utf-8')
        script = Path(inventory_package.__file__).read_text('utf-8')
        for name in ('RocketSwap/InventorySync 1', 'PsyInventorySync', 'XPInfoResponse', 'ProductData'):
            self.assertIn(name, relay)
            self.assertIn(name, script)

    def test_received_replies_are_reported_after_the_game_handled_them(self):
        package_path, keys = _find_projectx_and_keys()
        if package_path is None:
            self.skipTest('Local Rocket League ProjectX.upk / keys.txt not available in this environment')
        import rl_upk_editor as editor
        with tempfile.TemporaryDirectory() as folder:
            plain = Path(folder) / 'ProjectX.plain'
            editor.unpack_package(str(package_path), str(plain), editor.DecryptionProvider(str(keys)))
            for shop_enabled in (False, True):
                with self.subTest(shop_enabled=shop_enabled):
                    package = editor.parse_decrypted_package(plain)
                    index = next(i for i in range(1, len(package.exports) + 1)
                                 if package.resolve_object_path(i) == 'PsyNetConnection_X.ReceiveMessage')
                    stock = package.object_data(package.exports[index - 1])
                    stock_size = struct.unpack_from('<I', stock, 44)[0]
                    raw = inventory_package.changes(package, '0' * 32, shop_enabled=shop_enabled)[index]
                    code = raw[48:48 + struct.unpack_from('<I', raw, 44)[0]]
                    # The game's own handling runs first and is unchanged.
                    self.assertTrue(code.startswith(stock[48:48 + stock_size - 3]))
                    order = [code.index(text(name)) for name in
                             ('PsyService', '"XPInfoResponse"', '"ProductData"', 'PsyInventorySync',
                              'ContainerDrops', 'RocketSwap/DropCache 1', 'RocketSwap/InventorySync 1')]
                    self.assertEqual(order, sorted(order))
                    # Wallet and shop replies keep their own route with the mark on them.
                    self.assertEqual(text('RocketSwap/ShopCache 1') in code, shop_enabled)
                    # Nothing below the stock code runs without the local HTTP inbox.
                    self.assertEqual(code[stock_size - 3], 0x07)


if __name__ == '__main__':
    unittest.main()
