"""Build the preset bridge from stock UI movies, preserving package allocations."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path[:0]=[str(ROOT/'tools/menu-ticker-runtime'),str(Path(__file__).parent)]
import build_current_ticker
from hook_probe_startup import hook_movie

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--stock',type=Path,required=True)
    parser.add_argument('--movies',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    if hashlib.sha256(args.stock.read_bytes()).hexdigest()!=build_current_ticker.CURRENT_STOCK_HASH:
        raise ValueError('Unsupported game UI revision')
    args.output.mkdir(parents=True,exist_ok=True)
    abc=(Path(__file__).parent/'runtime/ReadOnlyProbe.abc').read_bytes()
    source=args.stock
    for index,name in enumerate(('CodeLibrary','EngagementIcon','UIShell'),1):
        original=(args.movies/f'1-GFxShell_SF-{name}.gfx').read_bytes()
        movie=hook_movie(build_current_ticker.patch(original),abc,production=True)
        gfx=args.output/f'{name}.gfx';gfx.write_bytes(movie)
        package=args.output/f'GFxShell.preset-{index}.upk'
        subprocess.run([sys.executable,str(ROOT/'tools/menu-ticker-runtime/build_inplace_menu_ticker_package.py'),
            '--input',str(source),'--gfx',str(gfx),'--object',name,'--output',str(package),
            '--work',str(args.output/'package-work')],check=True)
        source=package
    final=args.output/'GFxShell.preset.upk';final.write_bytes(source.read_bytes())
    print('Preset UI package verified: '+hashlib.sha256(final.read_bytes()).hexdigest())

if __name__=='__main__': main()
