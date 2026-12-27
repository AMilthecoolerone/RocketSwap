"""Install the verified local inbox with the standard session recovery owner."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import uuid
import native_avatar as avatar

STOCK={'ProjectX.upk':'860325bd64cbbfd9094c21518f19ff20058a6d06544cb58f9b91353d0f88094d'}


def prepare(args):
    avatar.STOCK.update(STOCK);avatar.closed();state=args.state
    # Pin any later game lookup to the user's selected folder (Steam or Epic)
    # before importing package builders; recovery uses the journal's folder.
    os.environ['ROCKETSWAP_GAME_ROOT']=str(args.game)
    if (state/'session.json').exists():avatar.restore_coordinated(state)
    state.mkdir(parents=True,exist_ok=True)
    capability=uuid.uuid4().hex
    import inventory_package
    cooked=args.game/'TAGame/CookedPCConsole';source=cooked/'ProjectX.upk'
    expected = inventory_package.supported_stock_hash(source)
    backup=state/'backups'/(expected+'.upk')
    if not backup.exists():avatar.atomic(backup,source.read_bytes())
    if avatar.digest(backup)!=expected:raise ValueError('Inventory recovery backup failed verification')
    with tempfile.TemporaryDirectory(prefix='prepare-',dir=state) as folder:
        work=Path(folder);target=work/source.name
        developer=getattr(args,'developer_titles',False)
        shop_enabled=False
        try:
            appearance_cfg=state.parent/'Appearance'/'settings.json'
            if appearance_cfg.exists():
                raw_cfg=json.loads(appearance_cfg.read_text('utf-8'))
                accepted=bool(raw_cfg.get('fakeCreditsDisclaimerAccepted',False))
                shop_enabled=accepted and bool(raw_cfg.get('creditsEnabled',False) or raw_cfg.get('tournamentCreditsEnabled',False))
        except Exception:
            shop_enabled=False
        inventory_package.build(source,target,args.keys,capability,work,developer,shop_enabled=shop_enabled)
        records=dict(cooked=str(cooked.resolve()),token=uuid.uuid4().hex,capability=capability,developerBridge=2 if developer else 0,
            files={source.name:dict(before=expected,original=expected,applied=avatar.digest(target))})
        ready=state/('ready-'+uuid.uuid4().hex)
        command=[sys.executable] if getattr(sys,'frozen',False) else [sys.executable,str(Path(avatar.__file__).resolve())]
        command+=['--inventory','--watch','--state',str(state),'--parent',str(args.parent),'--ready',str(ready),'--token',records['token']]
        process=subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists():break
            if process.poll() is not None:raise ValueError('Inventory recovery could not start')
            time.sleep(.05)
        else:
            process.terminate();raise ValueError('Inventory recovery did not become ready')
        records['watcher']=process.pid;avatar.atomic(state/'session.json',json.dumps(records).encode())
        try:
            avatar.closed()
            if avatar.digest(source)!=expected:raise ValueError('Game files changed during inventory preparation')
            avatar.atomic(source,target.read_bytes())
            if avatar.digest(source)!=records['files'][source.name]['applied']:raise ValueError('Installed inventory package failed verification')
        except Exception:
            avatar.restore_coordinated(state);raise
    return 'Local inventory inbox prepared.'
