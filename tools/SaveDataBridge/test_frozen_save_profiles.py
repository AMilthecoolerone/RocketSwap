"""Default discovery regression using only isolated synthetic save profiles."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import spawn_item as s
import save_profiles as profiles
import session_recovery as recovery
from test_game_preset_slots import fixture
from test_save_validation import unsupported_save


def main(helper):
    assert not recovery.game_running(),'Close Rocket League to run the positive frozen fixture checks.'
    helper=Path(helper).resolve()
    with tempfile.TemporaryDirectory(prefix='RS-profile-contract-') as temp:
        root=Path(temp);state=root/'RocketSwapRS';state.mkdir();docs=root/'云 Documents'
        folder=docs/'My Games/Rocket League/TAGame/SaveData/DBE_Production';folder.mkdir(parents=True)
        good=folder/'active.save';rotation=folder/'active_2.save';fixture(good);fixture(rotation)
        os.utime(good,(100,100));os.utime(rotation,(200,200))
        bad=[folder/'unrelated_4.save',folder/'other.save']
        for path in bad:unsupported_save(path);os.utime(path,(time.time()+365*86400,)*2)
        epic=docs/'My Games/Rocket League/TAGame/SaveDataEpic/DBE_Production/epic.save'
        epic.parent.mkdir(parents=True);fixture(epic)
        untouched={p:(p.read_bytes(),p.stat().st_mtime_ns) for p in bad+[epic]}
        record=s.local_product_document(4284,3,123456,1234)
        pending=dict(s.local_product_document(25,0,222222,1234),DeliveryPending=True)
        (state/'spawned-local-products.json').write_text(json.dumps([record,pending]))
        env=dict(os.environ,LOCALAPPDATA=temp,PYINSTALLER_RESET_ENVIRONMENT='1')
        def run(*arguments,platform='steam',outcome=None,explicit=None,scan=None):
            command=[str(helper),*map(str,arguments),'--platform',platform,'--documents-root',str(scan or docs)]
            if explicit is not None:command+=['--save',str(explicit)]
            process=subprocess.run(command,env=env,capture_output=True,text=True,encoding='utf-8',timeout=120,creationflags=subprocess.CREATE_NO_WINDOW)
            value=json.loads(process.stdout)
            assert (process.returncode==0)==(outcome is None),(value,process.stderr)
            assert value['success']==(outcome is None),value
            if outcome:
                assert value['outcome']==outcome,value
                assert temp not in value['message'] and 'unpack_from' not in value['message'],value
            return value
        result=run('--list-save-profiles');assert not result['selectionRequired'] and len(result['profiles'])==3
        key=profiles.descriptor(good)['key'];assert result['selectedProfileKey']==key
        assert not (state/'save-profile-selection.json').exists()
        result=run('--prepare-session');assert result['prepared']==2 and result['saveDiagnostics']
        managed=json.loads((state/'save-recovery-targets.json').read_text());assert len(managed)==2
        assert all(row['state']=='applied' and row['owned']==[record] for row in managed)
        for path in (good,rotation):
            parsed=s.parse_savedata(path);ids={s.numeric_instance_id(parsed['objects'][i]['InstanceID']) for i in parsed['properties']['OnlineProducts']}
            assert ids=={123456} and path.stat().st_mtime_ns==before_time(path)
        run('--prepare-session');assert run('--restore-session')['removed']==2
        assert run('--restore-session')['removed']==0
        for p,(raw,mtime) in untouched.items():assert (p.read_bytes(),p.stat().st_mtime_ns)==(raw,mtime)
        assert run('--list-save-profiles',platform='epic')['selectedProfileKey']==profiles.descriptor(epic)['key']
        assert run('--list-save-profiles')['selectedProfileKey']==key
        run('--prepare-session','--account-id','unrelated',outcome='unsupported_format')
        run('--list-owned',outcome='unsupported_format',explicit=bad[0])
        run('--prepare-session')
        journal = state/'save-recovery-targets.json'
        saved_ledger = journal.read_bytes()
        moved = folder.with_name('moved-DBE_Production')
        folder.rename(moved)
        mismatch = run('--prepare-session', outcome='launcher_save_mismatch')
        reason = json.loads(mismatch['technicalReason'])
        assert '[RS-S06]' in mismatch['message']
        assert reason['selectedLauncher'] == 'steam' and reason['foundLaunchers'] == ['epic']
        assert (epic.read_bytes(), epic.stat().st_mtime_ns) == untouched[epic]
        explicit_failure = run('--list-owned', outcome='temporarily_unavailable', explicit=good)
        evidence = json.loads(explicit_failure['technicalReason'])
        assert evidence['pathCheck']['state'] == 'folder_missing' and 'filename' not in evidence
        result = run('--restore-session')
        assert result['removed'] == 0 and journal.read_bytes() == saved_ledger
        assert not folder.exists()
        assert any(row['event'] == 'managed_save_absent' and row.get('missing') == 'directory'
                   for row in result['saveDiagnostics'])
        moved.rename(folder)
        assert run('--restore-session')['removed'] == 2
        run('--prepare-session')
        # Managed targets are required even if they become unreadable later.
        backup=next(r['backup'] for r in json.loads((state/'save-recovery-targets.json').read_text()) if r['source']==profiles.canonical(good))
        unsupported_save(good);journal=(state/'save-recovery-targets.json').read_bytes()
        other_docs = root/'Other Documents'
        skipped = other_docs/'My Games/Rocket League/TAGame/SaveData/DBE_Production/other-player.save'
        skipped.parent.mkdir(parents=True)
        unsupported_save(skipped)
        failure = run('--restore-session',outcome='recovery_pending',scan=other_docs)
        reason = json.loads(failure['technicalReason'])
        assert reason['stage'] == 'required_recovery_target'
        assert reason['underlying']['stage'] == 'layout'
        assert reason['skippedSaves'] == [dict(outcome='unsupported_format',stage='layout',count=1)]
        assert '.save' not in failure['technicalReason'] and 'filename' not in failure['technicalReason']
        assert len(failure['technicalReason']) <= 510
        assert (state/'save-recovery-targets.json').read_bytes()==journal and Path(backup).is_file()
        assert json.loads((state/'spawned-local-products.json').read_text())[1]['DeliveryPending'] is True
        print('PASS: frozen automatic discovery, save rotations, moved-folder recovery, stable IDs/paint, explicit scope, and retained ownership and backups.')


def before_time(path):return 200_000_000_000 if path.stem.endswith('_2') else 100_000_000_000

if __name__=='__main__':main(sys.argv[1])
