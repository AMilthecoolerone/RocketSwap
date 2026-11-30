"""Install the staged two-file editor test with verified automatic recovery."""
from pathlib import Path
import json
import os
import subprocess
import sys
import time
import uuid
import native_avatar as avatar
import probe_underglow_tab as tab
from underglow_package import GARAGE_HASH

ROOT=Path(__file__).resolve().parents[2]
MODE='renderer' if '--renderer' in sys.argv else 'editor'
STATE=ROOT/('diagnostics/native-cosmetics/live-underglow-'+MODE+'-session')
avatar.STOCK.update({'TAGame.upk':tab.STOCK_HASH,'GFx_GarageMenu_SF.upk':GARAGE_HASH})


def main():
    if len(sys.argv)>1 and sys.argv[1]=='--watch-editor':
        avatar.watch(STATE,int(sys.argv[2]),Path(sys.argv[3]),sys.argv[4]);return
    avatar.closed()
    if (STATE/'session.json').exists():avatar.restore_coordinated(STATE)
    output=ROOT/('diagnostics/native-cosmetics/underglow-'+MODE+'-probe')
    report=json.loads((output/'verification.json').read_text())
    records={}
    for name,record in report['files'].items():
        if avatar.STOCK.get(name)!=record['original']:raise ValueError('Unrecognized probe source')
        live=tab.SOURCE.parent/name;candidate=output/name
        if avatar.digest(live)!=record['original']:raise ValueError('Restore the original game files first')
        if avatar.digest(candidate)!=record['applied']:raise ValueError('Staged editor package changed')
        avatar.atomic(STATE/'backups'/(record['original']+'.upk'),live.read_bytes())
        records[name]=dict(original=record['original'],before=record['original'],applied=record['applied'])
    token=uuid.uuid4().hex;ready=STATE/('ready-'+token)
    watch_args=[sys.executable,str(Path(__file__).resolve()),'--watch-editor',str(os.getpid()),str(ready),token]
    if MODE=='renderer':watch_args.append('--renderer')
    watcher=subprocess.Popen(watch_args,creationflags=0x08000000,
        stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for _ in range(200):
        if ready.exists():break
        if watcher.poll() is not None:raise RuntimeError('Editor recovery watcher did not start')
        time.sleep(.05)
    else:
        watcher.terminate();raise RuntimeError('Editor recovery watcher did not become ready')
    avatar.atomic(STATE/'session.json',json.dumps(dict(cooked=str(tab.SOURCE.parent),token=token,
        watcher=watcher.pid,files=records)).encode())
    try:
        for name,record in records.items():
            avatar.closed();live=tab.SOURCE.parent/name
            if avatar.digest(live)!=record['original']:raise ValueError('A source changed during preparation')
            avatar.atomic(live,(output/name).read_bytes())
            if avatar.digest(live)!=record['applied']:raise ValueError('Installed editor package failed verification')
    except Exception:
        avatar.restore_coordinated(STATE);raise
    print('READY: launch the game and inspect the native blue/orange team editor.',flush=True)
    deadline=time.monotonic()+180;started=False
    while time.monotonic()<deadline:
        if avatar.running():started=True;break
        time.sleep(1)
    if started:
        print('Game running; awaiting editor inspection and game exit.',flush=True)
        while avatar.running():time.sleep(2)
        time.sleep(2)
    avatar.restore_coordinated(STATE)
    for name,record in records.items():
        if avatar.digest(tab.SOURCE.parent/name)!=record['original']:raise ValueError('Original restoration failed')
    (STATE/'verification.json').write_text(json.dumps(dict(gameStarted=started,
        restoredOriginalFiles={n:r['original'] for n,r in records.items()}),indent=2))
    print('PASS: both original game files restored.',flush=True)


if __name__=='__main__':main()
