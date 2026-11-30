"""Verify abandoned reward/title sessions on disposable bytes, never game files."""
from pathlib import Path
import json,tempfile,unittest
from unittest.mock import patch
import native_avatar as avatar

ROOT=Path(__file__).resolve().parents[2]

class RecoveryTests(unittest.TestCase):
    def setUp(self):
        work=ROOT/'build/rank-title-compat-20261025';work.mkdir(parents=True,exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(dir=work);self.addCleanup(self.temp.cleanup)
        root=Path(self.temp.name);self.state=root/'profile/NativeAvatar';self.cooked=root/'game/TAGame/CookedPCConsole'
        self.cooked.mkdir(parents=True);(self.state/'backups').mkdir(parents=True)
        self.reward=root/'profile/RankSpoofing';(self.reward/'Backups').mkdir(parents=True)
        self.live=self.cooked/'GFxShell_SF.upk';self.live.write_bytes(b'original')
        original=avatar.digest(self.live);(self.state/'backups'/(original+'.upk')).write_bytes(b'original')
        self.live.write_bytes(b'titles');applied=avatar.digest(self.live)
        self.records=dict(cooked=str(self.cooked),token='fixture',files={'GFxShell_SF.upk':dict(original=original,before=original,applied=applied)})
        (self.state/'session.json').write_text(json.dumps(self.records))
        (self.reward/'Backups/GFxShell_SF.session-original').write_bytes(b'titles')
        self.live.write_bytes(b'titles-and-rewards')
        self.snapshot=dict(Target=str(self.live),Before=applied.upper(),After=avatar.digest(self.live).upper())
        self.save()
        self.closed=patch.object(avatar,'closed',lambda:None);self.closed.start();self.addCleanup(self.closed.stop)
    def save(self):
        (self.reward/'reward-session.json').write_text(json.dumps(self.snapshot))
    def test_abandoned_rank_recovers_both_layers(self):
        avatar.restore(self.state,'fixture')
        self.assertEqual(self.live.read_bytes(),b'original')
        self.assertFalse((self.state/'session.json').exists())
        self.assertFalse((self.reward/'reward-session.json').exists())
    def test_already_unwrapped_layers_are_idempotent(self):
        for current in (b'titles',b'original'):
            with self.subTest(current=current):
                self.live.write_bytes(current);self.save();(self.state/'session.json').write_text(json.dumps(self.records))
                avatar.restore(self.state,'fixture');self.assertEqual(self.live.read_bytes(),b'original')
    def test_foreign_changes_and_wrong_journals_are_preserved(self):
        for change in ('target','before','backup','current'):
            with self.subTest(change=change):
                self.live.write_bytes(b'titles-and-rewards')
                snapshot=dict(self.snapshot)
                if change=='target':snapshot['Target']=str(self.cooked/'Startup.upk')
                if change=='before':snapshot['Before']='0'*64
                (self.reward/'Backups/GFxShell_SF.session-original').write_bytes(b'wrong' if change=='backup' else b'titles')
                if change=='current':self.live.write_bytes(b'new game update')
                (self.reward/'reward-session.json').write_text(json.dumps(snapshot))
                before=self.live.read_bytes()
                with self.assertRaises(ValueError):avatar.restore(self.state,'fixture')
                self.assertEqual(self.live.read_bytes(),before)
                self.assertTrue((self.reward/'reward-session.json').exists())
    def test_stale_watcher_token_cannot_restore_newer_session(self):
        avatar.restore(self.state,'other-token')
        self.assertEqual(self.live.read_bytes(),b'titles-and-rewards')
    def test_invalid_reward_metadata_is_preserved(self):
        for content in ('[]',json.dumps(dict(self.snapshot,Before=123)),'x'*16385):
            with self.subTest(content=content[:30]):
                (self.reward/'reward-session.json').write_text(content)
                with self.assertRaises(ValueError):avatar.restore(self.state,'fixture')
                self.assertEqual(self.live.read_bytes(),b'titles-and-rewards')

if __name__=='__main__':unittest.main()
