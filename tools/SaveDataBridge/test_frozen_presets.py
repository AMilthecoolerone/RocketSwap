"""Verify preset persistence through the packaged launch/exit operations."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import spawn_item as s
from test_session_recovery import fixture, instance


def main(helper):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory); state = root / 'RocketSwapRS'; state.mkdir()
        save = root / 'profile.save'; fake, real = 123456, 987654
        fixture(save, fake, real, {'PresetCount': 2, 'GameVolume': 77},
                [{'PresetName': 'New in-game design', 'Products': [4284, 63],
                  'OnlineProducts128': [instance(fake), instance(real)]}])
        (state / 'spawned-local-products.json').write_text(json.dumps([
            s.local_product_document(4284, 0, fake, 1234)]))
        original = s.parse_savedata(save)
        os.utime(save, ns=(200_000_000_000, 200_000_000_000))
        env = {**os.environ, 'LOCALAPPDATA': directory}
        for _ in range(3):
            for operation in ('--restore-session', '--prepare-session'):
                run = subprocess.run([str(Path(helper).resolve()), operation, '--save', str(save)],
                                     env=env, capture_output=True, text=True, timeout=120,
                                     creationflags=subprocess.CREATE_NO_WINDOW)
                result = json.loads(run.stdout)
                assert run.returncode == 0 and result['success'], result
            after = s.parse_savedata(save)
            assert after['properties'] == original['properties']
            assert after['objects'][3:5] == original['objects'][3:5]
            assert save.stat().st_mtime_ns == 200_000_000_000
        print('PASS packaged helper: both car designs and local items survive three exit/relaunch cycles; save order unchanged.')


if __name__ == '__main__': main(sys.argv[1])
