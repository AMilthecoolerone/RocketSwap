"""Static animation package, packaged helper and exact recovery regression."""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
from wheel_camber import normalize_camber

ROOT=Path(__file__).resolve().parents[2]


def check_body(stock, prepared, degrees):
    import rl_upk_editor as editor
    corners={'FLWheelTranslateControl':1,'FRWheelTranslateControl':-1,
             'BLWheelTranslateControl':1,'BRWheelTranslateControl':-1}
    changed=[]
    for i,item in enumerate(stock.exports,1):
        before=stock.object_data(item);after=prepared.object_data(prepared.exports[i-1])
        if before==after:continue
        assert stock.export_class_name(item)=='SkelControlSingleBone'
        fields={f.name:f for f in editor.parse_serialized_properties(prepared,prepared.exports[i-1],None)}
        name=fields['ControlName'].value;assert name in corners
        assert fields['bApplyRotation'].bool_value and fields['bAddRotation'].bool_value
        assert fields['BoneRotationSpace'].value=='BCS_ComponentSpace'
        rotation=struct.unpack_from('<iii',after,fields['BoneRotation'].value_offset)
        from local_wheel_camber import MARKER_ROTATION
        assert rotation==(*MARKER_ROTATION,0)
        assert all(v%65536==0 for v in rotation)  # templates never tilt another player
        y=-1 if name.startswith(('FL','BL')) else 1
        assert prepared.exports[i-1].object_name==item.object_name
        old={f.name:f for f in editor.parse_serialized_properties(stock,item,None)}
        for key,f in old.items():
            new=fields[key]
            assert before[f.tag_offset:f.value_offset+f.size]==after[new.tag_offset:new.value_offset+new.size]
        changed.append(name)
    assert set(changed)==set(corners) and len(changed)==4
    from wheel_camber import private_tree_data
    expected_header=private_tree_data(stock,'Body_Octane_SF.upk',bytearray(stock.file_bytes[:stock.summary.export_offset]))
    assert bytes(expected_header)==prepared.file_bytes[:prepared.summary.export_offset]
    assert prepared.resolve_object_path(2)!=stock.resolve_object_path(2)
    assert prepared.resolve_object_path(2).split('.')[0].startswith('RSC')


def integration(runtime):
    import native_avatar as avatar
    import rl_upk_editor as editor
    from test_underglow_brightness import stop_fixture_watcher
    assert not avatar.running(),'Game must be closed for the recovery watcher fixture'
    provider=editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
    with tempfile.TemporaryDirectory(prefix='static-',dir=ROOT/'build/camber') as temp:
        folder=Path(temp);game=folder/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
        for name in ['TAGame.upk','GFx_GarageMenu_SF.upk','Body_Octane_SF.upk','Body_Backfire_SF.upk']:
            shutil.copy2(ROOT/'build/camber/originals'/name,cooked/name)
        baseline={p.name:avatar.digest(p) for p in cooked.iterdir()}
        os.environ['ROCKETSWAP_GAME_ROOT']=str(game)
        stockfile=folder/'stock.upk';editor.unpack_package(str(cooked/'Body_Octane_SF.upk'),str(stockfile),provider)
        stock=editor.parse_decrypted_package(stockfile)
        state=folder/'state';config=folder/'config.json'
        def invoke(*args):
            result=subprocess.run([str(runtime),'--underglow','--state',str(state),*args],capture_output=True,text=True,timeout=180,creationflags=0x08000000)
            assert result.returncode==0,result.stdout+result.stderr
        # Recover the exact failing script patch before creating static output.
        failed=ROOT/'build/camber/fix-staged/TAGame.upk'
        if failed.exists():
            (state/'backups').mkdir(parents=True)
            shutil.copy2(cooked/'TAGame.upk',state/'backups'/(baseline['TAGame.upk']+'.upk'))
            shutil.copy2(failed,cooked/'TAGame.upk')
            (state/'session.json').write_text(json.dumps(dict(cooked=str(cooked.resolve()),files={
                'TAGame.upk':dict(original=baseline['TAGame.upk'],before=baseline['TAGame.upk'],applied=avatar.digest(failed))})))
        for enabled,degrees,brightness,expected_hits in [(False,20,100,0),(False,20,100,3),
                (True,20,100,2),(True,20,150,2),(True,45,150,0),(False,45,150,2),(False,0,150,0)]:
            config.write_text(json.dumps(dict(enabled=enabled,camberDegrees=degrees,brightness=brightness,camberAllCars=True)))
            watcher=None
            try:
                invoke('--game',str(game),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
                if enabled or degrees:
                    journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
                    expected={'TAGame.upk','Body_Octane_SF.upk','Body_Backfire_SF.upk'} if not enabled else set(baseline)
                    assert set(journal['files'])==expected
                    assert avatar.digest(cooked/'TAGame.upk')!=baseline['TAGame.upk']
                    checked=folder/'checked.upk';editor.unpack_package(str(cooked/'Body_Octane_SF.upk'),str(checked),provider)
                    check_body(stock,editor.parse_decrypted_package(checked),degrees)
                    timing=json.loads((state/'preparation-timing.json').read_text())
                    assert timing['cachedFiles']==expected_hits,timing
                    invoke('--restore')
                assert {p.name:avatar.digest(p) for p in cooked.iterdir()}==baseline
                print('PASS static camber',enabled,degrees,'zero-angle marked parents, per-owner backend, cache, exact recovery',flush=True)
            finally:
                if (state/'session.json').exists():invoke('--restore')
                if watcher is not None:stop_fixture_watcher(watcher,runtime)

        # Switch directly from an installed all-car session to selected-car mode.
        config.write_text(json.dumps(dict(enabled=False,camberDegrees=20,camberAllCars=True)))
        invoke('--game',str(game),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
        old_watcher=json.loads((state/'session.json').read_text())['watcher']
        try:
            for selected in [None,'Body_Backfire_SF.upk']:
                settings=dict(enabled=False,camberDegrees=20)
                if selected is not None:settings['camberBody']=selected
                config.write_text(json.dumps(settings))
                watcher=None
                try:
                    invoke('--game',str(game),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
                    journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
                    chosen=selected or 'Body_Octane_SF.upk'
                    assert set(journal['files'])=={chosen,'TAGame.upk'},journal
                    assert all(avatar.digest(cooked/name)==expected for name,expected in baseline.items() if name not in (chosen,'TAGame.upk'))
                    assert json.loads((state/'preparation-timing.json').read_text())['rebuiltBodies']==0
                    invoke('--restore')
                    assert all(avatar.digest(cooked/name)==expected for name,expected in baseline.items())
                    print('PASS selected car:',chosen,'one body, cached, unselected cars restored',flush=True)
                finally:
                    if (state/'session.json').exists():invoke('--restore')
                    if watcher is not None:stop_fixture_watcher(watcher,runtime)
        finally:
            stop_fixture_watcher(old_watcher,runtime)

        # Turning camber off retains its saved angle/body while installing no body patch.
        config.write_text(json.dumps(dict(enabled=True,camberEnabled=False,camberDegrees=45,camberBody='Body_Backfire_SF.upk')))
        watcher=None
        try:
            invoke('--game',str(game),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
            journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
            assert set(journal['files'])=={'TAGame.upk','GFx_GarageMenu_SF.upk'}
            assert all(avatar.digest(cooked/name)==baseline[name] for name in baseline if name.startswith('Body_'))
            assert json.loads(config.read_text())['camberDegrees']==45
            invoke('--restore')
            print('PASS camber off: only underglow, saved angle retained, all bodies original',flush=True)
        finally:
            if (state/'session.json').exists():invoke('--restore')
            if watcher is not None:stop_fixture_watcher(watcher,runtime)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--runtime',type=Path,required=True);args=parser.parse_args()
    for v in [True,None,'20',float('nan'),float('inf')]:
        try:normalize_camber(v)
        except ValueError:continue
        raise AssertionError('Invalid camber accepted')
    integration(args.runtime.resolve())
