import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import spawn_item as s
import save_mutation as mutation
import save_recovery_targets as targets
import session_recovery as recovery
import local_product_registry as registry
from nixwrap.save_file._validation import SaveProblem,read_save
from test_game_preset_slots import fixture
from test_session_recovery import fixture as inventory_fixture


class SaveMutationTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.state=self.root/'RocketSwapRS'
        self.source=self.root/'profile.save';fixture(self.source)
        self.env=patch.dict(os.environ,LOCALAPPDATA=str(self.root));self.env.start();self.addCleanup(self.env.stop)
        self.guard=patch.object(recovery,'game_running',return_value=False);self.guard.start();self.addCleanup(self.guard.stop)

    def add(self):
        return mutation.apply(self.source,lambda stage:s.build(self.source,4284,3,stage),
            lambda result:s.write_local_product_state(4284,3,result[0],result[1],True))

    def test_direct_commit_has_verified_backup_and_durable_ownership_before_replace(self):
        before=self.source.read_bytes();original=os.replace;observed=[]
        def replace(stage,path):
            if Path(path)==self.source:
                record=targets.records(self.state)[0]
                self.assertEqual(record['state'],'pending')
                self.assertEqual(Path(record['backup']).read_bytes(),before)
                self.assertEqual(record['owned'],registry.update(self.state/'spawned-local-products.json'))
                observed.append(record)
            return original(stage,path)
        with patch.object(os,'replace',side_effect=replace):result,backup=self.add()
        self.assertEqual(len(observed),1);self.assertTrue(result[2])
        self.assertEqual(backup.read_bytes(),before)
        self.assertEqual(targets.records(self.state)[0]['state'],'applied')
        self.assertEqual(recovery.restore_inventory(self.state,self.source),1)

    def test_source_replacement_between_journal_and_commit_keeps_external_change_and_evidence(self):
        original=targets.record_mutation;before=self.source.read_bytes()
        def replaced(*args,**kwargs):
            nonce=original(*args,**kwargs);self.source.write_bytes(b'external rotation');return nonce
        with patch.object(targets,'record_mutation',side_effect=replaced),self.assertRaises(SaveProblem) as caught:self.add()
        self.assertEqual(caught.exception.outcome,'temporarily_unavailable')
        self.assertEqual(self.source.read_bytes(),b'external rotation')
        record=targets.records(self.state)[0]
        self.assertEqual(record['state'],'pending');self.assertEqual(Path(record['backup']).read_bytes(),before)
        self.assertTrue(registry.update(self.state/'spawned-local-products.json'))

    def test_removal_only_changes_owned_requested_instances_and_keeps_real_inventory(self):
        inventory_fixture(self.source,123456,987654)
        self.state.mkdir();local=s.local_product_document(4284,0,123456,1234)
        (self.state/'spawned-local-products.json').write_text(json.dumps([local]))
        # A caller naming a real instance cannot establish local ownership.
        count,_=s.remove_registered_instances([f'{987654:032x}'],self.source)
        self.assertEqual(count,0)
        count,backup=s.remove_registered_instances([local['InstanceID']],self.source)
        self.assertEqual(count,1);self.assertTrue(Path(backup).exists())
        parsed=s.parse_savedata(self.source)
        ids={s.numeric_instance_id(parsed['objects'][i]['InstanceID']) for i in parsed['properties']['OnlineProducts']}
        self.assertEqual(ids,{987654});self.assertEqual(targets.records(self.state)[0]['owned'],[local])

    def test_watchdog_records_one_failure_and_cannot_replace_new_owners_status(self):
        self.state.mkdir();owner=self.state/'session-owner.json';owner.write_text(json.dumps(dict(token='owner')))
        error=SaveProblem('recovery_pending','required_target','Locked',filename='fixture.save')
        recovery.watch_failure(self.state,'owner',error)
        path=self.state/'session-recovery-pending.json';before=path.stat().st_mtime_ns
        recovery.watch_failure(self.state,'owner',error)
        self.assertEqual(path.stat().st_mtime_ns,before)
        owner.write_text(json.dumps(dict(token='new owner')))
        recovery.watch_failure(self.state,'owner',SaveProblem('invalid_data','other','Changed'))
        self.assertEqual(registry.update(path)[0]['owner'],'owner')

    def test_parsed_snapshots_cannot_poison_the_content_cache(self):
        snapshot=read_save(self.source);snapshot.parsed['properties']['Credits']=-1
        self.assertEqual(read_save(self.source).parsed['properties']['Credits'],12500)


if __name__=='__main__':unittest.main()
