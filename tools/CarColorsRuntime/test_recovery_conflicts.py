import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import car_color_session as session


class RecoveryConflicts(unittest.TestCase):
    def check_recovery(self, stock=False, corrupt=False):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            live, recovery = root/'TAGame.upk', root/'recovery'
            folder, manifest, backup = session.recovery_paths(live, recovery)
            folder.mkdir(parents=True)
            original = b'lower appearance layer'
            backup.write_bytes(b'broken' if corrupt else original)
            live.write_bytes(b'verified stock' if stock else b'unknown external changes')
            original_hash = hashlib.sha256(original).hexdigest()
            state = dict(source=str(live.resolve()), original=original_hash,
                         applied=hashlib.sha256(b'custom colors').hexdigest())
            manifest.write_text(json.dumps(state))
            stock_hash = hashlib.sha256(b'verified stock').hexdigest()
            with patch.object(session, 'STOCK_HASHES', {stock_hash}), \
                    patch.object(session, 'game_running', return_value=False):
                if stock and not corrupt:
                    session.restore(live, recovery)
                    session.restore(live, recovery)
                    self.assertFalse(manifest.exists())
                    archives = list(recovery.glob('*.restored-*'))
                    self.assertEqual(len(archives), 1)
                    self.assertEqual((archives[0]/'original.upk').read_bytes(), original)
                    self.assertEqual(json.loads((archives[0]/'session.json').read_text()), state)
                else:
                    with self.assertRaisesRegex(ValueError, 'failed verification' if corrupt and stock else 'changed outside') as failure:
                        session.restore(live, recovery)
                    if not stock:
                        self.assertIn('Current SHA256: ' + session.patcher.sha256(live), str(failure.exception))
                        self.assertIn('original SHA256: ' + original_hash, str(failure.exception))
                    self.assertTrue(manifest.is_file())
                    self.assertTrue(backup.is_file())
            self.assertEqual(live.read_bytes(), b'verified stock' if stock else b'unknown external changes')

    def test_already_restored_stock_archives_lower_layer_without_reinstalling_it(self):
        self.check_recovery(stock=True)

    def test_unknown_change_is_never_overwritten_or_retired(self):
        self.check_recovery()

    def test_corrupt_backup_is_retained_even_when_live_is_stock(self):
        self.check_recovery(stock=True, corrupt=True)

    def test_dec17_stock_tagame_hash_is_recognized(self):
        self.assertIn(
            'a2ddd009f8d6266ae39199375f8646466714d8bb9127187d90e306b52ec04eea',
            session.STOCK_HASHES,
        )


if __name__ == '__main__':
    unittest.main()
