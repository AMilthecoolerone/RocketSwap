"""Read arena palette values without changing the installed package."""
from pathlib import Path
import tempfile
import sys
import rocketswap_car_colors_patcher as patcher

with tempfile.TemporaryDirectory(prefix='RocketSwap-arena-inspect-') as temp:
    root = Path(__file__).resolve().parents[2]
    source = Path(sys.argv[1]) if len(sys.argv)>1 else Path('C:/Program Files/Epic Games/rocketleague/TAGame/CookedPCConsole/TAGame.upk')
    _, package, _, _, _ = patcher.editor.resolve_input_package(source, Path(temp), root / 'assets/tools/custom-textures')
    for index, target in enumerate(patcher.ARENA_TARGETS):
        palette, font = patcher.read_arena_colors(package, patcher.find_export(package, target))
        colorblind, colorblind_font = patcher.read_arena_colorblind_colors(package, patcher.find_export(package, target))
        lookup = patcher.read_arena_lookup(package, patcher.find_export(package, patcher.ARENA_LOOKUP_TARGETS[index]))
        _, default = patcher.read_arena_car_default(package, patcher.find_export(package, patcher.ARENA_CAR_COLOR_TARGETS[index]))
        print(target, 'palette=', palette, 'colorblind=', colorblind, 'lookup=', lookup, 'default=', default)
