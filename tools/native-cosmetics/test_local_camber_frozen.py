"""Final frozen owner-only camber smoke on copies of current game packages."""
import json,os,shutil,struct,subprocess,tempfile
from pathlib import Path
import native_avatar as avatar
import rl_upk_editor as editor
from test_underglow_brightness import stop_fixture_watcher
from test_wheel_camber import check_body
from local_wheel_camber import build_changes

ROOT=Path(__file__).resolve().parents[2]

def run(runtime):
    assert not avatar.running()
    with tempfile.TemporaryDirectory(prefix='final-',dir=ROOT/'build/camber-local') as temp:
        root=Path(temp);game=root/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
        for name in ('TAGame.upk','Body_Octane_SF.upk','Body_Backfire_SF.upk'):
            shutil.copy2(ROOT/'build/camber/originals'/name,cooked/name)
        before={p.name:avatar.digest(p) for p in cooked.iterdir()}
        state=root/'state';config=root/'config.json';config.write_text(json.dumps(dict(enabled=False,camberEnabled=True,camberDegrees=20)))
        def invoke(*args):
            result=subprocess.run([str(runtime),'--underglow','--state',str(state),*args],capture_output=True,text=True,timeout=180,creationflags=0x08000000)
            assert result.returncode==0,result.stdout+result.stderr
        provider=editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
        for warm in (False,True):
            watcher=None
            try:
                invoke('--game',str(game),'--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
                journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
                assert set(journal['files'])=={'TAGame.upk','Body_Octane_SF.upk'}
                assert avatar.digest(cooked/'Body_Backfire_SF.upk')==before['Body_Backfire_SF.upk']
                packages={}
                for name in ('TAGame.upk','Body_Octane_SF.upk'):
                    stock=root/('stock-'+name);prepared=root/('prepared-'+name)
                    editor.unpack_package(str(ROOT/'build/camber/originals'/name),str(stock),provider)
                    editor.unpack_package(str(cooked/name),str(prepared),provider)
                    p=editor.parse_decrypted_package(stock);q=editor.parse_decrypted_package(prepared)
                    packages[name]=(p,q)
                    assert p.imports==q.imports
                    if name.startswith('Body_'):
                        check_body(p,q,20)
                    else:
                        expected=build_changes(p,20)
                        for i,item in enumerate(p.exports,1):
                            assert q.object_data(q.exports[i-1])==expected.get(i,p.object_data(item))
                # Execute the shipped script against actual serialized copied
                # rotation properties; native instancing discards object names.
                from test_local_wheel_camber import VM,car
                body=packages['Body_Octane_SF.upk'][1]
                old,code_package=packages['TAGame.upk']
                for local in (False,True):
                    owner=car(local)
                    for item in body.exports:
                        if body.export_class_name(item)!='SkelControlSingleBone':continue
                        fields=editor.parse_serialized_properties(body,item,None)
                        fs={f.name:f for f in fields}
                        if 'BoneRotation' not in fs or 'ControlName' not in fs:continue
                        corner=fs['ControlName'].value
                        if corner not in owner['mesh']['controls']:continue
                        owner['mesh']['controls'][corner]['rotation']=struct.unpack_from('<iii',body.object_data(item),fs['BoneRotation'].value_offset)
                    for index in build_changes(old,20):
                        raw=old.object_data(old.exports[index-1]);memory,size=struct.unpack_from('<II',raw,40)
                        new=code_package.object_data(code_package.exports[index-1]);new_size=struct.unpack_from('<I',new,44)[0]
                        vm=VM(code_package,new[48+size-3:48+new_size],memory-3).decode()
                        target=old.resolve_object_path(index)
                        if target.startswith('CarPreview'):continue
                        vm.run(owner['mesh'] if target.startswith('CarMesh') else owner)
                    expected_roll=round(20*65536/360)
                    assert [v['rotation'][2] for v in owner['mesh']['controls'].values()]==(
                        [expected_roll,-expected_roll,expected_roll,-expected_roll] if local else [0]*4)
                timing=json.loads((state/'preparation-timing.json').read_text())
                assert timing['cachedFiles']==(2 if warm else 0)
                invoke('--restore');assert all(avatar.digest(cooked/n)==h for n,h in before.items())
                print('PASS final frozen local camber:', 'warm' if warm else 'cold', 'exact three callbacks, zero defaults, selected body and restore',flush=True)
            finally:
                if (state/'session.json').exists():invoke('--restore')
                if watcher is not None:stop_fixture_watcher(watcher,runtime)

if __name__=='__main__':
    import sys
    run(Path(sys.argv[1]).resolve())
