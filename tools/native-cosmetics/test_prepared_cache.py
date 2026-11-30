from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from prepared_cache import PreparedCache


class CacheTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name); self.built = self.root/'built'; self.built.mkdir()
        self.output = self.root/'out'; self.output.mkdir()
        self.identity = patch('prepared_cache.implementation', return_value='verified-builder')
        self.identity.start(); self.addCleanup(self.identity.stop)
        self.cache = PreparedCache(self.root/'cache', {'game':'version-a', 'pixels':'image-a'})
        for name in ('a.upk', 'b.upk'): (self.built/name).write_bytes(name.encode()*31)

    def test_cache_roundtrip(self):
        self.assertFalse(self.cache.load(self.output, ['a.upk', 'b.upk']))
        self.cache.save(self.built, ['a.upk', 'b.upk'])
        self.assertTrue(self.cache.load(self.output, ['a.upk', 'b.upk']))
        self.assertEqual((self.output/'a.upk').read_bytes(), (self.built/'a.upk').read_bytes())

    def test_corruption_never_reaches_staging(self):
        self.cache.save(self.built, ['a.upk', 'b.upk'])
        (self.cache.path/'b.upk').write_bytes(b'truncated')
        self.assertFalse(self.cache.load(self.output, ['a.upk', 'b.upk']))
        self.assertEqual(list(self.output.iterdir()), [])

    def test_game_picture_and_builder_changes_invalidate(self):
        self.cache.save(self.built, ['a.upk', 'b.upk'])
        for inputs in ({'game':'version-b','pixels':'image-a'}, {'game':'version-a','pixels':'image-b'}):
            self.assertFalse(PreparedCache(self.root/'cache', inputs).load(self.output, ['a.upk','b.upk']))
        with patch('prepared_cache.implementation', return_value='new-builder'):
            self.assertFalse(PreparedCache(self.root/'cache', {'game':'version-a','pixels':'image-a'}).load(self.output, ['a.upk','b.upk']))

    def test_incomplete_publication_and_wrong_file_list_rebuild(self):
        self.cache.save(self.built, ['a.upk','b.upk'])
        self.assertFalse(self.cache.load(self.output, ['a.upk']))
        (self.cache.path/'manifest.json').unlink()
        self.assertFalse(self.cache.load(self.output, ['a.upk','b.upk']))


if __name__ == '__main__': unittest.main()
