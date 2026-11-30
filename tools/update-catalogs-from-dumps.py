"""Import local CodeRed data dumps; dry-run unless --apply is supplied."""
from __future__ import annotations
import argparse
import base64
import collections
from datetime import date
import hashlib
import json
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
KEY_PATHS = [
    'assets/tools/custom-textures/keys.txt', 'assets/tools/swapper/keys.txt',
    'assets/tools/swapper/Resources/keys.txt', 'assets/tools/rank/backend/keys.txt',
    'assets/tools/rocketswap-textures/assets/upk_keys.txt',
    'assets/tools/rocketswap-textures/win-x64/assets/upk_keys.txt',
    'tools/SwapperBridge/keys.txt', 'tools/RocketSwapTextureBridge/assets/upk_keys.txt',
]
ITEM_PATHS = ['assets/tools/custom-textures/items.json',
    'assets/tools/swapper/items.json', 'assets/tools/swapper/Resources/items.json',
    'tools/SwapperBridge/items.json']
FOLDERS = {'Antenna':'antennas', 'Avatar Border':'avatar_borders',
    'Player Banner':'banners', 'Body':'bodies', 'Rocket Boost':'boosts',
    'Decal':'decals', 'Goal Explosion':'explosions', 'Engine Audio':'engine_audio',
    'Boost Audio':'boost_audio', 'Player Anthem':'player_anthem',
    'Paint Finish':'paints', 'Topper':'toppers', 'Trail':'trails', 'Wheels':'wheels'}

def read_json(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))

def text(value):
    value = str(value).strip() if value is not None else ''
    if any(ord(c) < 32 for c in value):
        raise ValueError('Control characters cannot be imported into a TSV field')
    return value

def keys(path, strict):
    result, invalid = [], 0
    for line in path.read_text(encoding='utf-8-sig').splitlines():
        if not line.strip(): continue
        try:
            value = base64.b64decode(line.strip(), validate=True)
            if len(value) != 32: raise ValueError('Not an AES-256 key')
            result.append(base64.b64encode(value).decode('ascii'))
        except (ValueError, base64.binascii.Error):
            if strict: raise ValueError(f'Invalid key in {path.name}') from None
            invalid += 1
    return result, invalid

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dumps', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--source-date', type=date.fromisoformat, help='Date the supplied dumps were collected (YYYY-MM-DD)')
    parser.add_argument('--apply', action='store_true')
    args = parser.parse_args()
    report_path = args.report.resolve()
    if not report_path.is_relative_to(ROOT): raise ValueError('Report must stay in this workspace')
    products = read_json(args.dumps / 'ProductDump.json')
    titles = read_json(args.dumps / 'TitleDump.json')
    if not isinstance(products, list) or not products or not isinstance(titles, list) or not titles:
        raise ValueError('Expected nonempty product and title arrays')
    old_rows = [line.split('\t') for line in (ROOT/'assets/catalog/items.tsv').read_text(encoding='utf-8-sig').splitlines() if line]
    old = {int(row[0]): row for row in old_rows}
    old_titles = {row[0]:row for row in (line.split('\t') for line in
        (ROOT/'assets/catalog/titles.tsv').read_text(encoding='utf-8-sig').splitlines() if line)}
    old_items = {row['ID']:row for row in read_json(ROOT/ITEM_PATHS[1])['Items']}
    icon_root = ROOT/'assets/catalog-icons'
    normal = lambda s: re.sub(r'[^a-z0-9]', '', s.lower())
    icon_names = collections.defaultdict(list)
    for path in icon_root.glob('*/*.png'):
        icon_names[(path.parent.name, normal(path.stem))].append(path.relative_to(icon_root).as_posix())
    rows, items, seen = [], [], set()
    paint = dict(read_json(ROOT/'assets/catalog/paintability.json')['products'])
    for value in products:
        pid = value['Product Id']
        if type(pid) is not int or pid <= 0 or pid in seen: raise ValueError('Invalid/duplicate product ID')
        seen.add(pid)
        name = text(value.get('Product Long Label') or value.get('Product Label'))
        if not name: raise ValueError('Empty product label')
        slot = text(value.get('Slot Label') or 'Other')
        quality = text(value.get('Product Quality Label') or 'Common')
        package = text(value['Product Asset Package'])
        if not package or any(c in package for c in '/\\:') or '..' in package:
            raise ValueError('Invalid product package name')
        if not package.endswith('.upk'):
            if not package.endswith('_SF'): package += '_SF'
            package += '.upk'
        asset = text(value['Product Asset Path'])
        if type(value['Product Paintable']) is not bool: raise ValueError('Invalid paintability flag')
        paint[str(pid)] = value['Product Paintable']
        folder = FOLDERS.get(slot, '')
        icon = old.get(pid, ['']*7)[6] if len(old.get(pid, [])) >= 7 else ''
        if not icon and folder:
            candidate = f'{folder}/product-{pid}.png'
            if (icon_root/candidate).is_file(): icon = candidate
            else:
                matches = icon_names[(folder, normal(name))]
                if len(matches) == 1: icon = matches[0]
        rows.append([str(pid),slot,name,quality,package,asset,icon])
        items.append(dict(AssetPackage=package,AssetPath=asset,ID=pid,Product=name,
            Quality=quality,Slot=slot,UnlockMethod=old_items.get(pid,{}).get('UnlockMethod','UnlockMethod_Online')))
    if old.keys() - seen: raise ValueError('Dump omits existing products; review instead of deleting them')
    # Keep the owner-confirmed exception even if a future dump marks it paintable.
    if '11330' in paint: paint['11330'] = False
    loaded_titles, title_ids = [], set()
    for value in titles:
        tid = text(value['Title Database Id'])
        if not tid or tid in title_ids: raise ValueError('Invalid/duplicate title ID')
        title_ids.add(tid)
        label = text(value['Title Database Text'])
        if not label: continue  # None/XP are database sentinels, not selectable titles.
        color, glow = text(value['Title Database Color']), text(value['Title Database Glow'])
        if not all(re.fullmatch(r'#[0-9A-Fa-f]{6}', s) for s in (color,glow)):
            raise ValueError('Invalid title color')
        priority = value['Title Database Sort Priority']
        if type(priority) is not int: raise ValueError('Invalid title priority')
        loaded_titles.append([tid,label,text(value['Title Database Category']),color,glow,str(priority)])
    preserved = [row for tid,row in old_titles.items() if tid not in title_ids]
    loaded_titles += preserved
    incoming, _ = keys(args.dumps/'KeyDump.txt', True)
    merged, legacy_invalid = [], {}
    for relative in KEY_PATHS:
        values, invalid = keys(ROOT/relative, False)
        merged.extend(values)
        if invalid: legacy_invalid[relative] = invalid
    before_keys = set(merged)
    merged = list(dict.fromkeys([*merged, *incoming]))
    updates = {relative:'\n'.join(merged)+'\n' for relative in KEY_PATHS}
    item_json = json.dumps({'Items':items},ensure_ascii=False,indent=4)+'\n'
    updates.update({relative:item_json for relative in ITEM_PATHS})
    updates['assets/catalog/items.tsv'] = ''.join('\t'.join(row)+'\n' for row in rows)
    updates['assets/catalog/titles.tsv'] = ''.join('\t'.join(row)+'\n' for row in loaded_titles)
    source_label = 'CodeRed ProductDump.json'
    if args.source_date: source_label += ' supplied ' + args.source_date.isoformat()
    updates['assets/catalog/paintability.json'] = json.dumps({'source':source_label,
        'products':paint},ensure_ascii=False,indent=2)+'\n'
    added = [row for row in rows if int(row[0]) not in old]
    report = dict(applied=args.apply,productsBefore=len(old),productsAfter=len(rows),addedProducts=len(added),
        updatedProducts=sum(row[:6]!=old[int(row[0])][:6] for row in rows if int(row[0]) in old),
        titlesBefore=len(old_titles),titlesAfter=len(loaded_titles),addedTitles=sum(row[0] not in old_titles for row in loaded_titles),
        updatedTitles=sum(row!=old_titles[row[0]] for row in loaded_titles if row[0] in old_titles),
        addedTitleIds=[row[0] for row in loaded_titles if row[0] not in old_titles],
        sourceDate=args.source_date.isoformat() if args.source_date else None,
        preservedTitles=[row[0] for row in preserved],keysBefore=len(before_keys),keysAfter=len(merged),
        addedKeys=len(set(incoming)-before_keys),invalidLegacyKeyLines=legacy_invalid,
        addedProductIds=[int(row[0]) for row in added],newProductsWithoutIcons=[int(row[0]) for row in added if not row[6]],
        sourceSha256={name:hashlib.sha256((args.dumps/name).read_bytes()).hexdigest()
            for name in ['ProductDump.json','TitleDump.json','KeyDump.txt']},files={})
    for relative, contents in updates.items():
        encoded = contents.encode('utf-8')
        report['files'][relative] = hashlib.sha256(encoded).hexdigest()
        if args.apply and (ROOT/relative).read_bytes() != encoded:
            backup = report_path.parent/'before'/relative
            backup.parent.mkdir(parents=True, exist_ok=True)
            if not backup.exists(): shutil.copy2(ROOT/relative, backup)
            (ROOT/relative).write_bytes(encoded)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({k:report[k] for k in ['applied','productsBefore','productsAfter','addedProducts',
        'updatedProducts','titlesBefore','titlesAfter','addedTitles','updatedTitles','keysBefore','keysAfter','addedKeys']}))

if __name__ == '__main__': main()
