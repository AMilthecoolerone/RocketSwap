import errno
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import tempfile
import shutil
import subprocess
import sys
import unittest
from unittest.mock import patch
import session_recovery as recovery
import spawn_item as s
from test_session_recovery import fixture


class CleanupFailures(unittest.TestCase):
    def test_unexpected_cli_error_keeps_structured_result_and_cause(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            marker = root/'RocketSwapRS/IntroLogo/installed.json'
            marker.parent.mkdir(parents=True)
            marker.write_text('{}')
            result = subprocess.run([sys.executable, str(Path(s.__file__).resolve()), '--restore-session'],
                env=dict(os.environ, LOCALAPPDATA=temp), capture_output=True, text=True, timeout=30)
            self.assertNotEqual(result.returncode, 0)
            failure = json.loads(result.stdout)
            self.assertFalse(failure['success'])
            self.assertIn('[RS-R04]', failure['message'])
            self.assertIn("KeyError: 'webCache'", failure['technicalReason'])
            self.assertTrue(marker.is_file())

    def test_inventory_transactions_do_not_require_optional_metadata_copying(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = root/'RocketSwapRS'
            data.mkdir()
            save = root/'profile.save'
            fixture(save, 123456, 987654)
            (data/'spawned-local-products.json').write_text(json.dumps([
                s.local_product_document(4284, 0, 123456, 1234)]))
            original_time = save.stat().st_mtime_ns
            with ExitStack() as stack, patch.dict(os.environ, LOCALAPPDATA=temp), \
                    patch.object(recovery, 'game_running', return_value=False), \
                    patch('shutil.copystat', side_effect=OSError(errno.EINVAL, 'Invalid argument')):
                if hasattr(shutil, '_winapi'):
                    stack.enter_context(patch('shutil._winapi.CopyFile2',
                        side_effect=OSError(errno.EINVAL, 'Invalid argument')))
                self.assertEqual(recovery.restore_session(save)['removed'], 1)
                self.assertEqual(save.stat().st_mtime_ns, original_time)
                self.assertEqual(recovery.prepare_session(save)['prepared'], 1)
                self.assertEqual(save.stat().st_mtime_ns, original_time)
                # A second prepare is unchanged; its staging copy also must
                # not require copying optional filesystem metadata.
                self.assertEqual(recovery.prepare_session(save)['prepared'], 0)

    def test_missing_webcache_is_already_clean(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            marker = root/'IntroLogo/installed.json'
            marker.parent.mkdir()
            cache = root/'Cache/WebCache'
            marker.write_text(json.dumps(dict(webCache=str(cache), files=[dict(
                name='brand.bin', originalSha256='0'*64, installedSha256='1'*64)])))
            with patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(recovery.restore_webcache(root), 0)
            self.assertFalse(marker.exists())
            self.assertFalse(cache.exists())

    def test_missing_backup_of_live_branding_has_context_and_preserves_journal(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            marker = root/'IntroLogo/installed.json'
            marker.parent.mkdir()
            live = root/'Cache/WebCache/brand.bin'
            live.parent.mkdir(parents=True)
            live.write_bytes(b'branded')
            marker.write_text(json.dumps(dict(webCache=str(live.parent), files=[dict(
                name=live.name, originalSha256='0'*64,
                installedSha256=hashlib.sha256(b'branded').hexdigest())])))
            with patch.object(recovery, 'game_running', return_value=False):
                with self.assertRaisesRegex(OSError, 'WebCache recovery backup is missing'):
                    recovery.restore_webcache(root)
            self.assertTrue(marker.is_file())
            self.assertEqual(live.read_bytes(), b'branded')


if __name__ == '__main__':
    unittest.main()
