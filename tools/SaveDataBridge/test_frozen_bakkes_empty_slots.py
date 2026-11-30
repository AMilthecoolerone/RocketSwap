"""Native decoded car 570 -> packaged helper -> actual disposable Garage slots."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import session_recovery as recovery
import spawn_item as s
from test_game_preset_slots import fixture,game_paint_fields,PALETTES,ROOT


def main(helper,decoded_fixture):
    helper=Path(helper).resolve();design=json.loads(Path(decoded_fixture).read_text())
    with tempfile.TemporaryDirectory(prefix='RS-empty-preset-') as temp:
        root=Path(temp);source=root/'profile.save';fixture(source)
        request=root/'request.json';env=dict(os.environ,LOCALAPPDATA=temp,PYINSTALLER_RESET_ENVIRONMENT='1')
        payload=dict(palettes=PALETTES,catalog=str(ROOT/'assets/catalog/items.tsv'))
        def call(operation,value=None):
            if value is not None:request.write_text(json.dumps(value))
            args=[str(helper),operation,*([str(request)] if value is not None else []),'--save',str(source)]
            run=subprocess.run(args,env=env,capture_output=True,text=True,timeout=60,creationflags=subprocess.CREATE_NO_WINDOW)
            result=json.loads(run.stdout);assert run.returncode==0 and result['success'],run.stdout+run.stderr
            return result
        if recovery.game_running():raise RuntimeError('Close Rocket League before running the packaged write regression.')
        occupied=call('--capture-car-preset',dict(payload,targetSlot=0))['preset']
        for team in occupied['teams']:
            for item in team['items']:
                extra={1:4434,4:1,5:224,13:1786,14:1898,15:1903,18:5538}.get(item[0])
                if extra:item[1:]=[extra,0]
        call('--apply-car-preset',dict(payload,preset=occupied,targetSlot=0,replaceConfirmed=True,
                                      expectedRevision=call('--list-car-presets',{})['revision']))
        original=s.parse_savedata(source)
        result=call('--apply-car-preset',dict(payload,preset=design,targetSlot=-1,
                                             expectedRevision=call('--list-car-presets',{})['revision']))
        assert result['importedSlot']==2
        def assert_design():
            actual=call('--capture-car-preset',dict(payload,targetSlot=2))['preset']
            assert actual['teams']==design['teams'],actual
            parsed=s.parse_savedata(source);ref=parsed['objects'][0]['LoadoutSets'][2]
            for index in parsed['objects'][ref]['Loadouts']:
                for slot in (1,4,5,13,14,18):
                    assert parsed['objects'][index]['Products'][slot]==0
                    assert s.numeric_instance_id(parsed['objects'][index]['OnlineProducts128'][slot])==0
            for team,fields in enumerate(game_paint_fields(source,2)):
                assert fields['Team']==team and fields['TeamFinishID']==4127 and fields['CustomFinishID']==4127
            assert parsed['objects'][0]['EquippedLoadoutSet']==original['objects'][0]['EquippedLoadoutSet']
        assert_design()
        for _ in range(2):
            call('--restore-session');call('--prepare-session');assert_design()
            parsed=s.parse_savedata(source)
            assert parsed['objects'][3]['Products'][1]==4434, 'An unrelated car lost its remembered decal'
        # A replacement that intentionally matches an old cleaned car must
        # invalidate its saved local-decal replay, rather than resurrect it.
        call('--restore-session')
        cleared=call('--capture-car-preset',dict(payload,targetSlot=0))['preset']
        call('--apply-car-preset',dict(payload,preset=cleared,targetSlot=0,replaceConfirmed=True,
                                      expectedRevision=call('--list-car-presets',{})['revision']))
        call('--prepare-session');parsed=s.parse_savedata(source)
        assert parsed['objects'][3]['Products'][1]==0
        assert_design()
        print('PASS: exact native-decoded car 570 creates a decal-free Garage slot; optional products and instance IDs clear on both teams, colors/finishes persist across two sessions, unrelated decals survive, and an explicit empty replacement is not replayed.')


if __name__=='__main__':main(sys.argv[1],sys.argv[2])
