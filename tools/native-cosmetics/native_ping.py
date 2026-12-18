"""Change only the local controller's outgoing ping argument.

Uses the existing server RPC, encryption and official game connection. ExactPing,
local network measurements, the RPC body and its metadata remain untouched.
"""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import uuid
import native_avatar as avatar
import rl_upk_editor as editor
from prepared_cache import PreparedCache

STOCK = {'Engine.upk': '0c11d52c1ebb973c2a352fbeb6e8eb1b677316c1065c77312ea2e80523ddfe21'}
SUPPORTED_STOCK = frozenset({
    STOCK['Engine.upk'],
    '6430c58670a9b0b14d9778fc3c5d631dd5fe85cf5957ff031a64b0f2d237f107',
    '3c588cf7a743d05cff65ec8467749ddb2f7c3bd85e4f9b480a32c0915ee47ef2',
    'f94d5925f916bd31f5e9a01a35babda8c8b6d2e2bb5c9055e99655587ec6fc94',
})
SCRIPT = bytes.fromhex(
    '07cc00ce01180700002a165e19000118070000130000000000001cb35e00002b7532000016'
    '07cc00b1af5e1900016f0400000900b92e00000001b92e000001b273000016383f2c0416'
    '0f01b27300005e1900016f0400000900b92e00000001b92e00001c92320000'
    '3844ab383f1de80300005e1900011807000009005f5e000000015f5e00001616040b4c')


def settings(config):
    if config.get('preferencesVersion') != 1 or not config.get('enabled', False):
        return None
    low, high = config.get('minimum'), config.get('maximum')
    if type(low) is not int or type(high) is not int or not 0 <= low <= high <= 999:
        raise ValueError('Enter a ping or range between 0 and 999 ms.')
    return low, high


def patch_function(package, low, high):
    if not 0 <= low <= high <= 999:
        raise ValueError('Invalid ping range')
    paths = {package.resolve_object_path(i): i for i in range(1, len(package.exports)+1)}
    index = paths['PlayerController.UpdatePing']
    raw = package.object_data(package.exports[index-1])
    memory, size = struct.unpack_from('<II', raw, 40)
    if (memory, size) != (207, len(SCRIPT)) or raw[48:48+size] != SCRIPT:
        raise ValueError('This game build has an unsupported ping-report function. No file was installed.')
    # Existing expression: int(1000 * PlayerReplicationInfo.ExactPing).
    # Three serialized object operands expand from 4 to 8 bytes in the VM.
    start = SCRIPT.index(bytes.fromhex('1c92320000')) + 5
    argument = b'\x1d' + struct.pack('<i', low)
    if high != low:
        # Core.Object.Add_IntInt native(146), Core.Object.Rand native(167),
        # verified against the current Core package. Rand's upper bound excludes Max.
        argument = b'\x92' + argument + b'\xa7\x1d' + struct.pack('<i', high-low+1) + b'\x16\x16'
    changed = bytearray(SCRIPT[:start] + argument + SCRIPT[-4:])
    delta = len(argument) - ((len(SCRIPT)-4-start) + 12)
    # Both stock guards jump to the final return; adjust VM offsets, not disk offsets.
    for offset in (1, 38):
        if struct.unpack_from('<H', SCRIPT, offset)[0] != 204:
            raise ValueError('Unexpected ping-report branch')
        struct.pack_into('<H', changed, offset, 204+delta)
    result = bytearray(raw[:48] + changed + raw[48+size:])
    struct.pack_into('<II', result, 40, memory+delta, len(changed))
    return index, bytes(result)


def build(source, target, keys, low, high, work):
    provider = editor.DecryptionProvider(str(keys))
    plain = work/'engine.plain'
    editor.unpack_package(str(source), str(plain), provider)
    package = editor.parse_decrypted_package(plain)
    index, function = patch_function(package, low, high)
    data = bytearray(package.file_bytes)
    item = package.exports[index-1]; item.serial_offset = len(data); item.serial_size = len(function)
    data += function
    table = b''.join(editor.serialize_export_entry(x, package.summary) for x in package.exports)
    if len(table) != package.summary.depends_offset-package.summary.export_offset:
        raise ValueError('Ping package loader layout changed')
    data[package.summary.export_offset:package.summary.depends_offset] = table
    avatar.write_package(source, target, data, provider)
    checked = work/'engine.checked'
    editor.unpack_package(str(target), str(checked), provider)
    if checked.read_bytes() != bytes(data):
        raise ValueError('Ping package roundtrip failed')


def prepare(args):
    avatar.STOCK.update(STOCK); avatar.closed()
    state = args.state
    if (state/'session.json').exists(): avatar.restore_coordinated(state)
    config = json.loads(args.config.read_text(encoding='utf-8')) if args.config.exists() else {}
    requested = settings(config)
    if requested is None: return 'Ping spoof is off.'
    low, high = requested
    cooked = args.game/'TAGame/CookedPCConsole'; source = cooked/'Engine.upk'; expected = avatar.digest(source)
    if expected not in SUPPORTED_STOCK:
        raise ValueError('Update RocketSwap for this game build before enabling ping spoof.')
    state.mkdir(parents=True, exist_ok=True)
    backup = state/'backups'/(expected+'.upk')
    if not backup.exists(): avatar.atomic(backup, source.read_bytes())
    if avatar.digest(backup) != expected: raise ValueError('Ping recovery backup failed verification')
    with tempfile.TemporaryDirectory(prefix='prepare-', dir=state) as folder:
        work = Path(folder); target = work/source.name
        cache = PreparedCache(state/'prepared-cache', dict(source=expected, low=low, high=high, keys=avatar.digest(args.keys)))
        if not cache.load(work, STOCK):
            build(source, target, args.keys, low, high, work); cache.save(work, STOCK)
        records = dict(cooked=str(cooked.resolve()), token=uuid.uuid4().hex,
            settings=dict(minimum=low, maximum=high), files={
            source.name:dict(before=expected, original=expected, applied=avatar.digest(target))})
        ready = state/('ready-'+uuid.uuid4().hex)
        command = [sys.executable] if getattr(sys, 'frozen', False) else [sys.executable, str(Path(avatar.__file__).resolve())]
        command += ['--ping', '--watch', '--state', str(state), '--parent', str(args.parent), '--ready', str(ready), '--token', records['token']]
        process = subprocess.Popen(command, creationflags=0x08000000, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists(): break
            if process.poll() is not None: raise ValueError('Ping recovery could not start')
            time.sleep(.05)
        else:
            process.terminate(); raise ValueError('Ping recovery did not become ready')
        records['watcher'] = process.pid
        avatar.atomic(state/'session.json', json.dumps(records).encode())
        try:
            avatar.closed()
            if avatar.digest(source) != expected: raise ValueError('Game files changed during ping preparation')
            avatar.atomic(source, target.read_bytes())
            if avatar.digest(source) != records['files'][source.name]['applied']: raise ValueError('Installed ping file failed verification')
        except Exception:
            avatar.restore_coordinated(state); raise
    return 'Ping report setting prepared for this launch.'
