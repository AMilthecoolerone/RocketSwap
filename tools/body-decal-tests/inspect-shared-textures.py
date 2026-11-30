"""Read stock and named decal references without editing installed files."""
from pathlib import Path
import json
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/custom-texture-runtime/Backend'))
import rocketswap_custom_texture_injector as r

GAME = Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole')
BACKUP = Path(r'C:\Users\1\AppData\Local\RocketSwapRS\CustomTextures\Backups\Custom Decals\_Active')
WORK = ROOT / 'build/shared-texture-inspection'
KEYS = ROOT / 'assets/tools/custom-textures/keys.txt'
WORK.mkdir(parents=True, exist_ok=True)
rows = []
for name in ['body_grain_SF.upk','skin_grain_lightning_SF.upk','skin_grain_mono_A_SF.upk','Skin_bartees_SF.upk']:
    original = BACKUP / (name+'.full-package')
    source = original if name == 'body_grain_SF.upk' and original.is_file() else GAME/name
    _, package, *_ = r.resolve_with_optional_keys(source, WORK/name, KEYS)
    textures = []
    for export in package.exports:
        if 'Texture2D' not in package.resolve_object_path(export.class_index):
            continue
        texture_name = package.resolve_name(export.object_name)
        try:
            texture = r.parse_texture(package, texture_name)
            textures.append(dict(name=texture_name,cache=texture.tfc_name,
                mips=[dict(offset=m.offset64,size=m.disk_size) for m in texture.mips if m.offset64 is not None]))
        except ValueError:
            pass
    imports = [package.resolve_object_path(-i-1) for i in range(len(package.imports))]
    rows.append(dict(package=name,textures=textures,bodyImports=[i for i in imports if 'grain' in i.lower()]))
(WORK/'references.json').write_text(json.dumps(rows,indent=2),encoding='utf-8')
body = next(row for row in rows if row['package']=='body_grain_SF.upk')
for row in rows[1:]:
    for texture in row['textures']:
        for stock in body['textures']:
            if stock['cache']==texture['cache'] and any(m['offset']==n['offset'] for m in stock['mips'] for n in texture['mips']):
                print(row['package'],texture['name'],'shares cached mips with',stock['name'])
    print(row['package'],'body imports:',row['bodyImports'])
