"""Benchmark the packaged helper against stock backup copies, never installed files."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from wheel_camber import supported_bodies
from appearance_cache import LegacyAppearance
import native_avatar as avatar
from test_underglow_brightness import stop_fixture_watcher

ROOT=Path(__file__).resolve().parents[2]


def run(runtime, selected=False):
    assert not avatar.running(),'Close the game for fixture watcher validation'
    original_state=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS/NativeUnderglow'
    sources=dict(supported_bodies())
    sources.update({'TAGame.upk':'6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
                    'GFx_GarageMenu_SF.upk':'bac838c520986b538978f46c724f123faf3d874965c022cdbbcfcc80dba377d1'})
    reports=[];parent=ROOT/'build/camber';parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='performance-',dir=parent) as temp:
        folder=Path(temp).resolve();assert folder.is_relative_to(parent.resolve())
        game=folder/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
        for name,expected in sources.items():
            source=original_state/'backups'/(expected+'.upk')
            assert avatar.digest(source)==expected,name
            shutil.copy2(source,cooked/name)
        os.environ['ROCKETSWAP_GAME_ROOT']=str(game)
        config=folder/'settings.json';config.write_text(json.dumps(dict(enabled=True,brightness=200,camberDegrees=20,camberAllCars=not selected)))
        keys=ROOT/'assets/tools/custom-textures/keys.txt'
        inputs=dict(sources=sources,keys=avatar.digest(keys),module=avatar.digest(runtime.parent/'_internal/NativeUnderGlowStock.abc'),
                    brightness=200.0,camber=20.0,enabled=True,appearanceRevision=4)
        previous=LegacyAppearance(original_state/'prepared-cache',inputs,sources)
        legacy_state=folder/'migrated-state'
        if previous.files:
            destination=legacy_state/'prepared-cache'/previous.path.name;destination.mkdir(parents=True)
            for source in previous.path.iterdir():
                if source.is_file():os.link(source,destination/source.name)
        cases=[('cold',folder/'fresh-state'),('warm',folder/'fresh-state')]
        if previous.files:cases.append(('previous-20-degree-cache',legacy_state))
        for label,state in cases:
            def invoke(*args):
                result=subprocess.run([str(runtime),'--underglow','--state',str(state),*args],capture_output=True,text=True,timeout=180,creationflags=0x08000000)
                assert result.returncode==0,result.stdout+result.stderr
            watcher=None
            try:
                invoke('--game',str(game),'--config',str(config),'--keys',str(keys),'--parent',str(os.getpid()))
                journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
                timing=json.loads((state/'preparation-timing.json').read_text());timing['case']=label
                reports.append(timing);print(json.dumps(timing),flush=True)
                expected_files={'Body_Octane_SF.upk','TAGame.upk','GFx_GarageMenu_SF.upk'} if selected else set(sources)
                assert set(journal['files'])==expected_files
                if label=='warm':assert timing['cachedFiles']==len(expected_files) and timing['rebuiltBodies']==0
                if label=='previous-20-degree-cache':assert timing['migratedFiles']==len(expected_files) and timing['rebuiltBodies']==0
                invoke('--restore')
                assert all(avatar.digest(cooked/name)==expected for name,expected in sources.items())
            finally:
                if (state/'session.json').exists():invoke('--restore')
                if watcher is not None:stop_fixture_watcher(watcher,runtime)
    (ROOT/('build/camber/selected-launch-performance.json' if selected else 'build/camber/launch-performance.json')).write_text(json.dumps(reports,indent=2))
    print('PASS',len(expected_files),'prepared files, cold/warm/migration cache and all 185 fixture originals restored',flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--runtime',type=Path,required=True)
    parser.add_argument('--selected',action='store_true')
    args=parser.parse_args();run(args.runtime.resolve(),args.selected)
