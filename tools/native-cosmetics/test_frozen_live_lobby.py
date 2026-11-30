"""Exercise shipped lobby preparation/cache/recovery using an isolated game copy."""
from pathlib import Path
import json
import os
import shutil
import signal
import subprocess
import tempfile
import native_avatar as avatar
from probe_underglow_tab import SOURCE

ROOT=Path(__file__).resolve().parents[2]
helper=Path(os.environ.get('ROCKETSWAP_LOBBY_TEST_RUNTIME',str(ROOT/'assets/tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe')))
workspace=ROOT/'build/lobby-live-check';workspace.mkdir(parents=True,exist_ok=True)
before=avatar.digest(SOURCE)
avatar.closed()
with tempfile.TemporaryDirectory(prefix='frozen-',dir=workspace) as folder:
    root=Path(folder);game=root/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
    shutil.copy2(SOURCE,cooked/SOURCE.name)
    shutil.copy2(SOURCE.parent/'MENU_Main_p.upk',cooked/'MENU_Main_p.upk')
    for name in ('Core.upk','Engine.upk'):shutil.copy2(SOURCE.parent/name,cooked/name)
    body_name='body_grain_SF.upk'
    shutil.copy2(SOURCE.parent/body_name,cooked/body_name)
    body_before=avatar.digest(cooked/body_name)
    menu_before=avatar.digest(cooked/'MENU_Main_p.upk')
    from lobby_menu import EXTRA
    for _,levels in EXTRA.values():
        for level in levels:(cooked/(level+'.upk')).touch()
    state=root/'NativeUnderglow';config=root/'Profiles/native-underglow.json';result=root/'result.json'
    config.parent.mkdir();config.write_text('{"enabled":false,"camberEnabled":true,"camberDegrees":20}')
    (root/'Appearance').mkdir();(root/'Appearance/settings.json').write_text('{"headlightsEnabled":true,"headlightsColor":"FF8000"}')
    (root/'WheelTrim').mkdir();(root/'WheelTrim/settings.json').write_text('{"enabled":true,"mode":"solid","color":"00FF00"}')
    prepare=[str(helper),'--underglow','--live-lobby','--game',str(game),'--state',str(state),
             '--config',str(config),'--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),
             '--parent',str(os.getpid()),'--result',str(result)]
    restore=[str(helper),'--underglow','--restore','--state',str(state),'--result',str(result)]
    watchers=[]
    def run(command):
        process=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,
                               timeout=180,creationflags=0x08000000)
        assert process.returncode==0,process.stdout
        assert json.loads(result.read_text())['success'],result.read_text()
    try:
        for iteration in range(3):
            if iteration==2:config.write_text('{"enabled":false,"camberEnabled":true,"camberDegrees":30}')
            run(prepare)
            journal=json.loads((state/'session.json').read_text());watchers.append(journal['watcher'])
            assert journal['liveLobby']==1
            assert set(journal['files'])=={'TAGame.upk','MENU_Main_p.upk',body_name}
            assert avatar.digest(cooked/SOURCE.name)==journal['files']['TAGame.upk']['applied']!=before
            assert avatar.digest(cooked/body_name)!=body_before
            if iteration==0:prepared_body=avatar.digest(cooked/body_name)
            else:
                assert avatar.digest(cooked/body_name)==prepared_body
                assert json.loads((state/'preparation-timing.json').read_text())['rebuiltBodies']==0
            if iteration==1:
                timing=json.loads((state/'preparation-timing.json').read_text())
                assert timing['cachedFiles']==2,timing
            # Verify the frozen executable emitted the corrected functions,
            # including the FindStruct flag, rather than a stale PYZ/cache.
            import rl_upk_editor as editor
            import live_appearance as look
            import live_lobby
            from script_validation import core_operators
            core_pkg=editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Core.plain')
            baseline=look.prepare_package(editor.parse_decrypted_package(ROOT/'build/lobby-research/verified/TAGame.upk'),editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Engine.plain'),core_pkg)
            ops=core_operators(core_pkg)
            expected=live_lobby.changes(baseline,ops,look.wire(root))
            expected.update(look.runtime_changes(baseline,ops,look.wire(root)))
            plain=root/'prepared.plain'
            editor.unpack_package(str(cooked/SOURCE.name),str(plain),editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt')))
            packaged=editor.parse_decrypted_package(plain)
            for index,raw in expected.items():assert packaged.object_data(packaged.exports[index-1])==raw,baseline.resolve_object_path(index)
            run(restore)
            assert avatar.digest(cooked/SOURCE.name)==before
            assert avatar.digest(cooked/'MENU_Main_p.upk')==menu_before
            assert avatar.digest(cooked/body_name)==body_before
            assert not (state/'session.json').exists()
        print('PASS frozen helper: active lobby appearance, corrected serialized functions, cached relaunch, changed-angle invalidation and exact SHA-256 recovery',flush=True)
    finally:
        if (state/'session.json').exists(): run(restore)
        for pid in watchers:
            try:os.kill(pid,signal.SIGTERM)
            except (ProcessLookupError,OSError):pass
assert avatar.digest(SOURCE)==before
print('PASS installed Rocket League package remained unchanged',flush=True)
