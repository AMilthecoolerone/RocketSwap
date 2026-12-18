"""Build the real native garage-slot change, without installing it.

This stage adds the existing UnderGlowSlot to GetGarageLoadoutSlots. The
stock garage and product-filter data providers both consume that function.
It does not claim to implement the options view or renderer.
"""
from pathlib import Path
import hashlib
import json
import struct
import tempfile
import os

import native_avatar as avatar
import rl_upk_editor as editor

ROOT = Path(__file__).resolve().parents[2]
def game_source():
    requested=os.environ.get('ROCKETSWAP_GAME_ROOT')
    if requested:
        source=Path(requested)/'TAGame/CookedPCConsole/TAGame.upk'
        if not source.is_file():raise ValueError('The selected game package does not exist')
        return source.resolve()
    candidates=[]
    manifests=Path(r'C:\ProgramData\Epic\EpicGamesLauncher\Data\Manifests')
    for manifest in manifests.glob('*.item'):
        try:
            info=json.loads(manifest.read_text(encoding='utf-8-sig'))
            root=Path(info.get('InstallLocation',''))
            source=root/'TAGame/CookedPCConsole/TAGame.upk'
            if source.is_file():candidates.append(source)
        except (OSError,ValueError):continue
    if not candidates:
        legacy=Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole\TAGame.upk')
        if legacy.is_file():candidates.append(legacy)
    candidates=list(dict.fromkeys(path.resolve() for path in candidates))
    if len(candidates)!=1:raise ValueError('Expected one installed Rocket League package location')
    return candidates[0]


def __getattr__(name):
    # Development probes read SOURCE, but shipped helpers import this module
    # only for patch_function/SUPPORTED_HASHES. Resolving the game at import
    # time made Steam-only PCs fail Epic discovery before their selected game
    # folder was used, so discovery runs only when SOURCE is actually read.
    if name == 'SOURCE':
        return game_source()
    raise AttributeError(f'module {__name__!r} has no attribute {name!r}')


STOCK_HASH = 'ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972'
SUPPORTED_HASHES = {STOCK_HASH, '6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
                    '599bbd96ae751d7700484c287a94906b090ecd4c1e4c77493e5c9628cce34215',
                    'b233261704826de92b5b58332152e3ec986da1febbac712629681a9a7adea0a1',
                    'a2ddd009f8d6266ae39199375f8646466714d8bb9127187d90e306b52ec04eea'}


def patch_function(package):
    paths = {package.resolve_object_path(i): i for i in range(1, len(package.exports)+1)}
    index = paths['GameData_TA.GetGarageLoadoutSlots']
    item = package.exports[index-1]
    raw = package.object_data(item)
    memory_size, storage_size = struct.unpack_from('<II', raw, 40)
    code = raw[48:48+storage_size]
    local = paths['GameData_TA.GetGarageLoadoutSlots.LoadoutSlots']
    result = paths['GameData_TA.GetGarageLoadoutSlots.ReturnValue']
    # Use the game's own array-add statement, changing only its referenced
    # default property. No opcode map from another game version is assumed.
    reference = paths['GameData_TA.BodySlot']
    statement = b'\x57\x07\x2b'+struct.pack('<i', local)+b'\x0a\x00\x02'+struct.pack('<i', reference)+b'\x16'
    suffix = b'\x04\x2b'+struct.pack('<i', local)+b'\x04\x3a'+struct.pack('<i', result)+b'\x4c'
    slots = ('BodySlot', 'SkinSlot', 'PaintFinishSlot', 'WheelSlot', 'BoostSlot',
             'HatSlot', 'AntennaSlot', 'GoalExplosionSlot', 'SupersonicTrailSlot',
             'EngineAudioSlot', 'MusicStingersSlot')
    expected = b''.join(statement[:10]+struct.pack('<i', paths['GameData_TA.'+slot])+statement[14:]
                        for slot in slots)+suffix
    if code != expected:
        raise ValueError('Unsupported native garage slot function; source preserved')
    addition = statement[:10]+struct.pack('<i', paths['GameData_TA.UnderGlowSlot'])+statement[14:]
    if memory_size-storage_size != 4*(2*len(slots)+2):
        raise ValueError('Unexpected script pointer layout')
    # Match the editor's category order: body, decal, paint, underglow, wheels.
    after = code[:3*len(statement)]+addition+code[3*len(statement):]
    changed = bytearray(raw[:48]+after+raw[48+storage_size:])
    # Each of the two object operands expands from 4 to 8 bytes in memory.
    struct.pack_into('<II', changed, 40, memory_size+len(addition)+8, len(after))
    if changed[48+len(after):] != raw[48+storage_size:]:
        raise ValueError('Function metadata changed')
    return index, bytes(changed), len(slots)


def build():
    SOURCE = game_source()
    if avatar.digest(SOURCE) not in SUPPORTED_HASHES:
        raise ValueError('Unsupported TAGame package; source preserved')
    output = ROOT/'diagnostics/native-cosmetics/underglow-tab-probe'
    output.mkdir(parents=True, exist_ok=True)
    provider = editor.DecryptionProvider(str(ROOT/'assets/tools/custom-textures/keys.txt'))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder = Path(folder)
        plain = folder/'original.upk'
        editor.unpack_package(str(SOURCE), str(plain), provider)
        package = editor.parse_decrypted_package(plain)
        index, function, count = patch_function(package)
        data = bytearray(package.file_bytes)
        item = package.exports[index-1]
        item.serial_offset = len(data)
        item.serial_size = len(function)
        data += function
        table = b''.join(editor.serialize_export_entry(x, package.summary) for x in package.exports)
        if len(table) != package.summary.depends_offset-package.summary.export_offset:
            raise ValueError('Unexpected export table layout')
        data[package.summary.export_offset:package.summary.depends_offset] = table
        target = output/'TAGame.upk'
        avatar.write_package(SOURCE, target, data, provider)
        checked = folder/'checked.upk'
        editor.unpack_package(str(target), str(checked), provider)
        if checked.read_bytes() != bytes(data):
            raise ValueError('Native tab package failed its complete decrypted roundtrip')
        verify = editor.parse_decrypted_package(checked)
        if verify.object_data(verify.exports[index-1]) != function:
            raise ValueError('Native tab function failed verification')
        original = editor.parse_decrypted_package(plain)
        for i, entry in enumerate(verify.exports):
            if i != index-1 and verify.object_data(entry) != original.object_data(original.exports[i]):
                raise ValueError('An unrelated export changed')
        if avatar.digest(SOURCE) != STOCK_HASH:
            raise ValueError('Installed package changed while staging')
        report = dict(status='offline-category-probe', installed=False,
                      sourceSha256=STOCK_HASH, outputSha256=avatar.digest(target),
                      slotsBefore=count, slotsAfter=count+1,
                      modifiedFunction='GameData_TA.GetGarageLoadoutSlots',
                      unchangedOtherExports=len(verify.exports)-1,
                      unverified=['visible garage category', 'options panel', 'light renderer',
                                  'independent team colors', 'persistence'])
        (output/'verification.json').write_text(json.dumps(report, indent=2))
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    build()
