"""Manual visual probe; restore the one installed package after game exit."""
from pathlib import Path
import json
import os
import subprocess
import sys
import time
import uuid
import native_avatar as avatar
import probe_underglow as probe

ROOT = Path(__file__).resolve().parents[2]
avatar.closed()
probe.build()
source = probe.SOURCE
before = avatar.digest(source)
if before != avatar.STOCK['Startup.upk']:
    raise RuntimeError('The game package is not the supported original')
state = ROOT/'diagnostics/native-cosmetics/live-underglow-session'
state.mkdir(parents=True, exist_ok=True)
if (state/'session.json').exists():
    avatar.restore_coordinated(state)
backup = state/'backups'/(before+'.upk')
avatar.atomic(backup, source.read_bytes())
candidate = ROOT/'diagnostics/native-cosmetics/underglow-probe/Startup.upk'
token = uuid.uuid4().hex
ready = state/('ready-'+token)
watcher = subprocess.Popen([sys.executable, str(Path(avatar.__file__).resolve()),
    '--watch', '--state', str(state), '--ready', str(ready), '--token', token,
    '--parent', str(os.getpid())], creationflags=0x08000000,
    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for _ in range(200):
    if ready.exists(): break
    if watcher.poll() is not None: raise RuntimeError('Recovery watcher did not start')
    time.sleep(.05)
else:
    watcher.terminate()
    raise RuntimeError('Recovery watcher did not become ready')
journal = {'cooked': str(source.parent), 'token': token, 'watcher': watcher.pid,
           'files': {'Startup.upk': {'original': before, 'before': before,
                                    'applied': avatar.digest(candidate)}}}
avatar.atomic(state/'session.json', json.dumps(journal).encode())
try:
    avatar.closed()
    if avatar.digest(source) != before: raise RuntimeError('The source changed while preparing')
    avatar.atomic(source, candidate.read_bytes())
    if avatar.digest(source) != journal['files']['Startup.upk']['applied']:
        raise RuntimeError('The installed probe failed verification')
except Exception:
    avatar.restore_coordinated(state)
    raise
print('READY: launch the game and inspect the car for cyan ground lighting.', flush=True)
deadline = time.monotonic()+150
started = False
while time.monotonic() < deadline:
    if avatar.running():
        started = True
        break
    time.sleep(1)
if started:
    print('Game running; awaiting visual inspection and game exit.', flush=True)
    while avatar.running(): time.sleep(2)
    time.sleep(2)
avatar.restore_coordinated(state)
if avatar.digest(source) != before: raise RuntimeError('Restored package did not match original')
(state/'verification.json').write_text(json.dumps({
    'gameStarted': started, 'restoredOriginalHash': before,
    'visualResult': 'recorded separately by the operator'}, indent=2))
print('PASS: original Startup package restored.', flush=True)
