"""Fail a release when Magic Rank's required images are missing or damaged."""
from pathlib import Path
import sys
from PIL import Image

assets = Path(sys.argv[1])
for index in range(23):
    path = assets / 'ranks' / f'{index:02}.png'
    with Image.open(path) as image:
        if image.format != 'PNG' or min(image.size) <= 0:
            raise ValueError(f'Invalid rank image: {path.name}')
        image.verify()
print('Scoreboard assets verified: all 23 rank images decode correctly.')
for folder,count in (('tiers',23),('divisions',8)):
    for index in range(count):
        filename=f'{index:02}.png' if folder=='tiers' else f'{index}.png'
        path=assets/'images/magic-rank'/folder/filename
        with Image.open(path) as image:
            if image.format!='PNG' or min(image.size)<=0:
                raise ValueError(f'Invalid Magic Rank image: {path}')
            image.verify()
if not (assets/'images/magic-rank/LICENSE.txt').is_file():
    raise ValueError('The Magic Rank upstream license is missing.')
print('Magic Rank assets verified: 23 tier emblems, 8 division textures and license.')
