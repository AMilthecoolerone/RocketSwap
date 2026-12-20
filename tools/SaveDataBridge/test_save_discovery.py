import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import spawn_item
import save_profiles
from nixwrap.save_file._validation import SaveProblem
from test_game_preset_slots import fixture


class SaveDiscoveryTests(unittest.TestCase):
    def test_launcher_selection_precedes_timestamp_ranking(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp)
            base = home / 'Documents' / 'My Games' / 'Rocket League' / 'TAGame'
            steam = base / 'SaveData' / 'DBE_Production' / 'steam.save'
            epic = base / 'SaveDataEpic' / 'DBE_Production' / 'epic.save'
            for path, stamp in ((steam, 200), (epic, 100)):
                path.parent.mkdir(parents=True)
                fixture(path)
                os.utime(path, (stamp, stamp))
            with patch('ctypes.windll.shell32.SHGetFolderPathW', return_value=1), patch.object(Path, 'home', return_value=home), patch.dict(os.environ, {'LOCALAPPDATA':tmp}, clear=True), patch.object(save_profiles, 'steam_account', return_value=''):
                with save_profiles.using(platform='steam'):
                    self.assertEqual(spawn_item.locate_latest_save(), steam)
                with save_profiles.using(platform='epic'):
                    self.assertEqual(spawn_item.locate_latest_save(), epic)
                with save_profiles.using():
                    self.assertEqual(spawn_item.locate_latest_save(),steam)

    def test_access_failure_is_not_reported_as_missing_save(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp)
            path = home / 'Documents' / 'My Games' / 'Rocket League' / 'TAGame' / 'SaveData' / 'DBE_Production' / 'locked.save'
            path.parent.mkdir(parents=True)
            path.touch()
            original_stat = Path.stat
            def stat(candidate, *args, **kwargs):
                if candidate.name == 'locked.save':
                    raise PermissionError('OneDrive save access denied')
                return original_stat(candidate, *args, **kwargs)
            with patch('ctypes.windll.shell32.SHGetFolderPathW', return_value=1), patch.object(Path, 'home', return_value=home), patch.dict(os.environ, {'LOCALAPPDATA':tmp}, clear=True), patch.object(Path, 'stat', stat):
                with save_profiles.using(),self.assertRaises(SaveProblem) as caught:
                    spawn_item.locate_latest_save()
                self.assertEqual(caught.exception.outcome,'temporarily_unavailable')

    def test_redirected_onedrive_save(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp)
            expected = home / 'Cloud Docs' / 'Documents' / 'My Games' / 'Rocket League' / 'TAGame' / 'SaveDataEpic' / 'DBE_Production' / 'test.save'
            expected.parent.mkdir(parents=True)
            fixture(expected)
            with patch('ctypes.windll.shell32.SHGetFolderPathW', return_value=1), patch.object(Path, 'home', return_value=home), patch.dict(os.environ, {'OneDrive': str(home / 'Cloud Docs'),'LOCALAPPDATA':tmp}, clear=True):
                with save_profiles.using(platform='epic'):
                    self.assertEqual(spawn_item.locate_latest_save(), expected)

    def test_missing_save_explains_next_step(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch('ctypes.windll.shell32.SHGetFolderPathW', return_value=1), patch.object(Path, 'home', return_value=Path(tmp)), patch.dict(os.environ, {}, clear=True):
                with self.assertRaisesRegex(FileNotFoundError, 'reach the main menu'):
                    spawn_item.locate_latest_save()


if __name__ == '__main__':
    unittest.main()
