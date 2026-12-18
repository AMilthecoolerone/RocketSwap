"""Rebuild assets/catalog/alphaconsole.tsv from alphaconsole.io.

AlphaConsole's browse page only renders its first 20 results as HTML; later
pages load over the site's live connection. The server does honour `sort=`
and `search=` in the address, and creator pages list their uploads, so this
script collects every item by combining:

  1. each sort order, then each creator's page (it lists all of their uploads),
  2. searches seeded from words in the item names found so far, to find more
     creators,
  3. `sort=random` until nothing new turns up,

and stops once it has found the total the site reports. Only the item types
RocketSwap can apply (decals, balls and boost meters) are written.

Usage:  python tools/alphaconsole-catalog/refresh_alphaconsole_catalog.py
        [--out assets/catalog/alphaconsole.tsv] [--delay 0.5]

AlphaConsole allowed RocketSwap to list and download its items (December
2026). Keep the delay so the site is not flooded.
"""
from __future__ import annotations

import argparse
import html
import re
import sys
import time
import urllib.parse
import urllib.request
from dataclasses import dataclass
from pathlib import Path

SITE = 'https://alphaconsole.io'
USER_AGENT = ('Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 '
              '(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36 RocketSwapCatalog/1')
SORTS = ('downloads', 'likes', 'newest', 'oldest', 'recently updated', 'trending')
# Site label -> catalog type. Other labels (wheels, toppers, models...) need
# AlphaConsole's own plugin and are left out.
KEPT_TYPES = {'DECAL': 'decal', 'BALL': 'ball', 'BOOSTMETER': 'boostmeter'}
UUID = r'[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}'
MAX_DESCRIPTION = 300
STOP_WORDS = {'the', 'and', 'for', 'with', 'from', 'ball', 'decal', 'boost', 'meter', 'v2', 'v3'}


@dataclass
class Item:
    id: str
    label: str
    name: str
    author: str
    description: str
    downloads: int
    likes: int
    version: int
    image_ext: str
    approved: bool


CARD_START = '<div class="col-12 col-md-6'


def parse_cards(page: str) -> list[Item]:
    items = []
    starts = [m.start() for m in re.finditer(re.escape(CARD_START), page)]
    for index, start in enumerate(starts):
        card = page[start:starts[index + 1] if index + 1 < len(starts) else len(page)]
        image = re.search(r'src="https://s3\.alphaconsole\.io/images/(' + UUID + r')/\1\.(jpg|jpeg|png)\?v=(\d+)"', card)
        label = re.search(r'item-label item-label-[a-z]+"><a>.*?&nbsp;([A-Z_]+)</a>', card, re.S)
        title = re.search(r'fs-5[^"]*" href="/view/(' + UUID + r')">(.*?)</a>', card, re.S)
        author = re.search(r'Created By: <a[^>]*href="/user/' + UUID + r'">(.*?)</a>', card, re.S)
        if not (image and label and title):
            continue
        description = re.search(r'<p class="card-text[^"]*">(.*?)</p>', card, re.S)
        likes = re.search(r'fa-heart[^<]*</i>\s*<span[^>]*>(\d+)</span>', card)
        downloads = re.search(r'fa-download[^<]*</i>\s*<span[^>]*>(\d+)</span>', card)
        items.append(Item(
            id=title.group(1),
            label=label.group(1),
            name=clean(title.group(2)),
            author=clean(author.group(1)) if author else '',
            description=clean(description.group(1))[:MAX_DESCRIPTION] if description else '',
            downloads=int(downloads.group(1)) if downloads else 0,
            likes=int(likes.group(1)) if likes else 0,
            version=int(image.group(3)),
            image_ext=image.group(2),
            approved='Approved by AlphaConsole admin' in card))
    return items


def creators(page: str) -> set[str]:
    return set(re.findall(r'href="/user/(' + UUID + r')"', page))


def total(page: str) -> int:
    found = re.search(r'Found items - (\d+)', page)
    return int(found.group(1)) if found else 0


def clean(text: str) -> str:
    text = html.unescape(re.sub(r'<[^>]+>', '', text))
    return re.sub(r'\s+', ' ', text.replace('\t', ' ')).strip()


class Fetcher:
    def __init__(self, delay: float):
        self.delay = delay
        self.count = 0

    def get(self, path: str, **query) -> str:
        url = SITE + path + ('?' + urllib.parse.urlencode(query) if query else '')
        for attempt in range(4):
            try:
                time.sleep(self.delay)
                request = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
                with urllib.request.urlopen(request, timeout=30) as response:
                    self.count += 1
                    return response.read().decode('utf-8', 'replace')
            except OSError as error:
                if attempt == 3:
                    raise RuntimeError(f'{url}: {error}') from error
                time.sleep(2 + attempt * 3)
        return ''


def collect(fetch: Fetcher, log, quick: bool = False) -> tuple[dict[str, Item], int]:
    """Find creators, then read each creator's page, which lists all of their
    uploads. Sort orders, searches and random pages only serve to find more
    creators."""
    items: dict[str, Item] = {}
    known: set[str] = set()
    visited: set[str] = set()

    def take(page: str) -> None:
        for item in parse_cards(page):
            items[item.id] = item
        known.update(creators(page))

    def visit_creators() -> None:
        for creator in sorted(known - visited):
            visited.add(creator)
            take(fetch.get('/user/' + creator))

    first = fetch.get('/browse')
    expected = total(first)
    if expected <= 0:
        raise RuntimeError('The AlphaConsole browse page did not report an item count.')
    take(first)
    for sort in SORTS:
        take(fetch.get('/browse', sort=sort))
    visit_creators()
    log(f'sorts and their creators: {len(items)}/{expected}')

    # Searches seeded from words in the names found so far turn up more
    # creators; stop as soon as every item is accounted for.
    searched: set[str] = set()
    while len(items) < expected and not quick:
        words = {word.lower() for item in items.values()
                 for word in re.findall(r'[A-Za-z0-9]{3,}', item.name)} - STOP_WORDS - searched
        if not words:
            break
        for word in sorted(words):
            searched.add(word)
            take(fetch.get('/browse', search=word))
            if len(known - visited) >= 10:
                visit_creators()
                if len(items) >= expected:
                    break
        visit_creators()
        log(f'searches ({len(searched)}): {len(items)}/{expected}')

    misses = 0
    while len(items) < expected and misses < 30 and not quick:
        before = len(items)
        take(fetch.get('/browse', sort='random'))
        visit_creators()
        misses = 0 if len(items) > before else misses + 1
    log(f'random pages: {len(items)}/{expected}')
    return items, expected


def write_catalog(items: dict[str, Item], out: Path) -> int:
    kept = sorted((item for item in items.values() if item.label in KEPT_TYPES),
                  key=lambda item: (-item.downloads, item.name.lower()))
    lines = ['# AlphaConsole items RocketSwap can apply. Generated by '
             'tools/alphaconsole-catalog/refresh_alphaconsole_catalog.py; do not edit by hand.',
             '# id\ttype\tname\tauthor\tdescription\tdownloads\tlikes\tversion\timage\tapproved']
    for item in kept:
        lines.append('\t'.join([
            item.id, KEPT_TYPES[item.label], item.name, item.author, item.description,
            str(item.downloads), str(item.likes), str(item.version), item.image_ext,
            '1' if item.approved else '0']))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    return len(kept)


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--out', type=Path, default=root / 'assets' / 'catalog' / 'alphaconsole.tsv')
    parser.add_argument('--delay', type=float, default=0.5)
    parser.add_argument('--quick', action='store_true',
                        help='only sort pages and creator pages (a few minutes, most items)')
    args = parser.parse_args()
    fetch = Fetcher(max(0.2, args.delay))
    items, expected = collect(fetch, lambda text: print(text, flush=True), args.quick)
    kept = write_catalog(items, args.out)
    print(f'Found {len(items)} of {expected} items in {fetch.count} requests; '
          f'wrote {kept} decals, balls and boost meters to {args.out}')
    if len(items) < expected:
        print('Warning: some items were not found. Run the script again later.', file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
