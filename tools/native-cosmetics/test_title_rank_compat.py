"""Compose actual rank/reward renderers and titles on verified package copies."""
from pathlib import Path
import argparse,hashlib,json,marshal,os,shutil,struct,subprocess,sys,tempfile,types
from unittest.mock import patch
from PyInstaller.archive.readers import CArchiveReader
import native_avatar as source_avatar
from avatar_movie import plain,tags

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/RankRewardRuntime'))
import reward_level
import abclib

def load_frozen(runtime):
    archive=CArchiveReader(str(runtime))
    module=types.ModuleType('frozen_avatar_contract')
    module.__file__=str(runtime.parent/'_internal/native_avatar.py')
    exec(marshal.loads(archive.extract('native_avatar')),module.__dict__)
    return module

def movie_abcs(avatar,path,work):
    output=work/'inspection.upk'
    avatar.editor.unpack_package(str(path),str(output),avatar.editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt')))
    package=avatar.editor.parse_decrypted_package(output)
    export=next(e for e in package.exports if package.resolve_name(e.object_name)=='CodeLibrary' and package.export_class_name(e)=='SwfMovie')
    prop=next(p for p in avatar.editor.parse_serialized_properties(package,export,None) if p.name=='RawData')
    pos=export.serial_offset+prop.value_offset;size=struct.unpack_from('<i',package.file_bytes,pos)[0]
    movie=plain(package.file_bytes[pos+4:pos+4+size])
    return [movie[movie.index(0,a+4,b)+1:b] for kind,_,a,b in tags(movie) if kind==82]

def run(runtime,reward_runtime,instant=False):
    avatar=load_frozen(runtime)
    local=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS'
    baseline=source_avatar.STOCK
    workroot=ROOT/'build/rank-title-compat-20261025'
    checked=0
    for updated in (False,True):
        originals=baseline | (source_avatar.UPDATED_STOCK if updated else {})
        if not all((local/'NativeAvatar/backups'/(sha+'.upk')).is_file() for sha in originals.values()):
            print('SKIP: older revision backups unavailable; current revision remains required.',flush=True)
            continue
        with tempfile.TemporaryDirectory(dir=workroot,prefix='packages-') as tmp:
            work=Path(tmp);cooked=work/'game/TAGame/CookedPCConsole';cooked.mkdir(parents=True)
            for name,expected in originals.items():
                source=local/'NativeAvatar/backups'/(expected+'.upk')
                assert avatar.digest(source)==expected
                shutil.copy2(source,cooked/name)
            game=Path((local/'game-path.txt').read_text().strip())
            shutil.copy2(game/'TAGame/CookedPCConsole/TAGame.upk',cooked/'TAGame.upk')
            (cooked/'ProjectX.upk').write_bytes(b'disposable transport fixture')
            profile=work/'profile';inventory=profile/'NativeInventory';inventory.mkdir(parents=True)
            if instant:
                (profile/'Profiles').mkdir()
                (profile/'Profiles/instant-suite.json').write_text('{"enabled":true}')
            (inventory/'session.json').write_text(json.dumps(dict(developerBridge=2,files={'ProjectX.upk':dict(applied=avatar.digest(cooked/'ProjectX.upk'))})))
            state=profile/'NativeAvatar';config=work/'avatar-off.json';config.write_text('{"enabled":false}')
            args=types.SimpleNamespace(state=state,config=config,game=work/'game',developer_titles=True,parent=os.getpid(),keys=ROOT/'assets/tools/custom-textures/keys.txt')
            commands=[]
            def watcher(command,**kwargs):
                commands.append(command)
                Path(command[command.index('--ready')+1]).write_bytes(b'ready')
                return types.SimpleNamespace(pid=12345,poll=lambda:None)
            # Preparation and recovery are confined to this disposable game.
            # The installed game can remain open; no production guard is changed.
            with patch.object(avatar,'closed',lambda:None),patch.object(avatar.subprocess,'Popen',watcher),patch.object(sys,'frozen',True,create=True),patch.object(sys,'executable',str(runtime)):
                avatar.prepare(args)
            journal=json.loads((state/'session.json').read_text())
            assert set(journal['files'])=={'GFxShell_SF.upk','Startup.upk'}
            assert (state/('developer-'+journal['token'])).exists() and '--watch' in commands[0]
            before=movie_abcs(avatar,cooked/'GFxShell_SF.upk',work)
            assert any('DeveloperTitle' in abclib.locate(abc,'','')['multinames'] for abc in before)
            rank=profile/'RankSpoofing';stage=rank/'Staged';backup=rank/'Backups';backup.mkdir(parents=True)
            environment=os.environ.copy();environment['ROCKETSWAP_RANK_BACKUP_DIR']=str(backup)
            environment['ROCKETSWAP_GAME_ROOT']=str(work/'game')
            result=subprocess.run([str(ROOT/'assets/tools/rank/backend/rank_spoof.exe'),'apply','--cooked',str(cooked),'--output-dir',str(stage),'--playlist-id','11','--rank-tier','22','--mmr','2000'],env=environment,capture_output=True,text=True,timeout=120,creationflags=0x08000000)
            assert result.returncode==0,result.stdout+result.stderr
            play='GFX_PlayMenuV4_SF.upk';assert avatar.digest(stage/play)!=originals[play]
            shutil.copy2(cooked/play,backup/(play+'.orig'));shutil.copy2(stage/play,cooked/play)
            assert avatar.digest(cooked/'Startup.upk')==journal['files']['Startup.upk']['applied']
            shell=cooked/'GFxShell_SF.upk';shutil.copy2(shell,backup/'GFxShell_SF.session-original')
            result=subprocess.run([str(reward_runtime),'--input',str(shell),'--output',str(stage/shell.name),'--keys',str(args.keys),'--level','7','--wins','9'],capture_output=True,text=True,timeout=120,creationflags=0x08000000)
            assert result.returncode==0,result.stdout+result.stderr
            shutil.copy2(stage/shell.name,shell)
            (rank/'reward-session.json').write_text(json.dumps(dict(Target=str(shell),Before=journal['files'][shell.name]['applied'].upper(),After=avatar.digest(shell).upper())))
            after=movie_abcs(avatar,shell,work);assert len(after)==len(before)
            changed=0
            for old,new in zip(before,after):
                if old==new:continue
                changed+=1;info=abclib.locate(old,'SeasonReward','Level',static=True)
                assert info['target'] is not None
                targets=[abclib.locate(old,'SeasonReward',name,static=True)['target'] for name in ('Level','Wins')]
                check=abclib.locate(new,'','')
                for method,(_,length,at) in info['bodies'].items():
                    _,new_length,new_at=check['bodies'][method]
                    body=new[new_at:new_at+new_length]
                    if method in targets:
                        value=7 if method==targets[0] else 9
                        assert body.endswith(bytes((0x24,value,0x48)))
                    else:assert body==old[at:at+length], 'Reward renderer changed an unrelated method'
            assert changed==1
            print('PASS: '+('updated' if updated else 'original')+' UI'+(' with Instant Suite' if instant else '')+': actual frozen title preparation + shipped rank renderer + rebuilt reward renderer preserve scoreboard hooks and both reward getters.',flush=True)
            # Simulate a terminated rank owner: reward journal is still present.
            with patch.object(avatar,'closed',lambda:None):avatar.restore(state,journal['token'])
            assert not (rank/'reward-session.json').exists()
            assert avatar.digest(shell)==originals[shell.name]
            assert avatar.digest(cooked/'Startup.upk')==originals['Startup.upk']
            # Rank owns this separate menu; avatar recovery must leave it alone.
            assert avatar.digest(cooked/play)==avatar.digest(stage/play)
            shutil.copy2(backup/(play+'.orig'),cooked/play)
            assert all(avatar.digest(cooked/name)==sha for name,sha in originals.items())
            print('PASS: abandoned rank/reward recovery restores every original package exactly; only fixture files were written.',flush=True)
            checked+=1
    assert checked>0, 'No supported package fixture was available'

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--runtime',type=Path,required=True);parser.add_argument('--reward',type=Path,required=True);parser.add_argument('--instant',action='store_true')
    args=parser.parse_args();run(args.runtime.resolve(),args.reward.resolve(),args.instant)
