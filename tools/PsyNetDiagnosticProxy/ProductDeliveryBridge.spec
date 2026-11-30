# -*- mode: python ; coding: utf-8 -*-
from pathlib import Path

root = Path(SPECPATH)
project = root.parent.parent

a = Analysis(
    ['product_bridge.py'],
    pathex=[str(root)],
    binaries=[(str(root / 'PsyNetDiagnosticProxy.exe'), '.')],
    datas=[],
    hiddenimports=[],
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz, a.scripts, a.binaries, a.datas, [],
    name='RocketSwap.ProductDeliveryBridge',
    console=False,
    upx=True,
)
