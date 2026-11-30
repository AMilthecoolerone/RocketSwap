import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from types import SimpleNamespace
from unittest.mock import MagicMock
from unittest.mock import patch

import spawn_item as s
import save_profiles as p
from nixwrap.save_file._validation import SaveProblem
from test_game_preset_slots import fixture
from test_save_validation import unsupported_save

class SaveProfileTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.docs=self.root/'Cloud Documents'
        self.env=patch.dict(os.environ,LOCALAPPDATA=str(self.root));self.env.start();self.addCleanup(self.env.stop)
        self.context=p.using(platform='steam',documents=[self.docs]);self.context.__enter__();self.addCleanup(self.context.__exit__,None,None,None)

    def save(self,name,platform='steam',unsupported=False,stamp=None):
        path=self.docs/'My Games/Rocket League/TAGame'/('SaveData' if platform=='steam' else 'SaveDataEpic')/'DBE_Production'/name
        path.parent.mkdir(parents=True,exist_ok=True)
        unsupported_save(path) if unsupported else fixture(path)
        if stamp is not None:os.utime(path,(stamp,stamp))
        return path

    def test_automatic_compatible_activity_needs_no_choice_and_ignores_old_picker_state(self):
        self.save('alpha.save',stamp=100);newest=self.save('beta.save',stamp=200)
        state=self.root/'RocketSwapRS/save-profile-selection.json';state.parent.mkdir()
        state.write_text('{"old-picker":"unused"}');before=state.read_bytes()
        self.assertEqual(s.locate_latest_save(),newest)
        self.assertFalse(p.profile_list()['selectionRequired'])
        self.assertEqual(state.read_bytes(),before)

    def test_intact_unrelated_future_saves_do_not_override_explicit_supported_profile(self):
        good=self.save('active.save',stamp=100);rotation=self.save('active_2.save',stamp=200)
        bad=[self.save('other_4.save',unsupported=True,stamp=time.time()+365*86400),self.save('different.save',unsupported=True,stamp=time.time()+90*86400)]
        original={path:(path.read_bytes(),path.stat().st_mtime_ns) for path in bad}
        self.assertEqual(s.locate_latest_save(),rotation);self.assertEqual(p.family_paths(good),[good,rotation])
        for path,(raw,mtime) in original.items():self.assertEqual((path.read_bytes(),path.stat().st_mtime_ns),(raw,mtime))

    def test_unsupported_explicit_profile_and_active_account_never_fall_back(self):
        self.save('good.save');bad=self.save('old.save',unsupported=True)
        with p.using(platform='steam',profile=p.descriptor(bad)['key'],documents=[self.docs]):
            with self.assertRaises(SaveProblem) as caught:s.locate_latest_save()
            self.assertEqual(caught.exception.outcome,'unsupported_format')
        with patch.object(p,'steam_account',return_value='old'):
            with self.assertRaises(SaveProblem) as caught:s.locate_latest_save()
            self.assertEqual(caught.exception.outcome,'unsupported_format')
        self.assertFalse((self.root/'RocketSwapRS/save-profile-selection.json').exists())

    def test_trustworthy_account_context_and_platform_win_over_other_timestamps(self):
        steam=self.save('accountA.save',stamp=100);self.save('accountB.save',stamp=200)
        epic=self.save('accountA.save',platform='epic',stamp=300)
        with p.using(platform='steam',account='accountA',documents=[self.docs]):self.assertEqual(s.locate_latest_save(),steam)
        with p.using(platform='epic',account='accountA',documents=[self.docs]):self.assertEqual(s.locate_latest_save(),epic)
        with p.using(platform='steam',account='accountB',documents=[self.docs]):self.assertEqual(s.locate_latest_save().name,'accountB.save')
        with p.using(platform='steam',account='missing',documents=[self.docs]):
            with self.assertRaises(SaveProblem):s.locate_latest_save()

    def test_active_launcher_account_switch_is_detected_automatically(self):
        old=self.save('alpha.save',stamp=100);other=self.save('beta.save',stamp=200)
        with patch.object(p,'steam_account',return_value='alpha'):
            self.assertEqual(s.locate_latest_save(),old)
            old.unlink()
            with self.assertRaises(SaveProblem) as caught:s.locate_latest_save()
            self.assertEqual(caught.exception.outcome,'temporarily_unavailable')
        with patch.object(p,'steam_account',return_value='beta'):
            self.assertEqual(s.locate_latest_save(),other)

    def test_other_launcher_candidates_report_a_mismatch_without_selecting_them(self):
        steam = self.save('steam-only.save')
        original = steam.read_bytes()
        with p.using(platform='epic', documents=[self.docs]), self.assertRaises(SaveProblem) as caught:
            s.locate_latest_save()
        self.assertEqual(caught.exception.outcome, 'launcher_save_mismatch')
        self.assertEqual(caught.exception.evidence, dict(selectedLauncher='epic', foundLaunchers=['steam']))
        self.assertEqual(steam.read_bytes(), original)
        self.assertEqual(s.locate_latest_save(), steam)

    def test_steam_identity_requires_a_live_steam_process_and_is_ignored_for_isolated_roots(self):
        executable=['C:/Steam/steam.exe']
        def image(process,flags,buffer,length):buffer.value=executable[0];return 1
        kernel=SimpleNamespace(OpenProcess=MagicMock(return_value=42),QueryFullProcessImageNameW=MagicMock(side_effect=image),CloseHandle=MagicMock())
        with p.using(platform='steam'),patch('winreg.OpenKey',return_value=MagicMock()),patch('winreg.QueryValueEx',side_effect=lambda key,name:(1234 if name=='ActiveUser' else 55,4)),patch('ctypes.WinDLL',return_value=kernel):
            self.assertEqual(p.steam_account(),str((1<<56)|(1<<52)|(1<<32)|1234))
            executable[0]='C:/Steam/steamwebhelper.exe'
            self.assertEqual(p.steam_account(),'')
            self.assertEqual(kernel.CloseHandle.call_count,2)
        with patch('winreg.OpenKey',side_effect=AssertionError('Isolated fixtures inherited a real account')):
            self.assertEqual(p.steam_account(),'')

    def test_document_aliases_are_deduplicated_and_unicode_paths_work(self):
        path=self.save('玩家.save')
        with p.using(platform='steam',documents=[self.docs,self.docs/Path('.'),self.docs]):
            self.assertEqual(s.locate_all_saves(),[path]);self.assertEqual(s.locate_latest_save(),path)

    def test_future_snapshot_is_an_anomaly_within_family_not_a_different_account(self):
        normal=self.save('alpha.save',stamp=time.time()-20)
        future=self.save('alpha_7.save',stamp=time.time()+365*86400)
        self.assertEqual(s.locate_latest_save(),normal)
        self.assertEqual(p.family_paths(normal),[future,normal] if str(future).casefold()<str(normal).casefold() else [normal,future])
        normal.unlink();self.assertEqual(s.locate_latest_save(),future)

if __name__=='__main__':unittest.main()
