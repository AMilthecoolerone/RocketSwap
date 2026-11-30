"""Exercise the shipped EXE against an isolated copy of the game UI packages."""
from pathlib import Path
import json
import os
import shutil
import signal
import subprocess
import tempfile
import sys

import native_avatar as avatar

ROOT=Path(__file__).resolve().parents[2]
from probe_underglow_tab import SOURCE
UNDERGLOW='--underglow' in sys.argv
if UNDERGLOW:
    from native_underglow import STOCK
else: STOCK=avatar.STOCK
GAME=SOURCE.parent
helper=ROOT/'assets/tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe'
if avatar.running(): raise SystemExit('Close Rocket League before running this isolated recovery test')
sources={name:avatar.digest(GAME/name) for name in STOCK}
assert sources==STOCK,'Original game packages must be restored before this test'
with tempfile.TemporaryDirectory(prefix='frozen-',dir=ROOT/'diagnostics/native-cosmetics') as folder:
    folder=Path(folder);game=folder/'game';cooked=game/'TAGame/CookedPCConsole';cooked.mkdir(parents=True)
    for name in STOCK:shutil.copy2(GAME/name,cooked/name)
    state=folder/'state';config=folder/'avatar.json';result=folder/'result.json'
    config.write_text(json.dumps({'enabled':True,'image':str(ROOT/'assets/catalog-icons/antennas/(Beta Reward) Gold Nugget.png')}))
    watcher=None
    try:
        command=[str(helper),'--game',str(game),'--state',str(state),'--config',str(config),
                 '--keys',str(ROOT/'assets/tools/custom-textures/keys.txt'),'--parent',str(os.getpid()),'--result',str(result)]
        if UNDERGLOW:command+=['--underglow']
        run=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=180)
        assert run.returncode==0,run.stdout
        assert json.loads(result.read_text())['success']
        journal=json.loads((state/'session.json').read_text());watcher=journal['watcher']
        assert all(avatar.digest(cooked/name)!=sources[name] for name in STOCK)
        if UNDERGLOW and '--live-validated' in sys.argv:
            verified=json.loads((ROOT/'diagnostics/native-cosmetics/underglow-live-validation.json').read_text())
            assert {name:avatar.digest(cooked/name) for name in STOCK}==verified['packageSha256'], \
                'The shipped helper did not produce the packages validated in the game'
            print('PASS shipped helper: exact packages validated in Free Play and exhibition',flush=True)
        print('PASS shipped helper: isolated packages prepared',flush=True)
        restore=[str(helper),'--restore','--state',str(state),'--result',str(result)]
        if UNDERGLOW:restore+=['--underglow']
        run=subprocess.run(restore,
                           stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=60)
        assert run.returncode==0,run.stdout
        assert all(avatar.digest(cooked/name)==sources[name] for name in STOCK)
        assert not (state/'session.json').exists()
        print('PASS shipped helper: every package restored to its original SHA-256',flush=True)
    finally:
        if watcher:
            try:os.kill(watcher,signal.SIGTERM)
            except ProcessLookupError:pass
assert all(avatar.digest(GAME/name)==value for name,value in sources.items())
print('PASS installed game files were unchanged throughout the test',flush=True)
