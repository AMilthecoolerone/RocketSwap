"""Verify the shipped inventory prepare/cleanup cycle using only a temporary save."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import spawn_item as s
import session_recovery as recovery
from test_session_recovery import fixture


def main(helper, title_id="BackupPlan"):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
        save = root / 'fixture.save'; fixture(save, 123456, 987654)
        os.utime(save, ns=(200_000_000_000, 200_000_000_000))
        original_time = save.stat().st_mtime_ns
        original = s.parse_savedata(save)
        records = [s.local_product_document(4284, 3, 222222, 1234),
                   dict(s.local_product_document(3036, 0, 333333, 1234, title_id), RevealPending=True),
                   dict(s.local_product_document(23, 14, 444444, 1234), DeliveryPending=True)]
        registry = data / 'spawned-local-products.json'; registry.write_text(json.dumps(records))
        env = dict(os.environ, LOCALAPPDATA=directory, PYINSTALLER_RESET_ENVIRONMENT='1')
        def run(operation):
            result = subprocess.run([str(Path(helper).resolve()), operation, '--save', str(save)],
                env=env, capture_output=True, text=True, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)
            value = json.loads(result.stdout)
            return result.returncode, value
        if recovery.game_running():
            before = save.read_bytes()
            code, result = run('--prepare-session')
            if code == 0 or result.get('success') or save.read_bytes() != before:
                raise RuntimeError('Frozen preparation bypassed the running-game guard.')
            print('PASS: frozen running-game refusal; positive preparation smoke deferred until the game closes.')
            return
        code, result = run('--prepare-session')
        if code or result.get('prepared') != 2: raise RuntimeError(f'Frozen inventory preparation failed: {result}')
        if save.stat().st_mtime_ns != original_time: raise RuntimeError('Frozen preparation changed save selection order.')
        parsed = s.parse_savedata(save)
        products = {s.numeric_instance_id(parsed['objects'][index].get('InstanceID')): parsed['objects'][index]
                    for index in parsed['properties']['OnlineProducts']}
        if s.product_paint_id(parsed, products[222222]) != 3 or s.product_title_id(parsed, products[333333]) != title_id:
            raise RuntimeError('Frozen inventory paint/title attributes did not survive preparation.')
        if 444444 in products:
            raise RuntimeError('Frozen preparation pre-inserted a queued reward and suppressed its reveal.')
        product_save = next(o for o in parsed['objects'] if o.get('__type') == 'TAGame.ProductsSave_TA')
        if 333333 in {s.numeric_instance_id(v) for v in product_save['OnlineProductInstanceIDs128']}:
            raise RuntimeError('Frozen preparation suppressed a title first-launch reveal.')
        prepared = save.read_bytes()
        code, result = run('--prepare-session')
        if code or result.get('prepared') != 0 or save.read_bytes() != prepared:
            raise RuntimeError('Frozen repeated preparation duplicated items or changed the cache.')
        code, result = run('--restore-session')
        if code or result.get('removed') != 2: raise RuntimeError(f'Frozen inventory cleanup failed: {result}')
        if save.stat().st_mtime_ns != original_time: raise RuntimeError('Frozen cleanup changed save selection order.')
        clean = s.parse_savedata(save)
        if clean['properties']['OnlineProducts'] != original['properties']['OnlineProducts'] or clean['properties']['Credits'] != 12345:
            raise RuntimeError('Frozen cleanup changed original inventory or progress.')
        if json.loads(registry.read_text()) != records:
            raise RuntimeError('Frozen cleanup erased saved selections.')
        records[2]['DeliveryPending'] = False
        registry.write_text(json.dumps(records))
        code, result = run('--prepare-session')
        if code or result.get('prepared') != 3:
            raise RuntimeError('Frozen preparation did not cache an acknowledged offline reward.')
        code, result = run('--restore-session')
        if code or result.get('removed') != 3:
            raise RuntimeError('Frozen cleanup missed an acknowledged offline reward.')
        registered = subprocess.run([str(Path(helper).resolve()), '--product-id', '25', '--paint', '3', '--apply', '--register-only'],
            env=env, capture_output=True, text=True, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)
        if registered.returncode or not json.loads(registered.stdout).get('success'):
            raise RuntimeError('Frozen offline item registration failed: ' + registered.stdout)
        queued = json.loads(registry.read_text())[-1]
        if queued['ProductID'] != 25 or queued.get('DeliveryPending') is not True:
            raise RuntimeError('Frozen offline registration did not mark the reward pending.')
        code, result = run('--prepare-session')
        parsed = s.parse_savedata(save)
        active = {s.numeric_instance_id(parsed['objects'][i].get('InstanceID')) for i in parsed['properties']['OnlineProducts']}
        if code or int(queued['InstanceID'], 16) in active:
            raise RuntimeError('Frozen CLI offline item was pre-inserted before acknowledgement.')
        print('PASS: frozen inventory preparation, stable IDs, paints/titles, repeat launch, cleanup, offline CLI queue, pending reward exclusion and cache after ACK.')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "BackupPlan")
