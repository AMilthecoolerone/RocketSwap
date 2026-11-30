from pathlib import Path
import struct
import unittest
import native_ping as ping
import rl_upk_editor as editor

ROOT = Path(__file__).resolve().parents[2]


class PingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.package = editor.parse_decrypted_package(ROOT/'diagnostics/update-10897/Engine.decrypted.upk')

    def test_disabled_and_legacy_settings_do_not_patch(self):
        for config in ({}, {'enabled':True}, {'preferencesVersion':1,'enabled':False}):
            self.assertIsNone(ping.settings(config))

    def test_invalid_ranges_rejected(self):
        for low, high in ((-1,0),(0,1000),(11,10),(True,1),(0,'10')):
            with self.assertRaises(ValueError): ping.settings(dict(preferencesVersion=1,enabled=True,minimum=low,maximum=high))

    def test_fixed_and_range_preserve_rpc_and_original_measurement(self):
        for low, high in ((0,0),(999,999),(0,999),(50,100)):
            with self.subTest(low=low,high=high):
                index, result = ping.patch_function(self.package, low, high)
                original = self.package.object_data(self.package.exports[index-1])
                size = struct.unpack_from('<i',result,44)[0]; script=result[48:48+size]
                self.assertEqual(result[:40],original[:40])
                self.assertEqual(result[48+size:],original[48+len(ping.SCRIPT):])
                self.assertEqual(script[3:37],ping.SCRIPT[3:37])
                self.assertEqual(script[40:104],ping.SCRIPT[40:104])
                self.assertEqual(struct.unpack_from('<H',script,1),struct.unpack_from('<H',script,38))
                # Sender guards, local ExactPing update, reporting cadence,
                # RPC target, return and networking metadata all survive.
                self.assertEqual(script[-4:],ping.SCRIPT[-4:])

    def test_unknown_function_is_not_patched(self):
        original=self.package.object_data
        try:
            self.package.object_data=lambda export: original(export)[:48]+b'unknown'
            with self.assertRaises(ValueError): ping.patch_function(self.package,100,100)
        finally: self.package.object_data=original


if __name__ == '__main__': unittest.main()
