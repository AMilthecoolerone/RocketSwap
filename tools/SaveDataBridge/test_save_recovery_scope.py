import hashlib
import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

import spawn_item as s
import save_profiles as profiles
import save_recovery_targets as targets
import session_recovery as recovery
from test_game_preset_slots import fixture
from test_session_recovery import fixture as inventory_fixture
from test_save_validation import unsupported_save
from nixwrap.save_file._validation import SaveProblem

class RecoveryScopeTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.directory=Path(self.temp.name)
        self.docs=self.directory/'Documents';self.root=self.directory/'RocketSwapRS';self.root.mkdir()
        self.folder=self.docs/'My Games/Rocket League/TAGame/SaveData/DBE_Production';self.folder.mkdir(parents=True)
        self.good=self.folder/'active.save';self.rotation=self.folder/'active_2.save'
        fixture(self.good);fixture(self.rotation)
        os.utime(self.good,(100,100));os.utime(self.rotation,(200,200))
        self.bad=[self.folder/'unrelated_4.save',self.folder/'another.save']
        for index,path in enumerate(self.bad):unsupported_save(path);os.utime(path,(time.time()+(index+1)*365*86400,)*2)
        self.bad_before={p:(p.read_bytes(),p.stat().st_mtime_ns) for p in self.bad}
        self.env=patch.dict(os.environ,LOCALAPPDATA=str(self.directory));self.env.start();self.addCleanup(self.env.stop)
        self.guard=patch.object(recovery,'game_running',return_value=False);self.guard.start();self.addCleanup(self.guard.stop)
        self.context=profiles.using(platform='steam',documents=[self.docs]);self.context.__enter__();self.addCleanup(self.context.__exit__,None,None,None)
        self.local=s.local_product_document(4284,3,123456,1234)

    def selections(self,records):
        (self.root/'spawned-local-products.json').write_text(json.dumps(records))

    def assert_unrelated_unchanged(self):
        for path,(raw,mtime) in self.bad_before.items():self.assertEqual((path.read_bytes(),path.stat().st_mtime_ns),(raw,mtime))

    def test_mixed_future_directory_prepares_and_cleans_only_the_selected_family(self):
        self.selections([self.local]);before={p:p.stat().st_mtime_ns for p in (self.good,self.rotation)}
        recovery.prepare_session()
        managed=targets.records(self.root)
        self.assertEqual({r['source'] for r in managed},{profiles.canonical(self.good),profiles.canonical(self.rotation)})
        self.assertTrue(all(r['owned'][0]['InstanceID']==self.local['InstanceID'] for r in managed))
        self.assertEqual(recovery.restore_inventory(self.root),2)
        for path,mtime in before.items():self.assertEqual(path.stat().st_mtime_ns,mtime)
        self.assert_unrelated_unchanged()

    def test_unsupported_required_target_stays_pending_with_backup_and_ledgers(self):
        self.selections([self.local]);recovery.prepare_session(self.good)
        manifest=(self.root/targets.NAME).read_bytes();record=targets.records(self.root)[0]
        backup=Path(record['backup']);backup_hash=hashlib.sha256(backup.read_bytes()).hexdigest()
        unsupported_save(self.good);changed=self.good.read_bytes()
        with self.assertRaises(SaveProblem) as caught:recovery.restore_inventory(self.root)
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        self.assertEqual(caught.exception.evidence['underlyingOutcome'],'unsupported_format')
        self.assertEqual(caught.exception.evidence['underlying']['stage'],'layout')
        self.assertEqual(caught.exception.evidence['underlying']['layout'],114)
        self.assertEqual(self.good.read_bytes(),changed);self.assertEqual((self.root/targets.NAME).read_bytes(),manifest)
        self.assertEqual(hashlib.sha256(backup.read_bytes()).hexdigest(),backup_hash)
        self.assertEqual(json.loads((self.root/'spawned-local-products.json').read_text()),[self.local])

    def test_locked_required_target_is_pending_without_falling_back(self):
        self.selections([self.local]);recovery.prepare_session(self.good);original=self.good.read_bytes()
        original_read=targets.read_save
        def locked(path,*args,**kwargs):
            if profiles.canonical(path)==profiles.canonical(self.good):raise SaveProblem('temporarily_unavailable','snapshot','Locked fixture')
            return original_read(path,*args,**kwargs)
        with patch.object(targets,'read_save',side_effect=locked),self.assertRaises(SaveProblem) as caught:recovery.restore_inventory(self.root)
        self.assertEqual(caught.exception.outcome,'recovery_pending');self.assertEqual(self.good.read_bytes(),original)

    def test_missing_managed_save_does_not_block_other_targets_or_erase_ownership(self):
        self.selections([self.local]);recovery.prepare_session()
        applied=self.good.read_bytes()
        self.good.unlink()
        missing=next(r for r in targets.records(self.root) if r['source']==profiles.canonical(self.good))
        backup=Path(missing['backup']);before=backup.read_bytes()
        self.assertEqual(recovery.restore_inventory(self.root),1)
        self.assertFalse(self.good.exists())
        self.assertEqual(Path(missing['backup']).read_bytes(),before)
        current=next(r for r in targets.records(self.root) if r['source']==profiles.canonical(self.good))
        self.assertEqual(current,missing)
        self.assertIn('managed_save_absent',[v['event'] for v in profiles.current().diagnostics])
        # A later cloud generation still belongs to recovery, even after every
        # global selection/session record has been removed.
        self.selections([]);(self.root/'local-product-session.json').write_text('[]')
        self.good.write_bytes(applied)
        self.assertEqual(recovery.restore_inventory(self.root),1)
        self.good.unlink();self.rotation.unlink()
        self.assertEqual(recovery.restore_inventory(self.root),0)
        self.assertEqual(next(r for r in targets.records(self.root) if r['source']==missing['source'])['owned'],missing['owned'])
        self.assert_unrelated_unchanged()

    def test_missing_cleaned_save_keeps_history_and_recovers_if_it_reappears(self):
        self.selections([self.local]);recovery.prepare_session(self.good)
        applied=self.good.read_bytes()
        self.assertEqual(recovery.restore_inventory(self.root),1)
        self.good.unlink();manifest=(self.root/targets.NAME).read_bytes()
        self.assertEqual(recovery.restore_inventory(self.root),0)
        self.assertEqual((self.root/targets.NAME).read_bytes(),manifest)
        self.good.write_bytes(applied)
        self.selections([]);(self.root/'local-product-session.json').write_text('[]')
        self.assertEqual(recovery.restore_inventory(self.root),1)

    def test_missing_managed_directory_does_not_block_reachable_saves(self):
        self.selections([self.local])
        other = self.folder.parent.parent / 'SaveDataEpic/DBE_Production/other.save'
        other.parent.mkdir(parents=True)
        fixture(other)
        recovery.prepare_session(self.good)
        recovery.prepare_session(other)
        missing = next(r for r in targets.records(self.root) if r['source'] == profiles.canonical(self.good))
        backup = Path(missing['backup'])
        original_backup = backup.read_bytes()
        applied = self.good.read_bytes()

        moved = self.folder.with_name('moved-DBE_Production')
        self.folder.rename(moved)
        self.assertEqual(recovery.restore_inventory(self.root), 1)
        self.assertFalse(self.folder.exists())
        self.assertIn(missing, targets.records(self.root))
        self.assertEqual((moved / backup.relative_to(self.folder)).read_bytes(), original_backup)
        self.assertEqual((moved / self.good.name).read_bytes(), applied)
        self.assertTrue(any(entry['event'] == 'managed_save_absent' and entry.get('missing') == 'directory'
                            for entry in profiles.current().diagnostics))

        self.selections([])
        (self.root / 'local-product-session.json').write_text('[]')
        moved.rename(self.folder)
        self.assertEqual(recovery.restore_inventory(self.root), 1)
        self.assertEqual(backup.read_bytes(), original_backup)
        self.assert_unrelated_unchanged()

    def test_explicit_missing_save_remains_a_failure(self):
        self.selections([self.local]);recovery.prepare_session(self.good)
        self.good.unlink()
        with self.assertRaises(SaveProblem) as caught:recovery.restore_inventory(self.root,self.good)
        self.assertEqual(caught.exception.outcome,'temporarily_unavailable')

    def test_unverifiable_save_directory_stays_pending(self):
        self.selections([self.local]);recovery.prepare_session(self.good)
        self.good.unlink()
        manifest = (self.root / targets.NAME).read_bytes()
        original_lstat = Path.lstat

        def inaccessible(path):
            if path == self.folder:
                raise PermissionError(13, 'Save directory access denied')
            return original_lstat(path)

        with patch.object(Path, 'lstat', inaccessible), self.assertRaises(SaveProblem) as caught:
            recovery.restore_inventory(self.root)
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        self.assertEqual(caught.exception.evidence['underlying']['pathCheck'],
                         dict(state='path_check_failed', step='lstat', errno=13, winerror=None))
        self.assertEqual((self.root / targets.NAME).read_bytes(), manifest)

    def test_invalid_per_file_ownership_is_pending_and_never_discarded(self):
        self.selections([self.local]);recovery.prepare_session(self.good)
        ledger=self.root/targets.NAME;values=json.loads(ledger.read_text());values[0]['owned'][0]['InstanceID']='invalid'
        ledger.write_text(json.dumps(values));raw=ledger.read_bytes();save=self.good.read_bytes()
        with self.assertRaises(SaveProblem) as caught:recovery.restore_inventory(self.root)
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        self.assertEqual(ledger.read_bytes(),raw);self.assertEqual(self.good.read_bytes(),save)

    def test_legacy_unmatched_ids_preserve_global_evidence_and_skip_unknown_layouts(self):
        legacy=self.root/'local-product-session.json';legacy.write_text(json.dumps([self.local]));raw=legacy.read_bytes()
        self.assertEqual(recovery.restore_inventory(self.root),0)
        self.assertEqual(legacy.read_bytes(),raw);self.assertFalse((self.root/targets.NAME).exists())
        self.assertEqual(sum(d['event']=='legacy_save_skipped' for d in profiles.current().diagnostics),2)
        self.assert_unrelated_unchanged()

    def test_legacy_actual_instance_attributes_migrate_before_cleanup_and_removed_selection_stays_owned(self):
        inventory_fixture(self.good,123456,987654)
        local=s.local_product_document(4284,0,123456,1234)
        ledger=self.root/'local-product-session.json';ledger.write_text(json.dumps([local]));self.selections([])
        self.assertEqual(recovery.restore_inventory(self.root),1)
        managed=targets.records(self.root);self.assertEqual(len(managed),1)
        self.assertEqual(managed[0]['owned'][0]['InstanceID'],local['InstanceID'])
        self.assertEqual(json.loads(ledger.read_text()),[local]);self.assert_unrelated_unchanged()
        # A later old cloud generation remains recoverable even after the old
        # global ledger is absent; per-file evidence retains removed IDs.
        ledger.write_text('[]');inventory_fixture(self.good,123456,987654)
        self.assertEqual(recovery.restore_inventory(self.root),1)

    def test_legacy_per_file_replay_evidence_makes_an_unreadable_target_required(self):
        self.selections([self.local]);path=self.bad[0]
        (self.root/'car-preset-session-slots.json').write_text(json.dumps([dict(save=str(path.resolve()),loadouts=[dict(index=3,clean='x',slots=[[0,4284,self.local['InstanceID']]])])]))
        with self.assertRaises(SaveProblem) as caught:recovery.restore_inventory(self.root)
        self.assertEqual(caught.exception.outcome,'recovery_pending');self.assert_unrelated_unchanged()

    def test_explicit_unsupported_target_refuses_even_with_no_selections(self):
        self.selections([])
        for operation in (recovery.prepare_session,lambda path:recovery.restore_inventory(self.root,path)):
            with self.assertRaises(SaveProblem) as caught:operation(self.bad[0])
            self.assertEqual(caught.exception.outcome,'unsupported_format')
        self.assertFalse((self.root/targets.NAME).exists());self.assert_unrelated_unchanged()

if __name__=='__main__':unittest.main()
