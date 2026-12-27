"""Frozen title bridge + preparation/recovery on copies of verified original packages only."""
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
    fixtures=ROOT/'build/special-titles-20261025';fixtures.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix='frozen-',dir=fixtures))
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
    # Protocol 4 carries the title text, so a key this build never heard of works.
    # One bad entry is skipped and the rest are still served.
    entry=dict(primaryId=identity,expiresAtMs=190000,titleKey='added_later',title='ADDED LATER (#1)!',color='#123456',glowColor='#ABCDEF')
    bad=dict(entry,primaryId='Epic|'+'b'*32,title='BAD\tTEXT')
    (roster/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=100000,roster=[bad,entry])))
    assert module.roster(roster,110000)=='RSDEV3\n80.0\t'+identity+'\t123456\tABCDEF\tADDED LATER (#1)!\n'
    assert module.roster(roster,190000)=='RSDEV3\n'
    # Far more players than the game reads: the ones in the match are always served.
    crowd=['Epic|%032x'%i for i in range(5000)]
    (roster/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=100000,roster=[dict(entry,primaryId=who) for who in crowd])))
    for start in range(0,5000,625):
        match=crowd[start:start+8]
        lines=module.roster(roster,110000,dict.fromkeys(match)).split('\n')[1:-1]
        assert [line.split('\t')[1] for line in lines[:8]]==match and len(lines)==256
    assert (runtime.parent/'_internal/DeveloperTitle.abc').read_bytes()==(ROOT/'tools/native-cosmetics/DeveloperTitle.abc').read_bytes()
    print('PASS: actual frozen bridge serves bounded, finite title leases with and without title text; compiled ABC matches source',flush=True)
    assert not avatar.running(),'Close Rocket League before this isolated preparation test'
    cooked=work/'game/TAGame/CookedPCConsole';cooked.mkdir(parents=True)
    local=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS'
    # The game is only ever read. Any version the helper supports will do.
    installed=Path((local/'game-path.txt').read_text('utf-8-sig').strip())/'TAGame/CookedPCConsole'
    originals={}
    for name in list(avatar.STOCK|INVENTORY):
        store=local/('NativeInventory' if name in INVENTORY else 'NativeAvatar')/'backups'
        known=avatar.verified_stock(name)
        candidates=[installed/name,*(store/(sha+'.upk') for sha in sorted(known))]
        source=next((path for path in candidates if path.is_file() and avatar.digest(path) in known),None)
        assert source,'No verified original of '+name+' on this PC; repair the game files and try again'
        shutil.copy2(source,cooked/name);originals[name]=avatar.digest(cooked/name)
    # The shared package editor discovers its game root using TAGame.upk.
    shutil.copy2(installed/'TAGame.upk',cooked/'TAGame.upk')
    discovery_hash=avatar.digest(cooked/'TAGame.upk')
    config=work/'disabled-avatar.json';config.write_text('{"enabled":false}')
    # Recovery can fall back to the game folder saved in Settings. Give the helper
    # its own empty settings folder so it can never reach the installed game.
    settings=work/'settings';settings.mkdir()
    environment=dict(os.environ,LOCALAPPDATA=str(settings))
    states=[]
    def invoke(state,*flags):
        command=[str(runtime),'--state',str(state),*flags]
        result=subprocess.run(command,capture_output=True,text=True,timeout=180,creationflags=0x08000000,env=environment)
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
