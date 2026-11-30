from pathlib import Path
a = Analysis(['menu_customization.py'], pathex=[str(Path(SPECPATH).parent / 'CarColorsRuntime')],
    binaries=[], datas=[], hiddenimports=[], hookspath=[], runtime_hooks=[],
    excludes=['tkinter'], noarchive=False, optimize=0)
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, [], exclude_binaries=True, name='rocketswap_menu_customization',
    debug=False, strip=False, upx=True, console=True)
coll = COLLECT(exe, a.binaries, a.datas, strip=False, upx=True, name='rocketswap_menu_customization')
