# -*- mode: python ; coding: utf-8 -*-

from pathlib import Path

# PyInstaller evaluates relative search paths from the spec directory.  The
# previous workspace-relative value therefore pointed into pyi-spec/tools/...
# and silently omitted nixwrap from the one-file executable.
bridge_dir = Path(SPECPATH).resolve().parent

a = Analysis(
    [str(bridge_dir / 'spawn_item.py')],
    pathex=[str(bridge_dir), str(bridge_dir / 'vendor' / 'nixwrap' / 'src')],
    binaries=[],
    datas=[],
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name='RocketSwap.SaveDataBridge',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    runtime_tmpdir=None,
    console=True,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
