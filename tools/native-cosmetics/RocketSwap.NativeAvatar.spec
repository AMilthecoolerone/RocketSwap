# -*- mode: python ; coding: utf-8 -*-
from pathlib import Path
cosmetics_dir = Path(SPECPATH).resolve()
tools_dir = cosmetics_dir.parent

a = Analysis(
    [str(cosmetics_dir / 'native_avatar.py')],
    pathex=[str(tools_dir / name) for name in ('CarColorsRuntime', 'live-preset-ui', 'menu-ticker-runtime', 'custom-texture-runtime/Backend')],
    binaries=[],
    datas=[(str(cosmetics_dir / name), '.') for name in ('NativeAvatar.abc', 'NativeUnderGlowStock.abc', 'DeveloperTitle.abc', 'InstantSuite.abc', 'WheelCamberBodies.json', 'WheelCamberBodiesLegacy.json', 'MatchMapStockArenas.json')],
    hiddenimports=['match_map', 'map_merge', 'aerial_trainer'],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=['tkinter', 'numpy'],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name='RocketSwap.NativeAvatar',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    console=True,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=True,
    upx_exclude=[],
    name='RocketSwap.NativeAvatar',
)
