"""Exercise the managed helper on disposable copies of installed game data.
Checks serialized bytes/texture pixels, not live game rendering.
"""
import ctypes
import hashlib
import json
import msvcrt
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image
sys.path.insert(0, str(Path(__file__).parent / 'custom-texture-runtime/Backend'))
import rocketswap_custom_texture_injector as r

ROOT = Path(__file__).resolve().parent.parent
GAME = Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole')
STAGE = ROOT/'build/decal-research/roundtrip'
COOKED = STAGE/'cooked'
COOKED.mkdir(parents=True, exist_ok=True)
KEYS = ROOT/'assets/tools/custom-textures/keys.txt'
HELPER = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT/'tools/RocketSwapTextureBridge/bin/Release/net10.0-windows/win-x64/RocketSwap.Textures.exe'
PACKAGE = 'skin_grain_mono_A_SF.upk'
ART = 'Fennec_Mono_a_Body_Paintable_Mat_BaseColor'

def load(file, suffix):
    return r.resolve_with_optional_keys(file, STAGE/suffix, KEYS)[1]

original_bytes = (GAME/PACKAGE).read_bytes()
before = load(GAME/PACKAGE, 'original')
texture = r.parse_texture(before, ART)
cache = COOKED/(texture.tfc_name+'.tfc')
with cache.open('w+b') as out:
    # A sparse replica preserves real offsets without copying multi-GB caches.
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.DeviceIoControl.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32,
        ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p]
    returned = ctypes.c_uint32()
    if not kernel.DeviceIoControl(msvcrt.get_osfhandle(out.fileno()), 0x900C4, None, 0, None, 0, ctypes.byref(returned), None):
        raise ctypes.WinError(ctypes.get_last_error())
    out.truncate((GAME/cache.name).stat().st_size)
    with (GAME/cache.name).open('rb') as src:
        for mip in texture.mips:
            if mip.offset64 is None:
                continue
            src.seek(mip.offset64)
            out.seek(mip.offset64)
            out.write(src.read(mip.disk_size))
baseline_length = cache.stat().st_size
source = STAGE/'source.png'
# High-entropy primary mip forces append + package-pointer updates.
image = Image.frombytes('RGBA', (2048, 2048), os.urandom(2048*2048*4))
image.putpixel((0,0), (190,90,30,0))
image.putpixel((1,0), (10,50,200,128))
image.save(source)
source_hash = hashlib.sha256(source.read_bytes()).hexdigest()
job = dict(action='apply', bodyId=4284, skinId=8913, carBody='Fennec',
    decalFields={'skin':str(source)}, cookedDir=str(COOKED), backupDir=str(STAGE/'backup'))

def run(config):
    path=STAGE/'job.json';path.write_text(json.dumps(config),encoding='utf-8')
    result=subprocess.run([str(HELPER),'--config',str(path)],capture_output=True,text=True)
    print(result.stdout.strip())
    assert result.returncode == 0, result.stdout + result.stderr
    assert json.loads(result.stdout)['success']

def raw_mip(package, mip):
    if mip.offset64 is not None:
        with cache.open('rb') as f:
            f.seek(mip.offset64)
            return r.decompress_rl_chunk_payload(f.read(mip.disk_size))
    return package.object_data(r.find_export(package, ART))[mip.data_offset:mip.data_offset+mip.disk_size]

shutil.copyfile(GAME/PACKAGE,COOKED/PACKAGE)
run(job)
after=load(COOKED/PACKAGE,'patched')
updated=r.parse_texture(after,ART)
assert len(updated.mips)==12
assert updated.mips[0].offset64 >= baseline_length, 'Append path not exercised'
assert raw_mip(after,updated.mips[0])[:8] == bytes([30,90,190,0,200,50,10,128]), 'Primary RGB/alpha changed'
for old,new in zip(before.exports,after.exports):
    assert old.serial_offset == new.serial_offset and old.serial_size == new.serial_size
    if before.resolve_name(old.object_name) != ART:
        assert before.object_data(old) == after.object_data(new), 'Unrelated export changed'
for old,new in zip(texture.mips,updated.mips):
    assert (old.width,old.height,old.element_count)==(new.width,new.height,new.element_count)
    if old.data_offset is not None:
        assert raw_mip(before,old)!=raw_mip(after,new), 'Inline mip left stock'
assert hashlib.sha256(source.read_bytes()).hexdigest()==source_hash
run(dict(action='restore',cookedDir=str(COOKED),backupDir=job['backupDir']))
assert (COOKED/PACKAGE).read_bytes()==original_bytes,'Package restore not exact'
assert cache.stat().st_size==baseline_length,'Appended mip recovery not exact'
with cache.open('rb') as copy, (GAME/cache.name).open('rb') as live:
    for mip in texture.mips:
        if mip.offset64 is not None:
            copy.seek(mip.offset64);live.seek(mip.offset64)
            assert copy.read(mip.disk_size)==live.read(mip.disk_size)
print('PASS: append path, all 12 mip levels, exact primary RGB/alpha, fixed export offsets/sizes, unrelated exports, original upload, exact package/cache restore.')
job['decalFields'] = {'diffuse': str(source), 'skin': str(source)}
job['fullColorCarrier'] = True
run(job)
carrier = load(COOKED/PACKAGE, 'carrier')
carrier_texture = r.parse_texture(carrier, ART)
assert raw_mip(carrier, carrier_texture.mips[0])[:8] == bytes([30,90,190,255,200,50,10,255]), 'Body artwork reused its paint-mask alpha'
run(dict(action='restore',cookedDir=str(COOKED),backupDir=job['backupDir']))
assert (COOKED/PACKAGE).read_bytes() == original_bytes
print('PASS: body-only artwork keeps RGB, uses opaque carrier alpha, excludes the body mask, and restores exactly.')
