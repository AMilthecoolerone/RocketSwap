from pathlib import Path
from PyInstaller.utils.hooks import collect_all

backend = Path(SPECPATH) / 'Backend'
datas, binaries, imports = collect_all('cryptography')
a = Analysis([str(backend / 'rocketswap_custom_texture_injector.py')],
    pathex=[str(backend)], binaries=binaries, datas=datas,
    hiddenimports=imports + ['PIL.DdsImagePlugin'], noarchive=False)
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, [], exclude_binaries=True,
    name='rocketswap_custom_texture_injector', console=True, upx=False)
coll = COLLECT(exe, a.binaries, a.datas, name='rocketswap_custom_texture_injector', upx=False)
