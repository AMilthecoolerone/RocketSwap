"""Frozen title bridge + preparation/recovery on copies of verified backups only."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import types
import tempfile
from PyInstaller.archive.readers import CArchiveReader
import native_avatar as avatar
from native_inventory import STOCK as INVENTORY
from test_underglow_brightness import stop_fixture_watcher

ROOT=Path(__file__).resolve().parents[2]

def run(runtime):
    runtime=runtime.resolve()
    work=Path(tempfile.mkdtemp(prefix='frozen-',dir=ROOT/'build/special-titles-20261025'))
    archive=CArchiveReader(str(runtime)).open_embedded_archive('PYZ.pyz')
    module=types.ModuleType('frozen_developer_bridge')
    exec(archive.extract('developer_bridge'),module.__dict__)
    roster=work/'roster';roster.mkdir()
    identity='Epic|'+'a'*32
    for key in module.TITLE_KEYS:
        (roster/'roster.json').write_text(json.dumps(dict(protocol=2,fetchedAtMs=100000,
            roster=[dict(primaryId=identity,expiresAtMs=190000,titleKey=key,color='#123456',glowColor='#ABCDEF')])))
        assert module.roster(roster,110000)=='RSDEV2\n35.0\t'+identity+'\t'+key+'\t123456\tABCDEF\n'
        assert module.roster(roster,145001)=='RSDEV2\n'
    assert (runtime.parent/'_internal/DeveloperTitle.abc').read_bytes()==(ROOT/'tools/native-cosmetics/DeveloperTitle.abc').read_bytes()
    print('PASS: actual frozen bridge serves all nine bounded, finite title leases; compiled ABC matches source',flush=True)
    assert not avatar.running(),'Close Rocket League before this isolated preparation test'
    cooked=work/'game/TAGame/CookedPCConsole';cooked.mkdir(parents=True)
    local=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS'
    originals=avatar.STOCK|avatar.UPDATED_STOCK|INVENTORY
    for name,sha in originals.items():
        source=local/('NativeInventory' if name in INVENTORY else 'NativeAvatar')/'backups'/(sha+'.upk')
        assert avatar.digest(source)==sha
        shutil.copy2(source,cooked/name)
    # The shared package editor discovers its game root using TAGame.upk.
    game=Path((local/'game-path.txt').read_text().strip())
    shutil.copy2(game/'TAGame/CookedPCConsole/TAGame.upk',cooked/'TAGame.upk')
    discovery_hash=avatar.digest(cooked/'TAGame.upk')
    config=work/'disabled-avatar.json';config.write_text('{"enabled":false}')
    states=[]
    def invoke(state,*flags):
        command=[str(runtime),'--state',str(state),*flags]
        result=subprocess.run(command,capture_output=True,text=True,timeout=180,creationflags=0x08000000)
        assert result.returncode==0,result.stdout+result.stderr
    try:
        for feature,flag in [('NativeInventory',['--inventory']),('NativeAvatar',[])]:
            state=work/feature
            invoke(state,*flag,'--game',str(work/'game'),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),
                '--parent',str(os.getpid()),'--developer-titles')
            journal=json.loads((state/'session.json').read_text());states.append((state,flag,journal['watcher']))
            assert journal['files']
            assert all(avatar.digest(cooked/name)==record['applied'] for name,record in journal['files'].items())
        print('PASS: actual frozen native transport and title-only UI prepare correctly on copied packages',flush=True)
    finally:
        for state,flag,pid in reversed(states):
            try: invoke(state,*flag,'--restore')
            finally: stop_fixture_watcher(pid,runtime)
    assert {name:avatar.digest(cooked/name) for name in originals}==originals
    assert avatar.digest(cooked/'TAGame.upk')==discovery_hash
    print('PASS: exact original bytes restored for all five copied packages; installed game untouched',flush=True)

if __name__=='__main__':run(Path(sys.argv[1]))
