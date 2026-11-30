"""Exercise native underglow with the mandatory title layer on isolated files."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile

import native_avatar as avatar
from native_underglow import STOCK
from probe_underglow_tab import SOURCE

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT/'build/release/bin/assets'
HELPER = ASSETS/'tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe'
BRIDGE = ASSETS/'tools/swapper/RocketSwap.SwapperBridge.exe'
assert not avatar.running(), 'Close Rocket League before this isolated test'
original = {name: avatar.digest(SOURCE.parent/name) for name in STOCK}
assert original == STOCK, 'Restore the installed game packages first'

with tempfile.TemporaryDirectory(prefix='launch-order-', dir=ROOT/'diagnostics/native-cosmetics') as folder:
    folder = Path(folder)
    game = folder/'game'
    cooked = game/'TAGame/CookedPCConsole'
    cooked.mkdir(parents=True)
    for name in STOCK:
        shutil.copy2(SOURCE.parent/name, cooked/name)
    state = folder/'underglow'
    redirects = folder/'redirects'
    config = folder/'config.json'
    config.write_text('{"enabled":true}')

    def bridge(operation):
        run = subprocess.run([str(BRIDGE), operation, '--cooked', str(cooked),
                              '--data-root', str(redirects)], capture_output=True, text=True, timeout=120)
        assert run.returncode == 0, run.stdout+run.stderr

    def glow(restore=False, success=True):
        command = [str(HELPER), '--underglow', '--state', str(state)]
        if restore:
            command += ['--restore']
        else:
            command += ['--game', str(game), '--config', str(config),
                        '--keys', str(ASSETS/'tools/custom-textures/keys.txt'), '--parent', str(os.getpid())]
        run = subprocess.run(command, capture_output=True, text=True, timeout=120)
        result = json.loads(run.stdout)
        assert result['success'] == success, run.stdout+run.stderr
        return result

    try:
        bridge('prepare-local-titles')
        failure = glow(success=False)
        assert 'TAGame.upk' in failure['message']
        print('PASS reproduced previous failure: title preparation changes the underglow input', flush=True)
        bridge('restore-all')
        glow()
        prepared = {name: avatar.digest(cooked/name) for name in STOCK}
        verified = json.loads((ROOT/'diagnostics/native-cosmetics/underglow-editor-probe/verification.json').read_text())
        assert prepared == {name: record['applied'] for name, record in verified['files'].items()}
        bridge('prepare-local-titles')
        bridge('verify-local-titles')
        # Title preparation must retain every native underglow export and owner.
        import rl_upk_editor as editor
        provider = editor.DecryptionProvider(str(ASSETS/'tools/custom-textures/keys.txt'))
        for source, target in [(ROOT/'diagnostics/native-cosmetics/underglow-editor-probe/TAGame.upk', folder/'glow.upk'),
                               (cooked/'TAGame.upk', folder/'combined.upk')]:
            editor.unpack_package(str(source), str(target), provider)
        before = editor.parse_decrypted_package(folder/'glow.upk')
        after = editor.parse_decrypted_package(folder/'combined.upk')
        for index in verified['modifiedExports']:
            left, right = before.exports[index-1], after.exports[index-1]
            assert before.object_data(left) == after.object_data(right), f'Underglow export {index} changed'
            assert left.outer_index == right.outer_index, f'Underglow owner {index} changed'
        print('PASS corrected order: titles verify and every underglow export is preserved', flush=True)
        bridge('restore-all')
        assert {name: avatar.digest(cooked/name) for name in STOCK} == prepared
        glow(restore=True)
        assert {name: avatar.digest(cooked/name) for name in STOCK} == original
        print('PASS reverse restoration returns every original package hash', flush=True)
    finally:
        if (redirects/'state.json').exists():
            redirect_state = json.loads((redirects/'state.json').read_text())
            if redirect_state.get('Active', redirect_state.get('active', [])):
                bridge('restore-all')
        if (state/'session.json').exists():
            glow(restore=True)

assert {name: avatar.digest(SOURCE.parent/name) for name in STOCK} == original
print('PASS installed game files stayed unchanged', flush=True)
