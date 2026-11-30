"""Settings/movie compatibility and frozen-helper recovery on copied packages."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from instant_suite import normalize,wire

ROOT=Path(__file__).resolve().parents[2]

class Settings(unittest.TestCase):
    def test_defaults_and_bounds(self):
        self.assertFalse(normalize({})['enabled'])
        self.assertEqual(normalize({'delay':99})['delay'],30)
        self.assertEqual(normalize({'delay':-1})['delay'],0)
        self.assertEqual(wire({'enabled':True}),'1|1|freeplay|1.000|current|0|0|0')
    def test_invalid_settings(self):
        for config in [{'queue':'true'},{'action':'arbitrary'},
                       {'delay':float('nan')},{'delay':True},{'enabled':1}]:
            with self.assertRaises(ValueError):normalize(config)


def integration(runtime):
    import native_avatar as avatar
    from test_underglow_brightness import stop_fixture_watcher
    assert not avatar.running(),'Close the game for recovery fixture validation'
    originals=avatar.UPDATED_STOCK
    expected=originals['GFxShell_SF.upk']
    backups=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS/NativeAvatar/backups'
    source=backups/(expected+'.upk')
    assert avatar.digest(source)==expected
    with tempfile.TemporaryDirectory(prefix='suite-',dir=ROOT/'build/instant-suite') as temp:
        folder=Path(temp);game=folder/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
        for name,h in originals.items():
            assert avatar.digest(backups/(h+'.upk'))==h
            shutil.copy2(backups/(h+'.upk'),cooked/name)
        state=folder/'NativeAvatar';profiles=folder/'Profiles';profiles.mkdir()
        config=profiles/'instant-suite.json';avatar_config=profiles/'native-avatar.json';avatar_config.write_text('{}')
        def invoke(*args):
            result=subprocess.run([str(runtime),'--state',str(state),*args],capture_output=True,text=True,timeout=180,creationflags=0x08000000)
            assert result.returncode==0,result.stdout+result.stderr
        for index,settings in enumerate([{'enabled':True},{'enabled':True},{'enabled':True,'action':'menu','delay':3}]):
            config.write_text(json.dumps(settings));watcher=None
            try:
                invoke('--game',str(game),'--config',str(avatar_config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
                journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
                assert set(journal['files'])==avatar.INSTANT_PACKAGES
                assert avatar.digest(cooked/'GFxShell_SF.upk')!=expected
                timing=json.loads((state/'preparation-timing.json').read_text())
                assert timing['cachedFiles']==(2 if index==1 else 0)
                invoke('--restore');assert all(avatar.digest(cooked/n)==h for n,h in originals.items())
                print('PASS frozen Instant Suite: standalone (no avatar/developer titles), settings/cache and exact restore',flush=True)
            finally:
                if (state/'session.json').exists():invoke('--restore')
                if watcher is not None:stop_fixture_watcher(watcher,runtime)
        config.write_text(json.dumps({'enabled':False}))
        invoke('--game',str(game),'--config',str(avatar_config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'))
        assert not (state/'session.json').exists() and all(avatar.digest(cooked/n)==h for n,h in originals.items())
        print('PASS disabled: no session and no game-file edits',flush=True)
        # Compose all three features using the exact same source/patch order.
        work=folder/'compose';work.mkdir()
        from PIL import Image
        image=work/'avatar.png';Image.new('RGBA',(96,96),(25,50,75,255)).save(image)
        avatar.build(cooked/'GFxShell_SF.upk',work/'GFxShell_SF.upk',ROOT/'assets/tools/custom-textures/keys.txt',
                     avatar.portrait(image),(ROOT/'tools/native-cosmetics/NativeAvatar.abc').read_bytes(),work,
                     developer=True,instant={'enabled':True})
        assert avatar.digest(cooked/'GFxShell_SF.upk')==expected
        # Every shell/library copy receives the lazy controller and explicit
        # lifecycle callbacks. Startup's shared HUD library is covered as well.
        import rl_upk_editor as editor,struct
        from avatar_movie import plain,tags
        provider=editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
        def movies(path):
            unpack=work/(path.parent.name+'-inspect.plain')
            editor.unpack_package(str(path),str(unpack),provider);package=editor.parse_decrypted_package(unpack)
            result={}
            for item in package.exports:
                if package.export_class_name(item)!='SwfMovie':continue
                prop=next(p for p in editor.parse_serialized_properties(package,item,None) if p.name=='RawData')
                start=item.serial_offset+prop.value_offset;size=struct.unpack_from('<i',package.file_bytes,start)[0]
                data=plain(package.file_bytes[start+4:start+4+size])
                result[package.resolve_object_path(item.table_index+1)]=[
                    data[a:b] for k,_,a,b in tags(data) if k==82]
            return result
        composed=movies(work/'GFxShell_SF.upk')
        controllers=[]
        for name,blocks in composed.items():
            for data in blocks:
                end=data.index(0,4)
                if data[4:end]==b'RocketSwap_InstantSuite':
                    assert struct.unpack_from('<I',data)[0]==1
                    controllers.append(name)
        assert set(controllers)=={'GFX_EngagementIcon.EngagementIcon','GFX_Shared_CodeLibrary.CodeLibrary','GFX_UIShell.UIShell'}
        avatar.build(cooked/'Startup.upk',work/'Startup.upk',ROOT/'assets/tools/custom-textures/keys.txt',
                     None,(ROOT/'tools/native-cosmetics/NativeAvatar.abc').read_bytes(),work,instant={'enabled':True})
        assert any(b'RocketSwap_InstantSuite\0' in block for blocks in movies(work/'Startup.upk').values() for block in blocks)
        print('PASS current shell encrypted roundtrip with avatar + developer titles + Instant Suite',flush=True)
        # Normal launches first install the shipped ticker/preset bridge.
        ticker=ROOT/'assets/tools/menu-ticker/GFxShell_SF.updated.upk'
        assert avatar.digest(ticker)==avatar.UPDATED_SHELL
        backup=folder/'MenuTicker/Backups'/('GFxShell_SF.'+expected[:8]+'.orig.upk')
        backup.parent.mkdir(parents=True);shutil.copy2(source,backup)
        shutil.copy2(ticker,cooked/'GFxShell_SF.upk')
        config.write_text(json.dumps({'enabled':True}));watcher=None
        try:
            invoke('--game',str(game),'--config',str(avatar_config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()))
            journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
            assert journal['files']['GFxShell_SF.upk']['before']==avatar.UPDATED_SHELL
            invoke('--restore');assert all(avatar.digest(cooked/n)==h for n,h in originals.items())
            print('PASS frozen Instant Suite composes with current shipped ticker/preset bridge and restores original',flush=True)
        finally:
            if (state/'session.json').exists():invoke('--restore')
            if watcher is not None:stop_fixture_watcher(watcher,runtime)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--runtime',type=Path);args=parser.parse_args()
    result=unittest.TextTestRunner().run(unittest.defaultTestLoader.loadTestsFromTestCase(Settings))
    if not result.wasSuccessful():raise SystemExit(1)
    if args.runtime:integration(args.runtime.resolve())
