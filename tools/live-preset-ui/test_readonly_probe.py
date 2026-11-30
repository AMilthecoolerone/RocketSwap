import json
import os
from pathlib import Path
import shutil
import socket
import tempfile
import unittest
from unittest.mock import patch
import run_readonly_probe as p

ROOT=Path(__file__).resolve().parents[2]
PATCHED=ROOT/'assets/tools/menu-ticker/GFxShell_SF.current.upk'

def stand_in(folder):
    # A same-size stand-in for the original game package (the real file is not in the repo).
    path=Path(folder)/'GFxShell.stand-in.upk';path.write_bytes(bytes(b^0xFF for b in PATCHED.read_bytes()));return path

class ReadOnlyProbeChecks(unittest.TestCase):
    def test_install_and_exact_restore_on_a_workspace_copy(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            root=Path(directory);live=root/'TAGame/CookedPCConsole/GFxShell_SF.upk';live.parent.mkdir(parents=True)
            original=stand_in(root)
            shutil.copy2(original,live);before=live.read_bytes()
            with patch.object(p.recovery,'require_closed'),patch.object(p,'EXPECTED_ORIGINAL',p.recovery.digest(original)):
                manifest=p.install(live,PATCHED,root/'recovery')
                self.assertNotEqual(before,live.read_bytes());self.assertEqual((root/'recovery/GFxShell.original.upk').read_bytes(),before)
                p.restore(manifest);self.assertEqual(before,live.read_bytes());self.assertTrue(json.loads(manifest.read_text())['restored'])
    def test_restoration_preserves_a_package_changed_outside_probe(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            root=Path(directory);live=root/'TAGame/CookedPCConsole/GFxShell_SF.upk';live.parent.mkdir(parents=True)
            original=stand_in(root);shutil.copy2(original,live)
            with patch.object(p.recovery,'require_closed'),patch.object(p,'EXPECTED_ORIGINAL',p.recovery.digest(original)):
                manifest=p.install(live,PATCHED,root/'recovery');live.write_bytes(b'outside-update')
                with self.assertRaises(ValueError):p.restore(manifest)
                self.assertEqual(live.read_bytes(),b'outside-update');self.assertTrue((root/'recovery/GFxShell.original.upk').exists())
    def test_game_running_rejects_install_before_touching_files(self):
        with patch.object(p.recovery,'require_closed',side_effect=OSError('game running')):
            with self.assertRaises(OSError):p.install(Path('missing'),Path('missing'),Path('missing'))
    def test_tcp_owner_check_rejects_an_ordinary_program(self):
        with socket.socket() as server,socket.socket() as client:
            server.bind(('127.0.0.1',0));server.listen(1);client.connect(server.getsockname());peer,_=server.accept()
            try:
                with patch.object(p,'PORT',server.getsockname()[1]):self.assertIsNone(p.game_client_pid(client.getsockname()[1]))
            finally:peer.close()

if __name__=='__main__':unittest.main()
