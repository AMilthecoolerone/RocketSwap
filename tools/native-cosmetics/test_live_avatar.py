"""Opt-in manual visual test with automatic verified recovery after game exit."""
from pathlib import Path
import json
import os
import subprocess
import time
import sys
from probe_underglow_tab import SOURCE
import native_avatar as avatar

ROOT = Path(__file__).resolve().parents[2]
state = ROOT / 'diagnostics/native-cosmetics/live-avatar-session'
state.mkdir(parents=True, exist_ok=True)
config = state / 'test-image.json'
if '--profile' in sys.argv:
    selected=json.loads((Path.home()/'AppData/Local/RocketSwapRS/Profiles/native-avatar.json').read_text())
    selected['enabled']=True  # Enable only this isolated test; preserve the user's setting.
    config.write_text(json.dumps(selected))
else:
    config.write_text(json.dumps({'enabled': True, 'image': str(
        ROOT/'assets/catalog-icons/antennas/(Beta Reward) Gold Nugget.png')}))
runtime = 'build/release/bin/assets' if '--release' in sys.argv else 'assets'
helper = ROOT/runtime/'tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe'
game = SOURCE.parent.parent.parent
before = {name: avatar.digest(game/'TAGame/CookedPCConsole'/name) for name in avatar.STOCK}
command = [str(helper), '--game', str(game), '--state', str(state), '--config', str(config),
           '--keys', str(ROOT/'assets/tools/custom-textures/keys.txt'), '--parent', str(os.getpid())]
subprocess.run(command, check=True, timeout=180)
print('READY: launch Rocket League to inspect the selected local avatar.', flush=True)
started = False
deadline = time.monotonic()+150
while time.monotonic() < deadline:
    if avatar.running():
        started = True
        break
    time.sleep(1)
if started:
    print('Game running; waiting for the visual check and normal game exit.', flush=True)
    while avatar.running():
        time.sleep(2)
    time.sleep(2)
avatar.restore_coordinated(state)
after = {name: avatar.digest(game/'TAGame/CookedPCConsole'/name) for name in avatar.STOCK}
if after != before:
    raise RuntimeError('Live-test recovery did not match the starting files')
(state/'verification.json').write_text(json.dumps({
    'gameStarted': started, 'restoredOriginalHashes': after,
    'visualResult': 'recorded separately by the operator'}, indent=2))
print('PASS: installed packages restored to their exact pre-test hashes.', flush=True)
