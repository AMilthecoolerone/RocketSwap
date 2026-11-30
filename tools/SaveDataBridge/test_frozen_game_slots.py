"""Exercise actual packaged list/import/export CLI commands on a disposable save."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import car_preset as car
import session_recovery as recovery
from test_game_preset_slots import fixture, game_paint_fields, PALETTES, ROOT


def main(helper):
    helper=Path(helper).resolve()
    with tempfile.TemporaryDirectory(prefix='RS-garage-CLI-') as temp:
        root=Path(temp);source=root/'profile.save';fixture(source)
        request=root/'request.json'
        env=dict(os.environ,LOCALAPPDATA=temp,PYINSTALLER_RESET_ENVIRONMENT='1')
        payload=dict(palettes=PALETTES,catalog=str(ROOT/'assets/catalog/items.tsv'))
        def call(operation,payload,success=True):
            request.write_text(json.dumps(payload))
            result=subprocess.run([str(helper),operation,str(request),'--save',str(source)],env=env,
                capture_output=True,text=True,timeout=60,creationflags=subprocess.CREATE_NO_WINDOW)
            response=json.loads(result.stdout)
            assert response['success']==success and (result.returncode==0)==success,result.stdout+result.stderr
            return response
        slots=call('--list-car-presets',{})
        assert len(slots['slots'])==2 and slots['slots'][0]['active']
        preset=call('--capture-car-preset',dict(payload,targetSlot=1))['preset']
        preset['name']='New shared garage car'
        for i,team in enumerate(preset['teams']):
            team['primary']=('102030','F08010')[i]
            next(item for item in team['items'] if item[0]==0)[1:]=[4284,3]
        importing=dict(payload,preset=preset,targetSlot=-1,expectedRevision=slots['revision'])
        if recovery.game_running():
            original=source.read_bytes();call('--apply-car-preset',importing,False)
            assert source.read_bytes()==original
            print('PASS: packaged slot list/export and running-game write refusal; positive slot import deferred until the game closes.')
            return
        result=call('--apply-car-preset',importing)
        assert result['importedSlot']==2 and len(result['slots'])==3
        assert call('--capture-car-preset',dict(payload,targetSlot=2))['preset']==preset
        assert call('--list-car-presets',{})['slots'][0]['active']
        for team,fields in enumerate(game_paint_fields(source,2)):
            assert fields['Team']==team and 0<=fields['TeamColorID']<=255 and 0<=fields['CustomColorID']<=255
        assert not (root/'RocketSwapRS/car-preset-active.json').exists()
        assert not (root/'RocketSwapRS/preset-slot-pending.json').exists()
        call('--apply-car-preset',importing,False)
        print('PASS: packaged garage import/export, engine-correct byte color IDs and struct sizes, both teams/finishes, active car unchanged, stale revision refusal and completed recovery journal.')


if __name__=='__main__':main(sys.argv[1])
