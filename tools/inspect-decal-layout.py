import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent / 'custom-texture-runtime/Backend'))
import rocketswap_custom_texture_injector as r
root = Path(r'C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole')
for name in sys.argv[1:]:
    _, p, *_ = r.resolve_with_optional_keys(root/name, Path('build/decal-research'), Path('assets/tools/custom-textures/keys.txt'))
    print(name)
    for e in p.exports:
        cls = p.export_class_name(e)
        n = p.resolve_name(e.object_name)
        if cls == 'Texture2D':
            try:
                t = r.parse_texture(p, n)
                print(n,t.format_name,t.tfc_name,[(m.width,m.height,m.flags,m.element_count,m.disk_size,m.offset64) for m in t.mips])
            except Exception as ex: print(n, str(ex))
        if cls in ('MaterialInstanceConstant','Material'):
            props,_ = r.property_map(p,e)
            print(cls,n,[(v.name,str(v.value)[:350]) for v in props.values() if 'Parameter' in v.name or 'Parent' in v.name])
