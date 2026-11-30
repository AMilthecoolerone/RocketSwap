"""Retain local-item preset slots while normal-play inventory is cleaned."""
import copy
import hashlib
import json
from pathlib import Path
import struct

import local_product_registry as registry
import spawn_item as s


def fingerprint(obj):
    return hashlib.sha256(json.dumps(obj, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def save_key(source):
    return str(Path(source).resolve()).casefold()


def remember(root, source, before, cleaned, wanted):
    entries = []
    for index, obj in enumerate(before['objects']):
        if obj.get('__type') != 'TAGame.Loadout_TA': continue
        slots = [[slot, product, f'{s.numeric_instance_id(ident):032x}']
                 for slot, (product, ident) in enumerate(zip(obj.get('Products', []), obj.get('OnlineProducts128', [])))
                 if s.numeric_instance_id(ident) in wanted]
        if slots:
            entries.append(dict(index=index, clean=fingerprint(cleaned['objects'][index]), slots=slots))
    if not entries: return
    key = save_key(source)
    registry.update(root / 'car-preset-session-slots.json',
                    lambda records: [r for r in records if r.get('save') != key] + [dict(save=key, loadouts=entries)])


def replay(root, stage, source, registered):
    records = registry.update(root / 'car-preset-session-slots.json')
    record = next((r for r in records if r.get('save') == save_key(source)), None)
    if not record: return False
    available = {int(r['InstanceID'].replace('-', ''), 16): r['ProductID'] for r in registered}
    parsed = s.parse_savedata(stage)
    inventory = {s.numeric_instance_id(parsed['objects'][i].get('InstanceID')):
                 parsed['objects'][i].get('ProductID') for i in parsed['properties'].get('OnlineProducts', [])}
    header, data, table = s.read_envelope(stage)
    edits = []; expected = {}
    for entry in record['loadouts']:
        index = entry['index']
        if not 0 <= index < len(parsed['objects']): continue
        obj = parsed['objects'][index]
        # Later normal-play edits or reused object slots take precedence.
        if obj.get('__type') != 'TAGame.Loadout_TA' or fingerprint(obj) != entry['clean']: continue
        products = list(obj.get('Products', []))
        identities = copy.deepcopy(obj.get('OnlineProducts128', []))
        changed = False
        for slot, product, ident in entry['slots']:
            ident = int(ident, 16)
            if available.get(ident) != product or inventory.get(ident) != product: continue
            if not 0 <= slot < min(len(products), len(identities)): continue
            products[slot] = product
            identities[slot] = dict(UpperBits=s.QWord(ident >> 64), LowerBits=s.QWord(ident & ((1 << 64) - 1)))
            changed = True
        if not changed: continue
        for ident in identities:
            for field in ('UpperBits', 'LowerBits'): ident[field] = s.QWord(ident.get(field, 0))
        expected[index] = {**obj, 'Products': products, 'OnlineProducts128': identities}
        cursor = next(pos for _, pos, i in table if i == index)
        while True:
            name, nend = s.read_ue3(data, cursor)
            if name == 'None': break
            tag, tend = s.read_ue3(data, nend)
            length = struct.unpack_from('<i', data, tend)[0]; start = tend + 8
            _, end = s._parse_value(data, start, tag, length)
            if name in ('Products', 'OnlineProducts128'):
                if tag != 'ArrayProperty': raise ValueError('Unsupported saved preset array.')
                value = products if name == 'Products' else identities
                encoded = s.serialize_property_stream({name: value})
                _, at = s.read_ue3(encoded, 0); _, at = s.read_ue3(encoded, at)
                edits.append((start, end, encoded[at + 8:-len(s.write_ue3('None'))], tend))
            cursor = end
    if not edits: return False
    for start, end, value, length_pos in sorted(edits, reverse=True):
        delta = len(value) - (end - start)
        data[start:end] = value; struct.pack_into('<i', data, length_pos, len(value))
        table = [(kind, pos + (delta if pos >= end else 0), i) for kind, pos, i in table]
    from car_preset import write_envelope
    write_envelope(stage, header, data, table)
    checked = s.parse_savedata(stage)
    if checked['properties'] != parsed['properties'] or len(checked['objects']) != len(parsed['objects']):
        raise ValueError('Preset replay changed unrelated saved data.')
    for index, obj in enumerate(checked['objects']):
        if obj != expected.get(index, parsed['objects'][index]):
            raise ValueError('Preset replay verification failed.')
    return True
