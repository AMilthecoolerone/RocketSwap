"""Exercise the November 6 save regressions in the shipped one-file helper."""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

import car_preset
import save_profiles
import session_recovery
import spawn_item as s
from test_game_preset_slots import fixture,prop


def main(helper):
    assert not session_recovery.game_running(),'Close Rocket League before the positive frozen checks.'
    helper=Path(helper).resolve()
    with tempfile.TemporaryDirectory(prefix='RS-261-diagnostics-') as temp:
        root=Path(temp);state=root/'RocketSwapRS';state.mkdir()
        docs=root/'Documents';folder=docs/'My Games/Rocket League/TAGame/SaveData/DBE_Production'
        folder.mkdir(parents=True);save=folder/'active.save';rotation=folder/'active_2.save'
        fixture(save)
        header,data,table=s.read_envelope(save)
        text=b'Andr\xe9';encoded=struct.pack('<i',len(text)+1)+text+b'\0'
        extra=prop('PlayerName','StrProperty',encoded)+prop('UnicodeName','StrProperty',s.write_ue3('Player \u73a9\u5bb6 \U0001f680'))
        data[4:4]=extra;table=[(kind,pos+len(extra),index) for kind,pos,index in table]
        car_preset.write_envelope(save,header,data,table);shutil.copyfile(save,rotation)
        local=s.local_product_document(4284,3,123456,1234)
        (state/'spawned-local-products.json').write_text(json.dumps([local]))
        env=dict(os.environ,LOCALAPPDATA=temp,PYINSTALLER_RESET_ENVIRONMENT='1')
        def run(*args,outcome=None):
            result=subprocess.run([str(helper),*map(str,args),'--platform','steam','--documents-root',str(docs)],
                env=env,capture_output=True,text=True,encoding='utf-8',timeout=120,creationflags=subprocess.CREATE_NO_WINDOW)
            value=json.loads(result.stdout)
            assert (result.returncode==0)==(outcome is None),(value,result.stderr)
            assert value['success']==(outcome is None),value
            if outcome:assert value['outcome']==outcome,value
            return value
        assert not run('--list-save-profiles')['selectionRequired']
        assert run('--prepare-session')['prepared']==2
        applied=save.read_bytes();save.unlink()
        missing=next(row for row in json.loads((state/'save-recovery-targets.json').read_text()) if row['source']==save_profiles.canonical(save))
        backup=Path(missing['backup']);original_backup=backup.read_bytes()
        assert run('--restore-session')['removed']==1
        assert not save.exists() and backup.read_bytes()==original_backup
        current=next(row for row in json.loads((state/'save-recovery-targets.json').read_text()) if row['source']==missing['source'])
        assert current==missing
        failure = run('--list-owned','--save',save,outcome='temporarily_unavailable')
        evidence = json.loads(failure['technicalReason'])
        assert evidence['pathCheck']['state'] == 'file_missing' and evidence['ioStep'] == 'open'
        assert 'filename' not in evidence and save.name not in failure['technicalReason']
        (state/'spawned-local-products.json').write_text('[]');(state/'local-product-session.json').write_text('[]')
        save.write_bytes(applied)
        assert run('--restore-session')['removed']==1
        for path in (save,rotation):
            parsed=s.parse_savedata(path)
            assert parsed['properties']['PlayerName']=='Andr\xe9'
            assert parsed['properties']['UnicodeName']=='Player \u73a9\u5bb6 \U0001f680'
            assert extra in s.read_save(path).data
        print('PASS: frozen accented/wide save discovery, prepare/cleanup, missing managed file, retained backup/ownership, returning cloud generation and explicit missing-target refusal.')


if __name__=='__main__':main(sys.argv[1])
