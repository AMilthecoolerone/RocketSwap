"""Synthetic restore/error tests; never locates or modifies the installed game."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / 'Backend'))
import rocketswap_custom_texture_injector as runtime


class RestoreSafety(unittest.TestCase):
    def test_restore_exact_bytes(self):
        with tempfile.TemporaryDirectory(prefix='rs-texture-test-') as temp:
            root = Path(temp)
            target, backup, record = root/'test.tfc', root/'range.bin', root/'record.json'
            target.write_bytes(b'abcXXXghiAPPENDED')
            backup.write_bytes(b'def')
            record.write_text(json.dumps({'ranges': [{'filePath': str(target), 'backupFile': str(backup),
                'offset': 3, 'size': 3, 'originalSha256': hashlib.sha256(b'def').hexdigest()}],
                'truncates': [{'filePath': str(target), 'size': 9}]}))
            self.assertEqual(runtime.restore_range_record(record), 2)
            self.assertEqual(target.read_bytes(), b'abcdefghi')
            self.assertFalse(record.exists())

    def test_corrupt_backup_leaves_target_and_record(self):
        with tempfile.TemporaryDirectory(prefix='rs-texture-test-') as temp:
            root = Path(temp)
            target, backup, record = root/'test.tfc', root/'range.bin', root/'record.json'
            target.write_bytes(b'unchanged'); backup.write_bytes(b'bad')
            record.write_text(json.dumps({'ranges': [{'filePath': str(target), 'backupFile': str(backup),
                'offset': 0, 'size': 3, 'originalSha256': hashlib.sha256(b'yes').hexdigest()}]}))
            with self.assertRaises(ValueError): runtime.restore_range_record(record)
            self.assertEqual(target.read_bytes(), b'unchanged')
            self.assertTrue(record.exists())

    def test_missing_restore_record_does_not_claim_original_restored(self):
        with tempfile.TemporaryDirectory(prefix='rs-texture-test-') as temp:
            root = Path(temp); (root/'active-pack.txt').write_text('Applied ball')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                code = runtime.restore_config_record({}, root, 'restore_ball', 'Ball')
            self.assertNotEqual(code, 0)
            self.assertFalse(json.loads(output.getvalue())['success'])
            self.assertTrue((root/'active-pack.txt').exists())

    def test_helper_rejects_bad_config_with_structured_error(self):
        root = Path(__file__).resolve().parents[2]
        helper = root/'assets/tools/custom-textures/runtime/rocketswap_custom_texture_injector.exe'
        with tempfile.TemporaryDirectory(prefix='rs-texture-test-') as temp:
            job = Path(temp)/'invalid.json'
            for config in ([], {'action': 'not-an-action'}, {'action': 'apply_ball'}):
                job.write_text(json.dumps(config))
                run = subprocess.run([str(helper), '--config', str(job)], capture_output=True, text=True, timeout=15)
                self.assertNotEqual(run.returncode, 0)
                self.assertFalse(json.loads(run.stdout.strip().splitlines()[-1])['success'])
                self.assertNotIn('Traceback', run.stderr)


if __name__ == '__main__': unittest.main()
