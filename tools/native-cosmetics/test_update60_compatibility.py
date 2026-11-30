"""Prepare/restore on Epic-verified Update60.1 copies, never the installed game."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[2]
sys.path[:0]=[str(ROOT/'tools'/name) for name in
             ('CarColorsRuntime','live-preset-ui','menu-ticker-runtime','custom-texture-runtime/Backend')]
import native_avatar as avatar
from test_underglow_brightness import stop_fixture_watcher


def run(inputs,runtime=None,baseline=None):
    inputs=inputs.resolve();runtime=runtime.resolve() if runtime else None
    assert not avatar.running(),'Close Rocket League before copied-package integration checks.'
    expected={name:avatar.digest(inputs/name) for name in
              ('ProjectX.upk','GFxShell_SF.upk','Startup.upk','Engine.upk','TAGame.upk',
               'GFX_StartMenu_SF.upk','GFX_PlayMenuV4_SF.upk','GFx_GarageMenu_SF.upk')}
    assert expected['GFxShell_SF.upk']==avatar.UPDATE60_STOCK['GFxShell_SF.upk']
    assert expected['Startup.upk']==avatar.UPDATE60_STOCK['Startup.upk']
    fixture_root=ROOT/'build/game-update-20261106/integration';fixture_root.mkdir(exist_ok=True)
    checks=[]
    with tempfile.TemporaryDirectory(prefix='frozen-' if runtime else 'source-',dir=fixture_root) as temp:
        folder=Path(temp);game=folder/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
        for name in expected:shutil.copyfile(inputs/name,cooked/name)
        state_root=folder/'state';state_root.mkdir();config=folder/'config.json';config.write_text('{}')
        env=dict(os.environ,LOCALAPPDATA=str(folder/'AppData'),ROCKETSWAP_GAME_ROOT=str(game),PYTHONDONTWRITEBYTECODE='1')
        paths=[str(ROOT/'tools'/name) for name in ('native-cosmetics','CarColorsRuntime','live-preset-ui','menu-ticker-runtime','custom-texture-runtime/Backend')]
        env['PYTHONPATH']=os.pathsep.join(paths+[env.get('PYTHONPATH','')])
        executable=runtime if runtime else Path(sys.executable).resolve()
        prefix=[str(runtime)] if runtime else [sys.executable,str(Path(avatar.__file__).resolve())]
        active=[]
        def invoke(state,*flags,success=True):
            result=subprocess.run(prefix+['--state',str(state),*map(str,flags)],env=env,capture_output=True,
                text=True,encoding='utf-8',timeout=180,creationflags=0x08000000)
            value=json.loads(result.stdout)
            assert (result.returncode==0)==success and value['success']==success,(value,result.stderr)
            return value
        def prepare(state,flags=(),configuration=None):
            config.write_text(json.dumps(configuration or {}),encoding='utf-8')
            value=invoke(state,*flags,'--game',game,'--config',config,
                '--keys',ROOT/'assets/tools/custom-textures/keys.txt','--parent',os.getpid())
            journal=json.loads((state/'session.json').read_text(encoding='utf-8'))
            active.append((state,flags,journal['watcher']))
            for name,entry in journal['files'].items():
                assert entry['original']==expected[name],(name,entry)
                assert avatar.digest(state/'backups'/(entry['original']+'.upk'))==expected[name]
                assert avatar.digest(cooked/name)==entry['applied']
            return value,journal
        def restore():
            state,flags,pid=active.pop()
            try:invoke(state,*flags,'--restore')
            finally:stop_fixture_watcher(pid,executable)
            assert not (state/'session.json').exists()
        try:
            if baseline:
                state=state_root/'OldInventory'
                command=[str(baseline.resolve()),'--inventory','--game',str(game),'--state',str(state),
                    '--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid())]
                result=subprocess.run(command,env=env,capture_output=True,text=True,encoding='utf-8',timeout=90,creationflags=0x08000000)
                value=json.loads(result.stdout)
                assert result.returncode and not value['success']
                assert value['message']=='Update RocketSwap for this game build before spawning items.',value
                assert avatar.digest(cooked/'ProjectX.upk')==expected['ProjectX.upk'] and not (state/'session.json').exists()
                checks.append('original reported inventory rejection reproduced by previous frozen helper')
            stale_state = state_root/'StaleInventory'
            stale_state.mkdir()
            stale_journal = stale_state/'session.json'
            from inventory_package import STOCK
            old_record = dict(cooked=str(cooked), token='old-session',
                              files={'ProjectX.upk': dict(original=STOCK, before=STOCK, applied='a'*64)})
            stale_journal.write_text(json.dumps(old_record), encoding='utf-8')
            previous = (cooked/'ProjectX.upk').read_bytes()
            invoke(stale_state, '--inventory', '--restore')
            assert not stale_journal.exists() and (cooked/'ProjectX.upk').read_bytes() == previous
            checks.append('verified launcher replacement retires an old inventory journal without rewriting ProjectX')
            for title in (False,True):
                flags=('--inventory','--developer-titles') if title else ('--inventory',)
                _,journal=prepare(state_root/'NativeInventory',flags)
                assert set(journal['files'])=={'ProjectX.upk'}
                restore();assert avatar.digest(cooked/'ProjectX.upk')==expected['ProjectX.upk']
            checks.append('inventory and combined inventory/title transport prepare and restore exact new original')

            # Match normal launch order: menu, inventory transport, then the UI.
            prepare(state_root/'NativeInventory',('--inventory','--developer-titles'))
            backups=state_root/'MenuTicker/Backups';backups.mkdir(parents=True)
            shutil.copyfile(inputs/'GFxShell_SF.upk',backups/('GFxShell_SF.'+expected['GFxShell_SF.upk'][:8]+'.orig.upk'))
            profiles=state_root/'Profiles';profiles.mkdir()
            shutil.copyfile(ROOT/'assets/tools/menu-ticker/GFxShell_SF.update60.upk',cooked/'GFxShell_SF.upk')
            _,journal=prepare(state_root/'NativeAvatar',('--developer-titles',),dict(enabled=False))
            assert set(journal['files'])==avatar.INSTANT_PACKAGES
            restore()
            assert all(avatar.digest(cooked/name)==expected[name] for name in avatar.STOCK)
            checks.append('shared-title viewer works with profile picture and Instant Suite disabled')
            (profiles/'instant-suite.json').write_text(json.dumps(dict(enabled=True,action='menu',delay=3)))
            from PIL import Image
            image=folder/'avatar.png';Image.new('RGBA',(96,96),(35,97,203,255)).save(image)
            for cycle in range(2):
                shutil.copyfile(ROOT/'assets/tools/menu-ticker/GFxShell_SF.update60.upk',cooked/'GFxShell_SF.upk')
                assert avatar.digest(cooked/'GFxShell_SF.upk')==avatar.UPDATE60_SHELL
                state=state_root/'NativeAvatar'
                _,journal=prepare(state,('--developer-titles',),dict(enabled=True,image=str(image)))
                assert set(journal['files'])==set(avatar.STOCK)
                assert journal['files']['GFxShell_SF.upk']['before']==avatar.UPDATE60_SHELL
                timing=json.loads((state/'preparation-timing.json').read_text())
                assert timing['cachedFiles']==(4 if cycle else 0),timing
                restore()
                assert all(avatar.digest(cooked/name)==expected[name] for name in avatar.STOCK)
            restore()
            checks.append('menu plus inventory, portrait, shared titles and Instant Suite compose; repeat cache hit; exact own-revision recovery')

            prepare(state_root/'NativePing',('--ping',),dict(preferencesVersion=1,enabled=True,minimum=24,maximum=48))
            restore();assert avatar.digest(cooked/'Engine.upk')==expected['Engine.upk']
            checks.append('ping preparation and recovery retain the verified new Engine original')
            prepare(state_root/'NativeUnderglow',('--underglow',),dict(enabled=True,camberEnabled=False))
            restore();assert avatar.digest(cooked/'TAGame.upk')==expected['TAGame.upk']
            assert avatar.digest(cooked/'GFx_GarageMenu_SF.upk')==expected['GFx_GarageMenu_SF.upk']
            checks.append('underglow preparation and recovery retain new TAGame and unchanged Garage originals')

            # A known revision is not permission to install on a damaged/foreign file.
            corrupt=bytearray((cooked/'ProjectX.upk').read_bytes());corrupt[-1]^=1
            (cooked/'ProjectX.upk').write_bytes(corrupt)
            value=invoke(state_root/'UnknownInventory','--inventory','--game',game,'--config',config,
                '--keys',ROOT/'assets/tools/custom-textures/keys.txt',success=False)
            assert 'Update RocketSwap' in value['message']
            bad_hash = avatar.digest(cooked/'ProjectX.upk')
            assert value['technicalReason'] == 'stage=inventory_stock_check package=ProjectX.upk observed_sha256=' + bad_hash
            assert (cooked/'ProjectX.upk').read_bytes()==corrupt
            assert not (state_root/'UnknownInventory/session.json').exists()
            stale_journal.write_text(json.dumps(old_record), encoding='utf-8')
            value = invoke(stale_state, '--inventory', '--restore', success=False)
            assert value['technicalReason'] == 'stage=inventory_recovery_check package=ProjectX.upk observed_sha256=' + bad_hash
            assert json.loads(stale_journal.read_text('utf-8')) == old_record and (cooked/'ProjectX.upk').read_bytes() == corrupt
            shutil.copyfile(inputs/'ProjectX.upk',cooked/'ProjectX.upk')
            checks.append('unknown or corrupt inventory source still refused without a write or recovery session')
            assert all(avatar.digest(cooked/name)==digest for name,digest in expected.items())
        finally:
            while active:restore()
    assert all(avatar.digest(inputs/name)==digest for name,digest in expected.items())
    report=dict(success=True,runtime=str(runtime) if runtime else 'source',checks=checks,fixturesUnchanged=True)
    target=ROOT/'build/game-update-20261106'/('frozen-integration.json' if runtime else 'source-integration.json')
    target.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    for check in checks:print('PASS: '+check,flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inputs',type=Path,required=True)
    parser.add_argument('--runtime',type=Path)
    parser.add_argument('--baseline',type=Path)
    args=parser.parse_args();run(args.inputs,args.runtime,args.baseline)
