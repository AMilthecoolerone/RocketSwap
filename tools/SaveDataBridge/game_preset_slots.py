"""Read and extend the game's own preset list without selecting a new car."""
import base64
import hashlib
import json
import os
import shutil
import struct
import uuid
from pathlib import Path

import spawn_item as s
import car_preset as car
import session_recovery as recovery
import local_product_registry as registry


def profile(parsed):
    matches = [(i, o) for i, o in enumerate(parsed['objects'])
               if o.get('__type') == 'TAGame.ProfileLoadoutSave_TA']
    if len(matches) != 1:
        raise ValueError('This save has an unsupported garage profile.')
    index, value = matches[0]
    refs = value.get('LoadoutSets')
    if not isinstance(refs, list) or len(refs) > 50 or any(type(ref) is not int for ref in refs) or len(set(refs)) != len(refs):
        raise ValueError('The saved garage preset list is invalid.')
    for ref in refs:
        if type(ref) is not int or not 0 <= ref < len(parsed['objects']):
            raise ValueError('A saved garage preset reference is invalid.')
        car.equipped_set(parsed, ref)
        if not isinstance(parsed['objects'][ref].get('LoadoutSetName'), str):
            raise ValueError('A saved garage preset name is invalid.')
    if value.get('EquippedLoadoutSet') not in refs:
        raise ValueError('The selected garage preset is invalid.')
    return index, value


def replacement_set(parsed, slot):
    refs = profile(parsed)[1]['LoadoutSets']
    if not 0 <= slot < len(refs):
        raise ValueError('This preset slot no longer exists. Refresh the list.')
    index, target = car.equipped_set(parsed, refs[slot])
    teams = target['Loadouts']
    if len(set(teams)) != 2 or any(set(teams).intersection(parsed['objects'][other]['Loadouts'])
                                  for other in refs if other != index):
        raise ValueError('This preset shares car data with another slot. Create a new preset instead.')
    return index, target


def list_slots(source=None):
    source = Path(source) if source else s.locate_latest_save()
    before = recovery.digest(source)
    parsed = car.read_stable_save(source)
    _, saved = profile(parsed)
    result = {'success': True, 'revision': before, 'limit': 50, 'slots': []}
    for slot, ref in enumerate(saved['LoadoutSets']):
        result['slots'].append({'slot': slot, 'name': parsed['objects'][ref].get('LoadoutSetName', ''),
                                'active': ref == saved['EquippedLoadoutSet']})
    if recovery.digest(source) != before:
        raise OSError('The game saved a newer preset list. Refresh the garage presets and retry.')
    return result


def _name(value):
    if any(ord(c) > 127 for c in value):
        encoded = value.encode('utf-16-le')
        return struct.pack('<i', -(len(encoded) // 2 + 1)) + encoded + b'\0\0'
    return s.write_ue3(value)


def _patch(raw, changes):
    raw = bytearray(raw)
    cursor, edits = 4, []
    fixed = {}
    pending = set(changes)
    while True:
        name, at = s.read_ue3(raw, cursor)
        if name == 'None': break
        tag, length_pos = s.read_ue3(raw, at)
        size = struct.unpack_from('<i', raw, length_pos)[0]
        start = length_pos + 8
        old, end = s._parse_value(raw, start, tag, size)
        if name in changes:
            value = changes[name]
            if tag == 'ArrayProperty' and isinstance(value, list) and all(type(v) is int and v >= 0 for v in value):
                encoded = struct.pack('<i', len(value)) + b''.join(struct.pack('<i', v) for v in value)
            elif tag == 'ObjectProperty' and isinstance(value, list):
                element = struct.unpack_from('<i', raw, length_pos + 4)[0]
                if not 0 <= element < len(value) or element in fixed.setdefault(name, set()):
                    raise ValueError('The game preset has an invalid fixed team array.')
                fixed[name].add(element)
                encoded = struct.pack('<i', value[element])
            elif tag in ('StrProperty', 'NameProperty') and isinstance(value, str):
                encoded = _name(value)
            elif tag in ('IntProperty', 'ObjectProperty') and type(value) is int:
                encoded = struct.pack('<i', value)
            else:
                raise ValueError('The game preset property layout is unsupported.')
            edits.append((start, end, encoded, length_pos)); pending.discard(name)
        cursor = end
    if pending:
        raise ValueError('A required garage preset property is missing.')
    if any(indices != set(range(len(changes[name]))) for name, indices in fixed.items()):
        raise ValueError('The game preset is missing a team reference.')
    for start, end, encoded, length_pos in sorted(edits, reverse=True):
        raw[start:end] = encoded
        struct.pack_into('<i', raw, length_pos, len(encoded))
    return bytes(raw)


def _blob(data, table, index):
    row = next(i for i, item in enumerate(table) if item[2] == index)
    start = table[row][1] - 4
    end = table[row + 1][1] - 4 if row + 1 < len(table) else len(data)
    return start, end, bytes(data[start:end])


def create_slot(path, name):
    parsed = s.parse_savedata(path)
    profile_index, saved = profile(parsed)
    if len(saved['LoadoutSets']) >= 50:
        raise ValueError('Your garage has 50 presets. Choose an existing slot to replace.')
    _, template = car.equipped_set(parsed)
    if set(template) - {'__type', 'LoadoutSetName', 'UseCount', 'Loadouts'}:
        raise ValueError('This game preset layout cannot safely be copied yet.')
    for ref in template['Loadouts']:
        if set(parsed['objects'][ref]) != {'__type', 'Products', 'OnlineProducts128', 'TeamPaint'}:
            raise ValueError('This game loadout layout cannot safely be copied yet.')
    header, data, table = s.read_envelope(path)
    new_index = len(parsed['objects'])
    teams = [new_index + 1, new_index + 2]
    _, _, preset_raw = _blob(data, table, saved['EquippedLoadoutSet'])
    changes = {'Loadouts': teams, 'LoadoutSetName': name or f'Preset {len(saved["LoadoutSets"]) + 1}'}
    if 'UseCount' in template: changes['UseCount'] = 0
    new_blobs = [('TAGame.LoadoutSet_TA', _patch(preset_raw, changes))]
    new_blobs += [('TAGame.Loadout_TA', _blob(data, table, ref)[2]) for ref in template['Loadouts']]
    start, end, raw = _blob(data, table, profile_index)
    replacement = _patch(raw, {'LoadoutSets': saved['LoadoutSets'] + [new_index]})
    delta = len(replacement) - (end - start)
    data[start:end] = replacement
    table = [(kind, pos + (delta if pos >= end else 0), ref) for kind, pos, ref in table]
    for offset, (kind, raw) in enumerate(new_blobs):
        table.append((kind, len(data) + 4, new_index + offset)); data.extend(raw)
    car.write_envelope(path, header, data, table)
    after = s.parse_savedata(path)
    expected_profile = {**saved, 'LoadoutSets': saved['LoadoutSets'] + [new_index]}
    if after['properties'] != parsed['properties'] or after['objects'][profile_index] != expected_profile:
        raise ValueError('Adding the preset changed unrelated profile data.')
    if any(obj != after['objects'][i] for i, obj in enumerate(parsed['objects']) if i != profile_index):
        raise ValueError('Adding the preset changed an existing car or item.')
    return new_index


def rename_slot(path, index, name):
    parsed = s.parse_savedata(path)
    car.equipped_set(parsed, index)
    header, data, table = s.read_envelope(path)
    start, end, raw = _blob(data, table, index)
    raw = _patch(raw, {'LoadoutSetName': name})
    delta = len(raw) - (end - start)
    data[start:end] = raw
    table = [(kind, pos + (delta if pos >= end else 0), ref) for kind, pos, ref in table]
    car.write_envelope(path, header, data, table)


def _atomic(path, content):
    stage = path.with_name(path.name + '.slot-state-' + uuid.uuid4().hex)
    try:
        with stage.open('wb') as out:
            out.write(content)
            out.flush()
            os.fsync(out.fileno())
        os.replace(stage, path)
    finally:
        stage.unlink(missing_ok=True)


def begin_import(root, stages, states, new_ids):
    journal = root/'preset-slot-pending.json'
    if journal.exists():
        raise OSError('A previous preset import needs recovery. Close Rocket League and restart RocketSwap.')
    pending = dict(version=1, phase='pending', files=[], states=[], newIds=sorted(new_ids))
    for source, stage, before, stat in stages:
        recovery.require_closed()
        backup=source.parent/'RocketSwap Backups'/(source.stem+'-garage-'+uuid.uuid4().hex+'.save')
        backup.parent.mkdir(exist_ok=True)
        shutil.copyfile(source,backup)
        if recovery.digest(source)!=before or recovery.digest(backup)!=before or source.stat().st_mtime_ns!=stat.st_mtime_ns:
            raise OSError('The game save changed while backing up the preset. No changes were committed.')
        pending['files'].append(dict(source=str(source.resolve()),backup=str(backup.resolve()),before=before,
            applied=recovery.digest(stage),atime=stat.st_atime_ns,mtime=stat.st_mtime_ns))
    for path, value in states.items():
        old=path.read_bytes() if path.exists() else None
        new=json.dumps(value).encode('utf-8')
        pending['states'].append(dict(name=path.name,old=None if old is None else base64.b64encode(old).decode(),
            before=None if old is None else hashlib.sha256(old).hexdigest(),applied=hashlib.sha256(new).hexdigest()))
    _atomic(journal,json.dumps(pending).encode())
    return pending


def recover_pending(root, owner_token=None, selected_save=None):
    journal=root/'preset-slot-pending.json'
    if not journal.exists(): return
    recovery.require_closed()
    with registry.locked(root/'session-cleanup.lock'):
        if not journal.exists(): return
        if owner_token:
            owner=root/'session-owner.json'
            if not owner.exists() or json.loads(owner.read_text()).get('token')!=owner_token:return
        pending=json.loads(journal.read_text(encoding='utf-8'))
        from nixwrap.save_file._validation import SaveProblem,read_save
        import save_profiles
        if selected_save and any(save_profiles.canonical(Path(r['source']))!=save_profiles.canonical(selected_save) for r in pending.get('files',[])):
            raise SaveProblem('recovery_pending','explicit_recovery_scope','The interrupted preset import requires another save; explicit diagnostics cannot restore it')
        if pending.get('version')!=1 or pending.get('phase') not in ('pending','committed'):
            raise ValueError('The preset recovery journal is unsupported. It was retained.')
        if pending['phase']=='committed':journal.unlink();return
        snapshots={}
        for record in pending['files']:
            source,backup=Path(record['source']),Path(record['backup'])
            try:
                snapshots[source]=read_save(source);read_save(backup)
            except SaveProblem as error:
                raise SaveProblem('recovery_pending','preset_recovery_target',error.detail,filename=source.name,underlyingOutcome=error.outcome,underlying=error.diagnostic()) from error
            if (source.suffix.lower()!='.save' or backup.suffix.lower()!='.save' or
                    backup.parent.name!='RocketSwap Backups' or backup.parent.parent!=source.parent):
                raise ValueError('The preset recovery path is invalid. Recovery was retained.')
            if recovery.digest(backup)!=record['before']:
                raise ValueError('The preset recovery backup failed verification. Recovery was retained.')
            if recovery.digest(source) not in (record['before'],record['applied']):
                raise OSError('The save changed outside the interrupted preset import. Recovery was retained.')
        for record in pending['states']:
            if record['name'] not in ('car-colors.txt','car-preset-active.json','car-preset-session-slots.json','car-preset-session-slots.json.bak'):
                raise ValueError('The preset recovery settings are invalid. Recovery was retained.')
            path=root/record['name']
            current=recovery.digest(path) if path.exists() else None
            if current not in (record['before'],record['applied']):
                raise OSError('Preset settings changed outside the interrupted import. Recovery was retained.')
            old=None if record['old'] is None else base64.b64decode(record['old'],validate=True)
            if old is not None and hashlib.sha256(old).hexdigest()!=record['before']:
                raise ValueError('The preset settings backup failed verification. Recovery was retained.')
        for record in pending['files']:
            source,backup=Path(record['source']),Path(record['backup'])
            if recovery.digest(source)==record['before']: continue
            recovery.require_closed()
            if recovery.digest(source)!=record['applied']:
                raise OSError('The save changed during preset recovery. Recovery was retained.')
            stage=source.with_name(source.name+'.garage-restore-'+uuid.uuid4().hex)
            try:
                shutil.copyfile(backup,stage)
                os.utime(stage,ns=(record['atime'],record['mtime']))
                if recovery.digest(stage)!=record['before']:raise ValueError('The staged preset backup failed verification.')
                recovery.require_closed()
                snapshots[source].revalidate()
                if owner_token and json.loads((root/'session-owner.json').read_text()).get('token')!=owner_token:
                    raise SaveProblem('recovery_pending','preset_recovery_owner','A newer session owns recovery')
                if recovery.digest(source)!=record['applied']:
                    raise OSError('The save changed during preset recovery. Recovery was retained.')
                os.replace(stage,source)
            finally:stage.unlink(missing_ok=True)
        for record in pending['states']:
            path=root/record['name']
            if (recovery.digest(path) if path.exists() else None)==record['before']:continue
            if not path.exists() or recovery.digest(path)!=record['applied']:
                raise OSError('Preset settings changed during recovery. Recovery was retained.')
            if record['old'] is None:path.unlink(missing_ok=True)
            else:_atomic(path,base64.b64decode(record['old'],validate=True))
        wanted=set(pending['newIds'])
        registry.update(root/'spawned-local-products.json',lambda records:[r for r in records if r.get('InstanceID') not in wanted])
        journal.unlink()


def finish_import(root,pending):
    pending['phase']='committed'
    journal=root/'preset-slot-pending.json'
    _atomic(journal,json.dumps(pending).encode())
    journal.unlink()
