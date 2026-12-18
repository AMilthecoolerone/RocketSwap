"""RocketSwap car codes: read the equipped design and transactionally equip it."""
import copy
import json
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile
import time
import uuid

import local_product_registry as registry
import spawn_item as s
import session_recovery as recovery
from nixwrap.save_file._validation import SaveProblem

SLOTS = {0: 'Body', 1: 'Decal', 2: 'Wheels', 3: 'Rocket Boost', 4: 'Antenna',
         5: 'Topper', 7: 'Paint Finish', 12: 'Paint Finish', 13: 'Engine Audio',
         14: 'Trail', 15: 'Goal Explosion', 18: 'Player Anthem'}


def validate(preset):
    if (not isinstance(preset, dict) or type(preset.get('version')) is not int or preset['version'] != 1 or
            not isinstance(preset.get('name'), str) or len(preset['name'].encode()) > 80 or
            any(ord(c) < 32 for c in preset['name']) or
            not isinstance(preset.get('teams'), list) or len(preset['teams']) != 2):
        raise ValueError('Invalid RocketSwap car preset.')
    for team in preset['teams']:
        if (not isinstance(team, dict) or not isinstance(team.get('items'), list) or len(team['items']) != len(SLOTS) or
                any(not isinstance(team.get(key), str) or not re.fullmatch('[0-9A-Fa-f]{6}', team[key]) for key in ('primary', 'secondary'))):
            raise ValueError('The code needs a complete loadout and both colors for each team.')
        seen = set()
        for entry in team['items']:
            if not isinstance(entry, list) or len(entry) != 3 or any(type(v) is not int for v in entry):
                raise ValueError('Invalid preset item.')
            slot, product, paint = entry
            if (slot not in SLOTS or slot in seen or not 0 <= product <= 1000000 or not 0 <= paint <= 18 or
                    (not product and (paint or slot in (0, 2, 3, 7, 12)))):
                raise ValueError('Invalid or duplicate preset slot.')
            seen.add(slot)


def state_root():
    return Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS'


def load_palette(root):
    path = root / 'car-colors.txt'
    if not path.exists():
        return {'version': 2, 'primaryRows': [], 'secondaryRows': [], 'primaryOverrides': {}, 'secondaryOverrides': {}}
    if path.stat().st_size > 131072:
        raise ValueError('The saved palette is too large.')
    text = path.read_text(encoding='utf-8-sig')
    if text.lstrip().startswith('{'):
        value = json.loads(text)
    else:
        secondary = [[c.strip().lstrip('#') for c in row.split(',')] for row in text.splitlines()]
        value = {'version': 2, 'secondaryRows': secondary, 'primaryRows': [[row[int(i*14/9+0.5)] for i in range(10)] for row in secondary if len(row) == 15], 'primaryOverrides': {}, 'secondaryOverrides': {}}
    if value.get('version') != 2:
        raise ValueError('Unsupported palette settings.')
    for prefix, width in (('primary', 10), ('secondary', 15)):
        rows, overrides = value.get(prefix+'Rows'), value.get(prefix+'Overrides')
        if not isinstance(rows, list) or len(rows) > 32 or not isinstance(overrides, dict):
            raise ValueError('Invalid saved palette.')
        if any(not isinstance(row, list) or len(row) != width or any(not isinstance(c, str) or not re.fullmatch('#?[0-9a-fA-F]{6}', c) for c in row) for row in rows):
            raise ValueError('Invalid saved palette row.')
        if any(not re.fullmatch('0|[1-9][0-9]*', index) or int(index) >= width*7 or not isinstance(c, str) or not re.fullmatch('#?[0-9a-fA-F]{6}', c) for index, c in overrides.items()):
            raise ValueError('Invalid saved palette box.')
    if len(value['primaryRows']) != len(value['secondaryRows']):
        raise ValueError('The primary and secondary palette rows do not match.')
    return value


def effective_palettes(raw, settings):
    if not isinstance(raw, list) or len(raw) != 3:
        raise ValueError('The installed game palette is missing.')
    result = []
    for i, width in enumerate((10, 10, 15)):
        prefix = 'secondary' if i == 2 else 'primary'
        if len(raw[i]) < 7 or any(not isinstance(row, list) or len(row) != width for row in raw[i]):
            raise ValueError('The installed palette layout is unsupported.')
        values = [str(c).upper() for row in raw[i][:7] for c in row]
        for index, color in settings[prefix+'Overrides'].items():
            values[int(index)] = color.lstrip('#').upper()
        values.extend(c.lstrip('#').upper() for row in settings[prefix+'Rows'] for c in row)
        if any(not re.fullmatch('[0-9A-F]{6}', c) for c in values):
            raise ValueError('The installed palette contains an invalid color.')
        result.append(values)
    return result


def primary_loadout_profile(parsed):
    objects = parsed['objects']
    profiles = parsed.get('properties', {}).get('Profiles')
    if isinstance(profiles, list) and profiles:
        valid = [i for i in profiles if type(i) is int and 0 <= i < len(objects)
                 and objects[i].get('__type') == 'TAGame.Profile_TA']
        if valid:
            chosen = next((i for i in valid if objects[i].get('LocalId', 0) == 0), valid[0])
            save_objects = objects[chosen].get('SaveObjects', [])
            matches = [(i, objects[i]) for i in save_objects
                       if type(i) is int and 0 <= i < len(objects)
                       and objects[i].get('__type') == 'TAGame.ProfileLoadoutSave_TA']
            if len(matches) == 1:
                return matches[0]
            raise ValueError('This save has an unsupported garage profile.')
    matches = [(i, o) for i, o in enumerate(objects)
               if o.get('__type') == 'TAGame.ProfileLoadoutSave_TA']
    if len(matches) != 1:
        raise ValueError('This save has an unsupported garage profile.')
    return matches[0]


def equipped_set(parsed, index=None):
    _, profile = primary_loadout_profile(parsed)
    index = profile['EquippedLoadoutSet'] if index is None else index
    if index not in profile['LoadoutSets']:
        raise ValueError('The selected game preset is unavailable.')
    obj = parsed['objects'][index]
    if obj.get('__type') != 'TAGame.LoadoutSet_TA' or len(obj.get('Loadouts', [])) != 2:
        raise ValueError('The game preset has an unsupported team layout.')
    return index, obj


def read_stable_save(source=None):
    """Read a consistent cache while the game may rotate or rewrite saves."""
    last = None
    for attempt in range(4):
        try:
            selected = Path(source) if source else s.locate_latest_save()
            before = selected.stat(); raw = selected.read_bytes()
            # Parse one immutable copy; game saving cannot mix headers and
            # object data from different cache generations during export.
            with tempfile.TemporaryDirectory(prefix='RocketSwap-code-export-') as folder:
                snapshot = Path(folder) / 'car.save'; snapshot.write_bytes(raw)
                s.read_envelope(snapshot)
                parsed = s.parse_savedata(snapshot)
            after = selected.stat()
            if (before.st_mtime_ns != after.st_mtime_ns or before.st_size != after.st_size or
                    raw != selected.read_bytes() or
                    (source is None and selected != s.locate_latest_save())):
                raise OSError('The game is saving a newer car preset.')
            return parsed
        except SaveProblem as error:
            if error.outcome!='temporarily_unavailable':raise
            last=error
            if attempt<3:time.sleep(.15)
        except (OSError, ValueError, struct.error, IndexError) as error:
            last = error
            if attempt < 3: time.sleep(0.15)
    if isinstance(last,SaveProblem):raise last
    raise OSError('The saved car could not be read consistently. Wait for game saving to finish and retry.') from last


# Glossy, the game's default paint finish (see TitleCatalogProxy.cs).
DEFAULT_FINISH = 270


def exported_finish(saved, equipped):
    """The paint finish to export for slot 7 (primary) or 12 (accent).

    The save keeps it twice: in the loadout's TeamPaint record and in the
    equipped product slot, and either one can be left behind. The TeamPaint
    record wins, except when it only holds the default finish while the product
    slot holds another one: that is a leftover legacy record (seen in a real user
    save: Products[7]=1702 with TeamFinishID=270).
    """
    if not saved:
        return equipped
    if saved == DEFAULT_FINISH and equipped and equipped != DEFAULT_FINISH:
        return equipped
    return saved


def capture(request, source=None):
    parsed = read_stable_save(source)
    slot = request.get('targetSlot', -1)
    if type(slot) is not int or slot < -1: raise ValueError('Choose a valid garage preset slot.')
    if slot >= 0:
        from game_preset_slots import profile
        refs = profile(parsed)[1]['LoadoutSets']
        if slot >= len(refs): raise ValueError('This preset slot no longer exists. Refresh the list.')
        _, equipped = equipped_set(parsed, refs[slot])
    else:
        _, equipped = equipped_set(parsed)
    # While playing, use the installed palette loaded for that game session,
    # rather than colors configured to apply on the next launch.
    running = recovery.game_running()
    settings = ({'version': 2, 'primaryRows': [], 'secondaryRows': [],
                 'primaryOverrides': {}, 'secondaryOverrides': {}}
                if running else load_palette(state_root()))
    if running:
        palettes = [[str(color).upper() for row in palette for color in row]
                    for palette in request['palettes']]
        if len(palettes) != 3 or any(not re.fullmatch('[0-9A-F]{6}', color) for palette in palettes for color in palette):
            raise ValueError('The current game palette is invalid.')
    else:
        palettes = effective_palettes(request['palettes'], settings)
    teams = []
    for team_index, object_index in enumerate(equipped['Loadouts']):
        obj = parsed['objects'][object_index]
        paint = obj['TeamPaint']; items = []
        for slot in SLOTS:
            product = exported_finish(paint.get('TeamFinishID' if slot == 7 else 'CustomFinishID'), obj['Products'][slot]) if slot in (7, 12) else obj['Products'][slot]
            ident = s.numeric_instance_id(obj['OnlineProducts128'][slot])
            inventory = next((o for o in parsed['objects'] if o.get('__type') == 'TAGame.OnlineProduct_TA' and s.numeric_instance_id(o.get('InstanceID')) == ident), None)
            items.append([slot, product, s.product_paint_id(parsed, inventory) if inventory else 0])
        primary, secondary = paint.get('TeamColorID', 0), paint.get('CustomColorID', 0)
        if not 0 <= primary < len(palettes[team_index]) or not 0 <= secondary < len(palettes[2]):
            raise ValueError('A saved color no longer exists in your palette. Select valid colors in-game first.')
        teams.append({'items': items, 'primary': palettes[team_index][primary], 'secondary': palettes[2][secondary]})
    preset = {'version': 1, 'name': equipped.get('LoadoutSetName', 'Car preset')[:80], 'teams': teams}
    validate(preset)
    return {'success': True, 'preset': preset}


def write_envelope(path, header, data, table):
    struct.pack_into('<i', header, 20, len(data)+4)
    payload = bytes(header)+bytes(data)+struct.pack('<i',len(table))+b''.join(s.write_ue3(kind)+struct.pack('<II',pos,index) for kind,pos,index in table)
    encrypted = s.aes_encrypt(payload)
    path.write_bytes(struct.pack('<II',len(encrypted),s.crc32(encrypted))+encrypted)


def encode_team_paint(original, finishes, colors, team):
    """Keep UE3's byte tags and struct size; Python ints lose that type metadata."""
    kind, cursor = s.read_ue3(original, 0)
    if kind != 'LoadoutTeamPaint':
        raise ValueError('The saved paint structure is unsupported.')
    prefix = original[:cursor]
    values = {'TeamFinishID': finishes[7], 'CustomFinishID': finishes[12],
              'Team': team, 'TeamColorID': colors[0], 'CustomColorID': colors[1]}
    byte_fields = {'Team', 'TeamColorID', 'CustomColorID'}
    def field(name):
        value = values[name]
        if name in byte_fields:
            if type(value) is not int or not 0 <= value <= 255:
                raise ValueError('This color exceeds Rocket League\'s saved color ID limit.')
            tag, size, body = 'ByteProperty', 1, s.write_ue3('None') + bytes([value])
        else:
            tag, size, body = 'IntProperty', 4, struct.pack('<i', value)
        return s.write_ue3(name) + s.write_ue3(tag) + struct.pack('<ii', size, 0) + body
    fields, seen = [], set()
    while True:
        start = cursor
        name, cursor = s.read_ue3(original, cursor)
        if name == 'None':
            if cursor != len(original): raise ValueError('Unexpected trailing paint data.')
            break
        tag, cursor = s.read_ue3(original, cursor)
        size, index = struct.unpack_from('<ii', original, cursor)
        _, cursor = s._parse_value(original, cursor + 8, tag, size)
        if name in values:
            if name in seen or index != 0 or tag not in (('IntProperty', 'ByteProperty') if name in byte_fields else ('IntProperty',)):
                raise ValueError('The saved paint field layout is unsupported.')
            # Normalize old imports which incorrectly stored byte fields as ints.
            fields.append(field(name)); seen.add(name)
        else:
            fields.append(original[start:cursor])
    fields.extend(field(name) for name in values if name not in seen)
    body = b''.join(fields) + s.write_ue3('None')
    # UE3 excludes the struct type name from the reported StructProperty size.
    return prefix + body, len(body)


def preset_color_ids(raw, settings, preset):
    pair=[team['primary'].upper() for team in preset['teams']]
    accent=[team['secondary'].upper() for team in preset['teams']]
    def resolve():
        palettes=effective_palettes(raw,settings)
        return [[next((i for i,c in enumerate(palettes[team][:256]) if c==pair[team]),None),
                 next((i for i,c in enumerate(palettes[2][:256]) if c==accent[team]),None)] for team in range(2)]
    colors=resolve()
    if any(value is None for team in colors for value in team):
        if len(settings['primaryRows'])>=32:
            raise ValueError('Your custom palette is full. Remove one unused row before importing a car preset.')
        settings['primaryRows'].append(pair+[pair[0]]*8)
        settings['secondaryRows'].append(accent+[accent[0]]*13)
        colors=resolve()
        if any(value is None for team in colors for value in team):
            raise ValueError('Rocket League\'s saved color ID limit was reached. Use fewer custom color rows before importing this design.')
    return colors


def patch_loadout(path, active):
    parsed = s.parse_savedata(path)
    _, target = equipped_set(parsed, active['setIndex'])
    if target.get('LoadoutSetName', '') != active['setName']:
        raise ValueError('The imported game preset was replaced. Stop auto-equip before launching.')
    header, data, table = s.read_envelope(path)
    edits = []
    for team_index, index in enumerate(target['Loadouts']):
        obj = parsed['objects'][index]
        positions = {}; cursor = next(pos for _,pos,i in table if i == index)
        while True:
            name, nend = s.read_ue3(data,cursor)
            if name == 'None': break
            tag,tend = s.read_ue3(data,nend); length = struct.unpack_from('<i',data,tend)[0]; start=tend+8
            decoded,end = s._parse_value(data,start,tag,length)
            positions[name]=(tag,tend,start,end,decoded);cursor=end
        if any(name not in positions for name in ('Products','OnlineProducts128','TeamPaint')):
            raise ValueError('The game loadout layout is unsupported.')
        products = list(obj['Products']); identities = copy.deepcopy(obj['OnlineProducts128'])
        for slot,product,paint,ident in active['selections'][team_index]:
            if slot >= len(products) or slot >= len(identities): raise ValueError('The game loadout slot is missing.')
            if product and int(ident,16)!=product:
                inventory=next((o for o in parsed['objects'] if o.get('__type')=='TAGame.OnlineProduct_TA' and s.numeric_instance_id(o.get('InstanceID'))==int(ident,16)),None)
                if inventory is None or inventory.get('ProductID')!=product or s.product_paint_id(parsed,inventory)!=paint:
                    raise ValueError('An equipped preset item is missing. Import the code again or stop auto-equip.')
            products[slot]=product;identities[slot]={'UpperBits':s.QWord(int(ident,16)>>64),'LowerBits':s.QWord(int(ident,16)&((1<<64)-1))}
        # Serialize only these three properties; all other objects and property
        # bytes remain exactly as the game wrote them.
        for name,values in (('Products',products),('OnlineProducts128',identities)):
            tag,tend,start,end,_=positions[name]
            if tag!='ArrayProperty':raise ValueError('Unsupported loadout array.')
            if name=='OnlineProducts128':
                for ident in values:
                    ident['UpperBits']=s.QWord(ident.get('UpperBits',0));ident['LowerBits']=s.QWord(ident.get('LowerBits',0))
            encoded=s.serialize_property_stream({name:values});_,nend=s.read_ue3(encoded,0);_,tend2=s.read_ue3(encoded,nend)
            payload=encoded[tend2+8:-len(s.write_ue3('None'))]
            edits.append((start,end,payload,tend,len(payload)))
        finishes={entry[0]:entry[1] for entry in active['selections'][team_index]}
        tag,tend,start,end,_=positions['TeamPaint']
        if tag!='StructProperty':raise ValueError('The saved paint structure is unsupported.')
        payload,size=encode_team_paint(bytes(data[start:end]),finishes,active['colorIds'][team_index],team_index)
        edits.append((start,end,payload,tend,size))
    for start,end,value,length_pos,size in sorted(edits,reverse=True):
        delta=len(value)-(end-start);data[start:end]=value;struct.pack_into('<i',data,length_pos,size)
        table=[(kind,pos+(delta if pos>=end else 0),index) for kind,pos,index in table]
    write_envelope(path,header,data,table)
    checked=s.parse_savedata(path)
    for team,index in enumerate(target['Loadouts']):
        after=checked['objects'][index]
        for slot,product,paint,ident in active['selections'][team]:
            if after['Products'][slot]!=product or s.numeric_instance_id(after['OnlineProducts128'][slot])!=int(ident,16):
                raise ValueError('Equipped item verification failed.')
        if (after['TeamPaint']['TeamColorID'],after['TeamPaint']['CustomColorID'])!=tuple(active['colorIds'][team]):
            raise ValueError('Equipped color verification failed.')
        finishes={entry[0]:entry[1] for entry in active['selections'][team]}
        if any(after['TeamPaint'][key]!=value for key,value in {'Team':team,'TeamFinishID':finishes[7],'CustomFinishID':finishes[12]}.items()):
            raise ValueError('Saved team or paint finish verification failed.')
    changed=set(target['Loadouts'])
    if checked['properties']!=parsed['properties'] or any(a!=b for i,(a,b) in enumerate(zip(parsed['objects'],checked['objects'])) if i not in changed):
        raise ValueError('The preset changed unrelated saved data.')


def prepare_active(path, source=None):
    root=state_root(); config=root/'car-preset-active.json'
    if not config.exists(): return False
    active=json.loads(config.read_text(encoding='utf-8-sig'));validate(active['preset'])
    source=Path(source) if source else path
    stem=source.stem[:-2] if source.stem.endswith(('_1','_2')) else source.stem
    if stem!=active['profileStem']:return False
    parsed=s.parse_savedata(path)
    try:
        _,target=equipped_set(parsed,active['setIndex'])
        if target.get('LoadoutSetName','')!=active['setName']:return False
    except (ValueError,IndexError):return False
    palette=load_palette(root)
    for i,team in enumerate(active['preset']['teams']):
        for kind,width,key in (('primary',10,'primary'),('secondary',15,'secondary')):
            ident=active['colorIds'][i][0 if kind=='primary' else 1]-7*width
            values=[c.lstrip('#').upper() for row in palette[kind+'Rows'] for c in row]
            if ident<0 or ident>=len(values) or values[ident]!=team[key].upper():
                raise ValueError('The imported preset colors were removed. Import it again or stop auto-equip.')
    before=recovery.digest(path);patch_loadout(path,active);return recovery.digest(path)!=before


def apply(request, source=None):
    recovery.require_closed();root=state_root();root.mkdir(parents=True,exist_ok=True)
    if 'targetSlot' in request:
        import game_preset_slots as slots
        slots.recover_pending(root,selected_save=source)
    preset=request['preset'];validate(preset)
    catalogue={}
    for row in Path(request['catalog']).read_text(encoding='utf-8-sig').splitlines():
        fields=row.split('\t')
        if len(fields)>=2:catalogue[int(fields[0])]=fields[1]
    for team in preset['teams']:
        for slot,product,paint in team['items']:
            if product and catalogue.get(product)!=SLOTS[slot]:raise ValueError('The preset contains an unavailable or mismatched item.')
    with registry.locked(root/'session-cleanup.lock'):
        latest=Path(source) if source else s.locate_latest_save();parsed=s.parse_savedata(latest)
        slot_mode = 'targetSlot' in request
        if slot_mode:
            import game_preset_slots as slots
            target_slot = request['targetSlot']
            if type(target_slot) is not int or target_slot < -1:
                raise ValueError('Choose a valid garage preset slot.')
            if request.get('expectedRevision') != recovery.digest(latest):
                raise OSError('Your saved garage changed. Refresh the preset list and retry.')
            refs = slots.profile(parsed)[1]['LoadoutSets']
            if target_slot >= len(refs): raise ValueError('This preset slot no longer exists. Refresh the list.')
            if target_slot == -1 and len(refs) >= 50:
                raise ValueError('Your garage has 50 presets. Choose an existing slot to replace.')
            if target_slot >= 0 and request.get('replaceConfirmed') is not True:
                raise ValueError('Confirm replacement of the selected garage preset first.')
            set_index,target = slots.replacement_set(parsed, target_slot) if target_slot >= 0 else equipped_set(parsed)
        else:
            set_index,target=equipped_set(parsed)
        settings=load_palette(root)
        color_ids=preset_color_ids(request['palettes'],settings,preset)
        old_records=registry.update(root/'spawned-local-products.json');records=list(old_records);selections=[]
        for team in preset['teams']:
            chosen=[]
            for slot,product,paint in team['items']:
                if not product:ident=0
                else:
                    existing=s.find_existing_product(parsed,product,paint)
                    record=next((r for r in records if r.get('ProductID')==product and s.product_variant_key(r)==s.product_variant_key(s.local_product_document(product,paint,1,1))),None)
                    static=any(o.get('__type')=='TAGame.Loadout_TA' and any(p==product and s.numeric_instance_id(ident)==product for p,ident in zip(o.get('Products',[]),o.get('OnlineProducts128',[]))) for o in parsed['objects']) if not paint else False
                    if existing:ident=existing[0]
                    elif static:ident=product
                    elif record:ident=uuid.UUID(record['InstanceID']).int
                    else:
                        ident=uuid.uuid4().int;records.append(s.local_product_document(product,paint,ident,int(time.time())))
                chosen.append([slot,product,paint,f'{ident:032x}'])
            selections.append(chosen)
        stem=latest.stem[:-2] if latest.stem.endswith(('_1','_2')) else latest.stem
        active={'preset':preset,'profileStem':stem,'setIndex':set_index,'setName':target.get('LoadoutSetName',''),'selections':selections,'colorIds':color_ids}
        import save_profiles
        sources=[latest] if source else save_profiles.family_paths(latest)
        stages=[];committed=[];old_state={};state_stages=[];state_updates={root/'car-colors.txt':settings};registry_written=False;transaction=None;touched_loadouts={};snapshots={}
        if not slot_mode: state_updates[root/'car-preset-active.json'] = active
        try:
            for path in sources:
                recovery.require_closed();stat=path.stat();before=recovery.digest(path);stage=path.with_name(path.name+'.preset-'+uuid.uuid4().hex)
                if slot_mode and path == latest and before != request['expectedRevision']:
                    raise OSError('Your saved garage changed. Refresh the preset list and retry.')
                from nixwrap.save_file._validation import read_save
                snapshots[path]=read_save(path)
                stages.append((path,stage,before,stat));s.build_registered(path,[r for r in records if r.get('DeliveryPending') is not True],stage)
                staged_active = copy.deepcopy(active)
                if slot_mode:
                    if target_slot < 0:
                        staged_active['setIndex'] = slots.create_slot(stage, preset['name'])
                    else:
                        staged_parsed = s.parse_savedata(stage)
                        staged_refs = slots.profile(staged_parsed)[1]['LoadoutSets']
                        if target_slot >= len(staged_refs) or staged_parsed['objects'][staged_refs[target_slot]].get('LoadoutSetName') != target.get('LoadoutSetName'):
                            raise OSError('A rotating game save has a different preset list. Exit the game normally, refresh and retry.')
                        staged_active['setIndex'] = slots.replacement_set(staged_parsed, target_slot)[0]
                        slots.rename_slot(stage, staged_active['setIndex'], preset['name'] or target.get('LoadoutSetName', ''))
                    staged_active['setName'] = s.parse_savedata(stage)['objects'][staged_active['setIndex']]['LoadoutSetName']
                patch_loadout(stage,staged_active)
                if slot_mode:
                    import preset_recovery
                    touched_loadouts[preset_recovery.save_key(path)]=set(equipped_set(s.parse_savedata(stage),staged_active['setIndex'])[1]['Loadouts'])
            if slot_mode:
                # An explicit import replaces the target's remembered choices.
                # Otherwise a cleaned old decal can match this empty loadout's
                # fingerprint and be replayed on the following launch.
                ledger=root/'car-preset-session-slots.json'
                remembered=registry.update(ledger);retained=[]
                for record in remembered:
                    touched=touched_loadouts.get(record.get('save'))
                    if touched is None:retained.append(record);continue
                    remaining=[entry for entry in record['loadouts'] if entry.get('index') not in touched]
                    if remaining:retained.append({**record,'loadouts':remaining})
                if retained!=remembered:
                    state_updates[ledger]=retained
                    state_updates[Path(str(ledger)+'.bak')]=retained
                transaction=slots.begin_import(root,stages,state_updates,{r['InstanceID'] for r in records[len(old_records):]})
            # Durable local ownership precedes saving references to local IDs.
            def commit_registry(current):
                if current!=old_records:raise OSError('Local inventory changed during preset import. Please retry.')
                return records
            registry.update(root/'spawned-local-products.json',commit_registry);registry_written=True
            for path,value in state_updates.items():
                old_state[path]=path.read_bytes() if path.exists() else None
                temp=path.with_name(path.name+'.stage');state_stages.append(temp);temp.write_text(json.dumps(value),encoding='utf-8');os.replace(temp,path)
            for path,stage,before,stat in stages:
                backup=path.parent/'RocketSwap Backups'/(path.stem+'-preset-'+uuid.uuid4().hex+'.save');backup.parent.mkdir(exist_ok=True);shutil.copyfile(path,backup)
                recovery.require_closed()
                if recovery.digest(path)!=before or recovery.digest(backup)!=before or path.stat().st_mtime_ns!=stat.st_mtime_ns:
                    raise OSError('Your game save changed during preset import; it was preserved.')
                os.utime(stage,ns=(stat.st_atime_ns,stat.st_mtime_ns));applied=recovery.digest(stage)
                import save_recovery_targets as targets
                nonce=targets.record_mutation(root,path,records,snapshots[path],stage,backup,'garage-preset')
                recovery.require_closed();snapshots[path].revalidate()
                os.replace(stage,path);committed.append((path,backup,applied));targets.mark(root,path,nonce)
            if transaction:slots.finish_import(root,transaction)
        except Exception:
            if transaction:
                slots.recover_pending(root,selected_save=source)
                raise
            for path,backup,applied in reversed(committed):
                if recovery.digest(path)==applied:shutil.copy2(backup,path)
            for path,old in old_state.items():
                if old is None:path.unlink(missing_ok=True)
                else:path.write_bytes(old)
            if registry_written:
                new_ids={r['InstanceID'] for r in records[len(old_records):]}
                registry.update(root/'spawned-local-products.json',lambda current:[r for r in current if r.get('InstanceID') not in new_ids])
            raise
        finally:
            for _,stage,_,_ in stages:stage.unlink(missing_ok=True)
            for stage in state_stages:stage.unlink(missing_ok=True)
        if slot_mode:
            return {**slots.list_slots(latest), 'spawned':len(records)-len(old_records),
                    'importedSlot': len(refs) if target_slot < 0 else target_slot}
        return {'success':True,'spawned':len(records)-len(old_records)}
