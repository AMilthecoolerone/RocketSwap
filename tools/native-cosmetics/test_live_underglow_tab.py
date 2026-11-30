"""Manually inspect the native category probe, then restore the original file."""
from pathlib import Path
import json
import os
import subprocess
import sys
import time
import uuid
import native_avatar as avatar
import probe_underglow_tab as probe

ROOT = Path(__file__).resolve().parents[2]
STATE = ROOT/'diagnostics/native-cosmetics/live-underglow-tab-session'
# This is a separate development transaction, not an avatar feature/package.
avatar.STOCK['TAGame.upk'] = probe.STOCK_HASH


def main():
    if len(sys.argv) > 1 and sys.argv[1] == '--watch-tab':
        avatar.watch(STATE, int(sys.argv[2]), Path(sys.argv[3]), sys.argv[4])
        return
    avatar.closed()
    if (STATE/'session.json').exists():
        avatar.restore_coordinated(STATE)
    output = ROOT/'diagnostics/native-cosmetics/underglow-tab-probe'
    report = json.loads((output/'verification.json').read_text())
    candidate = output/'TAGame.upk'
    if avatar.digest(candidate) != report['outputSha256']:
        raise RuntimeError('Staged category package changed')
    if avatar.digest(probe.SOURCE) != probe.STOCK_HASH:
        raise RuntimeError('Installed package is not the supported original')
    avatar.atomic(STATE/'backups'/(probe.STOCK_HASH+'.upk'), probe.SOURCE.read_bytes())
    token = uuid.uuid4().hex
    ready = STATE/('ready-'+token)
    watcher = subprocess.Popen([sys.executable, str(Path(__file__).resolve()),
        '--watch-tab', str(os.getpid()), str(ready), token], creationflags=0x08000000,
        stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(200):
        if ready.exists(): break
        if watcher.poll() is not None: raise RuntimeError('Recovery watcher did not start')
        time.sleep(.05)
    else:
        watcher.terminate()
        raise RuntimeError('Recovery watcher did not become ready')
    journal = dict(cooked=str(probe.SOURCE.parent), token=token, watcher=watcher.pid,
                   files={'TAGame.upk':dict(original=probe.STOCK_HASH, before=probe.STOCK_HASH,
                                          applied=report['outputSha256'])})
    avatar.atomic(STATE/'session.json', json.dumps(journal).encode())
    try:
        avatar.closed()
        if avatar.digest(probe.SOURCE) != probe.STOCK_HASH:
            raise RuntimeError('Installed package changed while preparing')
        avatar.atomic(probe.SOURCE, candidate.read_bytes())
        if avatar.digest(probe.SOURCE) != report['outputSha256']:
            raise RuntimeError('Installed category probe failed verification')
    except Exception:
        avatar.restore_coordinated(STATE)
        raise
    print('READY: launch the game and inspect the garage category row.', flush=True)
    started = False
    deadline = time.monotonic()+180
    while time.monotonic() < deadline:
        if avatar.running():
            started = True
            break
        time.sleep(1)
    if started:
        print('Game running; awaiting garage inspection and game exit.', flush=True)
        while avatar.running(): time.sleep(2)
        time.sleep(2)
    avatar.restore_coordinated(STATE)
    if avatar.digest(probe.SOURCE) != probe.STOCK_HASH:
        raise RuntimeError('Original package failed restoration verification')
    (STATE/'verification.json').write_text(json.dumps(dict(gameStarted=started,
        restoredOriginalHash=probe.STOCK_HASH, visualResult='recorded separately'), indent=2))
    print('PASS: original TAGame package restored.', flush=True)


if __name__ == '__main__':
    main()
