import copy
import json
import os
from pathlib import Path
import struct
import hashlib
import tempfile
import unittest
from unittest.mock import patch

import spawn_item as s
import car_preset as car
import game_preset_slots as garage
import session_recovery as recovery

ROOT = Path(__file__).resolve().parents[2]
PALETTES = [[[f'{row * width + column:06X}' for column in range(width)] for row in range(7)]
            for width in (10, 10, 15)]


def prop(name, tag, payload, index=0, size=None):
    return s.write_ue3(name) + s.write_ue3(tag) + struct.pack('<ii', len(payload) if size is None else size, index) + payload


def fixture(path, legacy_paint=False, omitted_defaults=False):
    header = struct.pack('<I', s.OBJHEADER)
    none = s.write_ue3('None')
    profile = header + prop('LoadoutSets', 'ArrayProperty', struct.pack('<iii', 2, 1, 2)) + \
        prop('EquippedLoadoutSet', 'ObjectProperty', struct.pack('<i', 1)) + \
        prop('PlayerTitle', 'NameProperty', s.write_ue3('TestTitle')) + prop('Version', 'IntProperty', struct.pack('<i', 1)) + none
    def preset(name, first):
        return header + prop('LoadoutSetName', 'StrProperty', s.write_ue3(name)) + \
            prop('Loadouts', 'ObjectProperty', struct.pack('<i', first), 0) + \
            prop('Loadouts', 'ObjectProperty', struct.pack('<i', first + 1), 1) + \
            prop('UseCount', 'IntProperty', struct.pack('<i', 7)) + none
    products = [0] * 28
    for slot, item in {0:23, 2:360, 3:32, 7:270, 12:270}.items(): products[slot] = item
    loadout = dict(Products=products, OnlineProducts128=[dict(UpperBits=s.QWord(0), LowerBits=s.QWord(p)) for p in products],
                   TeamPaint=dict(__type='LoadoutTeamPaint', TeamFinishID=270, CustomFinishID=270, TeamColorID=0, CustomColorID=0))
    objects = [('TAGame.ProfileLoadoutSave_TA', profile), ('TAGame.LoadoutSet_TA', preset('First car', 3)),
               ('TAGame.LoadoutSet_TA', preset('Second car', 5))]
    def loadout_blob(team):
        if legacy_paint:return s.simple_blob({**loadout,'TeamPaint':{**loadout['TeamPaint'],'Team':team}})
        paint=prop('TeamFinishID','IntProperty',struct.pack('<i',270))+prop('CustomFinishID','IntProperty',struct.pack('<i',270))
        for name,value in [('Team',team),('TeamColorID',0),('CustomColorID',0)]:
            if not omitted_defaults or value:
                paint+=prop(name,'ByteProperty',s.write_ue3('None')+bytes([value]),size=1)
        paint+=none
        arrays=s.serialize_property_stream({k:v for k,v in loadout.items() if k!='TeamPaint'})[:-len(none)]
        return header+arrays+prop('TeamPaint','StructProperty',s.write_ue3('LoadoutTeamPaint')+paint,size=len(paint))+none
    objects += [('TAGame.Loadout_TA', loadout_blob(i%2)) for i in range(4)]
    objects.append(('TAGame.ProductsSave_TA', s.simple_blob(dict(OnlineProductInstanceIDs128=[], NewProductIDs128=[]))))
    data = bytearray(s.simple_blob(dict(OnlineProducts=[], Credits=12500, GameVolume=77)))
    table=[]
    for index, (kind, raw) in enumerate(objects):
        table.append((kind, len(data)+4, index)); data.extend(raw)
    car.write_envelope(path, bytearray(struct.pack('<IIiiii', 0xF005BA11, 0x7FFFFFFF, 1, 1, 1, len(data)+4)), data, table)


def game_paint_fields(path, slot):
    """Check engine tag/size contracts, which a dict-only roundtrip cannot see."""
    parsed=s.parse_savedata(path);ref=garage.profile(parsed)[1]['LoadoutSets'][slot]
    header,data,table=s.read_envelope(path);result=[]
    for index in parsed['objects'][ref]['Loadouts']:
        cursor=next(pos for _,pos,i in table if i==index)
        while True:
            name,at=s.read_ue3(data,cursor)
            if name=='None':raise AssertionError('Missing TeamPaint')
            tag,at=s.read_ue3(data,at);size=struct.unpack_from('<i',data,at)[0];start=at+8
            _,cursor=s._parse_value(data,start,tag,size)
            if name!='TeamPaint':continue
            assert tag=='StructProperty'
            kind,sub=s.read_ue3(data,start);assert kind=='LoadoutTeamPaint'
            assert size==cursor-sub, 'Struct size includes its type name; the engine rejects it'
            fields={}
            while True:
                key,at=s.read_ue3(data,sub)
                if key=='None':break
                field_tag,at=s.read_ue3(data,at);field_size=struct.unpack_from('<i',data,at)[0]
                value,sub=s._parse_value(data,at+8,field_tag,field_size)
                if key in ('Team','TeamColorID','CustomColorID'):
                    assert field_tag=='ByteProperty' and field_size==1, 'The engine ignores an int written into a byte field'
                    enum,_=s.read_ue3(data,at+8);assert enum=='None'
                if key in ('TeamFinishID','CustomFinishID'):assert field_tag=='IntProperty' and field_size==4
                fields[key]=value
            result.append(fields);break
    return result


class GamePresetSlots(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name); self.save=self.root/'player.save'; fixture(self.save)
        self.env=patch.dict(os.environ, LOCALAPPDATA=str(self.root)); self.env.start(); self.addCleanup(self.env.stop)
        self.guard=patch.object(recovery,'game_running',return_value=False); self.guard.start(); self.addCleanup(self.guard.stop)
        self.request=dict(palettes=PALETTES, catalog=str(ROOT/'assets/catalog/items.tsv'))

    def design(self):
        preset=car.capture(self.request,self.save)['preset']; preset['name']='Shared design'
        for i, team in enumerate(preset['teams']):
            team['primary']=('102030','F08010')[i]; team['secondary']=('FFFFFF','111111')[i]
            next(item for item in team['items'] if item[0]==0)[1:]=[4284,3]
        return preset

    def import_request(self, target=-1):
        return dict(self.request, preset=self.design(), targetSlot=target, expectedRevision=garage.list_slots(self.save)['revision'], replaceConfirmed=target>=0)

    def test_list_has_real_numbers_names_and_active_slot(self):
        result=garage.list_slots(self.save)
        self.assertEqual(result['slots'],[dict(slot=0,name='First car',active=True),dict(slot=1,name='Second car',active=False)])

    def test_append_keeps_both_existing_cars_and_active_selection(self):
        before=s.parse_savedata(self.save); request=self.import_request(-1)
        result=car.apply(request,self.save); after=s.parse_savedata(self.save)
        self.assertEqual(result['importedSlot'],2)
        self.assertEqual(after['objects'][0]['EquippedLoadoutSet'],before['objects'][0]['EquippedLoadoutSet'])
        for i in range(1,7): self.assertEqual(before['objects'][i],after['objects'][i])
        self.assertEqual(after['properties']['Credits'],12500)
        self.assertEqual(after['properties']['GameVolume'],77)
        self.assertFalse((self.root/'RocketSwapRS/car-preset-active.json').exists())
        exported=car.capture(dict(self.request,targetSlot=2),self.save)['preset']
        self.assertEqual(exported,request['preset'])

    def test_replace_only_chosen_slot_and_keep_selected_slot(self):
        before=s.parse_savedata(self.save); request=self.import_request(1)
        result=car.apply(request,self.save); after=s.parse_savedata(self.save)
        self.assertEqual(len(result['slots']),2)
        for i in (0,1,3,4): self.assertEqual(before['objects'][i],after['objects'][i])
        self.assertEqual(car.capture(dict(self.request,targetSlot=1),self.save)['preset'],request['preset'])

    def test_stale_revision_and_unconfirmed_replace_preserve_every_file(self):
        original=self.save.read_bytes()
        for changes in (dict(expectedRevision='stale'),dict(targetSlot=0,replaceConfirmed=False)):
            request=self.import_request(-1); request.update(changes)
            with self.assertRaises((OSError,ValueError)): car.apply(request,self.save)
            self.assertEqual(self.save.read_bytes(),original)
            self.assertFalse((self.root/'RocketSwapRS/car-colors.txt').exists())

    def test_new_slots_survive_session_cleanup_and_replay_without_auto_equip(self):
        car.apply(self.import_request(-1),self.save)
        expected=car.capture(dict(self.request,targetSlot=2),self.save)['preset']
        for _ in range(2):
            recovery.restore_session(self.save); recovery.prepare_session(self.save)
            self.assertEqual(len(garage.list_slots(self.save)['slots']),3)
            self.assertEqual(car.capture(dict(self.request,targetSlot=2),self.save)['preset'],expected)
            self.assertEqual(s.parse_savedata(self.save)['objects'][0]['EquippedLoadoutSet'],1)

    def remember_local_decal(self):
        preset=car.capture(dict(self.request,targetSlot=1),self.save)['preset']
        next(i for i in preset['teams'][0]['items'] if i[0]==1)[1]=4434
        next(i for i in preset['teams'][1]['items'] if i[0]==1)[1]=4434
        car.apply(dict(self.request,preset=preset,targetSlot=1,expectedRevision=garage.list_slots(self.save)['revision'],replaceConfirmed=True),self.save)
        recovery.restore_session(self.save)
        return car.capture(dict(self.request,targetSlot=1),self.save)['preset']

    def test_replacing_with_empty_decal_does_not_replay_the_previous_local_decal(self):
        cleared=self.remember_local_decal()
        self.assertTrue(all(next(i for i in team['items'] if i[0]==1)[1]==0 for team in cleared['teams']))
        root=self.root/'RocketSwapRS';self.assertTrue(json.loads((root/'car-preset-session-slots.json').read_text()))
        car.apply(dict(self.request,preset=cleared,targetSlot=1,expectedRevision=garage.list_slots(self.save)['revision'],replaceConfirmed=True),self.save)
        for _ in range(2):
            recovery.prepare_session(self.save)
            parsed=s.parse_savedata(self.save);ref=garage.profile(parsed)[1]['LoadoutSets'][1]
            for index in parsed['objects'][ref]['Loadouts']:
                self.assertEqual(parsed['objects'][index]['Products'][1],0)
                self.assertEqual(s.numeric_instance_id(parsed['objects'][index]['OnlineProducts128'][1]),0)
            recovery.restore_session(self.save)

    def test_explicit_import_forgets_only_the_target_loadouts(self):
        import preset_recovery
        cleared=self.remember_local_decal();root=self.root/'RocketSwapRS';ledger=root/'car-preset-session-slots.json'
        remembered=json.loads(ledger.read_text());other=copy.deepcopy(remembered[0]['loadouts'][0])
        other['index']=3;other['clean']=preset_recovery.fingerprint(s.parse_savedata(self.save)['objects'][3])
        remembered[0]['loadouts'].append(other);car.registry.update(ledger,lambda _:remembered)
        car.apply(dict(self.request,preset=cleared,targetSlot=1,expectedRevision=garage.list_slots(self.save)['revision'],replaceConfirmed=True),self.save)
        retained=json.loads(ledger.read_text())
        self.assertEqual(retained[0]['loadouts'],[other])
        self.assertEqual(json.loads(Path(str(ledger)+'.bak').read_text()),retained)
        recovery.prepare_session(self.save);parsed=s.parse_savedata(self.save)
        self.assertEqual(parsed['objects'][3]['Products'][1],4434)
        self.assertEqual(parsed['objects'][5]['Products'][1],0)

    def test_interrupted_explicit_clear_restores_the_prior_recovery_ledger(self):
        cleared=self.remember_local_decal();root=self.root/'RocketSwapRS'
        ledger=root/'car-preset-session-slots.json';backup=Path(str(ledger)+'.bak')
        original=self.save.read_bytes();old={p:p.read_bytes() for p in (ledger,backup)}
        request=dict(self.request,preset=cleared,targetSlot=1,expectedRevision=garage.list_slots(self.save)['revision'],replaceConfirmed=True)
        original_replace=os.replace
        class Interrupted(BaseException):pass
        def replace(source,target):
            if Path(target)==self.save:raise Interrupted()
            return original_replace(source,target)
        with patch.object(os,'replace',side_effect=replace),self.assertRaises(Interrupted):car.apply(request,self.save)
        self.assertEqual(json.loads(ledger.read_text()),[])
        self.assertTrue((root/'preset-slot-pending.json').exists())
        garage.recover_pending(root)
        self.assertEqual(self.save.read_bytes(),original)
        for path,raw in old.items():self.assertEqual(path.read_bytes(),raw)
        recovery.prepare_session(self.save)
        self.assertEqual(s.parse_savedata(self.save)['objects'][5]['Products'][1],4434)

    def test_save_changed_after_initial_revision_check_is_preserved(self):
        request=self.import_request(-1); load_palette=car.load_palette; changed=[]
        def external_change(root):
            garage.rename_slot(self.save,2,'Edited outside RocketSwap')
            changed.append(self.save.read_bytes())
            return load_palette(root)
        with patch.object(car,'load_palette',side_effect=external_change),self.assertRaisesRegex(OSError,'garage changed'):
            car.apply(request,self.save)
        self.assertEqual(self.save.read_bytes(),changed[0])
        self.assertFalse((self.root/'RocketSwapRS/car-colors.txt').exists())

    def test_replace_refuses_shared_loadouts_but_new_slot_is_independent(self):
        header,data,table=s.read_envelope(self.save)
        start,end,raw=garage._blob(data,table,2)
        raw=garage._patch(raw,{'Loadouts':[3,4]})
        self.assertEqual(len(raw),end-start)
        data[start:end]=raw;car.write_envelope(self.save,header,data,table)
        original=self.save.read_bytes()
        with self.assertRaisesRegex(ValueError,'shares car data'):
            car.apply(self.import_request(1),self.save)
        self.assertEqual(self.save.read_bytes(),original)
        result=car.apply(self.import_request(-1),self.save)
        self.assertEqual(result['importedSlot'],2)
        self.assertEqual(car.capture(dict(self.request,targetSlot=0),self.save)['preset']['name'],'First car')

    def test_invalid_layout_and_running_game_never_replace_source(self):
        original=self.save.read_bytes(); request=self.import_request(-1)
        with patch.object(recovery,'game_running',return_value=True),self.assertRaises(OSError):car.apply(request,self.save)
        self.assertEqual(self.save.read_bytes(),original)

    def test_unicode_name_and_two_appended_slots_keep_their_own_colors(self):
        request=self.import_request(-1);request['preset']['name']='Skyline Montréal 🚀'
        car.apply(request,self.save)
        first=car.capture(dict(self.request,targetSlot=2),self.save)['preset']
        request=self.import_request(-1);request['preset']['teams'][0]['primary']='ABCDEF'
        car.apply(request,self.save)
        self.assertEqual(car.capture(dict(self.request,targetSlot=2),self.save)['preset'],first)
        self.assertEqual(car.capture(dict(self.request,targetSlot=3),self.save)['preset'],request['preset'])

    def test_white_wave_colors_and_finishes_use_engine_byte_and_struct_contracts(self):
        request=self.import_request(-1)
        for team in request['preset']['teams']:
            team.update(primary='FFFFFF',secondary='FDFCFC')
            next(i for i in team['items'] if i[0]==7)[1]=4127
        car.apply(request,self.save)
        settings=car.load_palette(self.root/'RocketSwapRS')
        palettes=car.effective_palettes(PALETTES,settings)
        for team,fields in enumerate(game_paint_fields(self.save,2)):
            self.assertEqual(fields['Team'],team)
            self.assertEqual(palettes[team][fields['TeamColorID']],'FFFFFF')
            self.assertEqual(palettes[2][fields['CustomColorID']],'FDFCFC')
            self.assertEqual((fields['TeamFinishID'],fields['CustomFinishID']),(4127,270))

    def test_omitted_defaults_and_older_int_imports_are_written_as_game_bytes(self):
        for options in (dict(omitted_defaults=True),dict(legacy_paint=True)):
            fixture(self.save,**options)
            car.apply(self.import_request(1),self.save)
            for team,fields in enumerate(game_paint_fields(self.save,1)):
                self.assertEqual(fields['Team'],team)
                self.assertTrue(0<=fields['TeamColorID']<=255)

    def test_export_uses_saved_team_finishes_when_product_slots_are_stale(self):
        request=self.import_request(-1)
        for team in request['preset']['teams']:next(i for i in team['items'] if i[0]==7)[1]=4127
        car.apply(request,self.save)
        header,data,table=s.read_envelope(self.save)
        ref=garage.profile(s.parse_savedata(self.save))[1]['LoadoutSets'][2]
        for index in s.parse_savedata(self.save)['objects'][ref]['Loadouts']:
            start,end,raw=garage._blob(data,table,index)
            products=s.parse_savedata(self.save)['objects'][index]['Products'];products[7]=270
            updated=garage._patch(raw,{'Products':products});self.assertEqual(len(updated),len(raw));data[start:end]=updated
        car.write_envelope(self.save,header,data,table)
        exported=car.capture(dict(self.request,targetSlot=2),self.save)['preset']
        self.assertTrue(all(next(i for i in team['items'] if i[0]==7)[1]==4127 for team in exported['teams']))

    def test_color_ids_reuse_accessible_colors_and_never_wrap_past_a_byte(self):
        settings=dict(version=2,primaryRows=[['ABCDEF']*10]*32,secondaryRows=[['123456']*15]*32,primaryOverrides={},secondaryOverrides={})
        root=self.root/'RocketSwapRS';root.mkdir();(root/'car-colors.txt').write_text(json.dumps(settings))
        request=self.import_request(-1)
        for team in request['preset']['teams']:team.update(primary='ABCDEF',secondary='123456')
        car.apply(request,self.save)
        self.assertTrue(all(max(f['TeamColorID'],f['CustomColorID'])<256 for f in game_paint_fields(self.save,2)))
        request=self.import_request(-1);original=self.save.read_bytes();original_settings=(root/'car-colors.txt').read_bytes()
        with self.assertRaisesRegex(ValueError,'palette is full'):car.apply(request,self.save)
        self.assertEqual(self.save.read_bytes(),original);self.assertEqual((root/'car-colors.txt').read_bytes(),original_settings)
        settings['primaryRows']=settings['primaryRows'][:11];settings['secondaryRows']=settings['secondaryRows'][:11]
        (root/'car-colors.txt').write_text(json.dumps(settings));original_settings=(root/'car-colors.txt').read_bytes()
        with self.assertRaisesRegex(ValueError,'saved color ID limit'):car.apply(request,self.save)
        self.assertEqual(self.save.read_bytes(),original);self.assertEqual((root/'car-colors.txt').read_bytes(),original_settings)

    def simulate_interruption(self):
        other=self.root/'player_1.save';fixture(other)
        originals={path:path.read_bytes() for path in (self.save,other)}
        original_replace=os.replace
        class Interrupted(BaseException):pass
        count=0
        def replace(source,target):
            nonlocal count
            if Path(target).suffix=='.save':
                count+=1
                if count==2:raise Interrupted()
            return original_replace(source,target)
        request=self.import_request(-1)
        with patch.object(s,'locate_latest_save',return_value=self.save),patch.object(os,'replace',side_effect=replace):
            with self.assertRaises(Interrupted):car.apply(request)
        self.assertTrue((self.root/'RocketSwapRS/preset-slot-pending.json').exists())
        self.assertNotEqual(self.save.read_bytes(),originals[self.save])
        return originals

    def test_interrupted_multi_cache_import_restores_save_bytes_settings_and_new_items(self):
        originals=self.simulate_interruption()
        garage.recover_pending(self.root/'RocketSwapRS')
        for path,raw in originals.items():self.assertEqual(path.read_bytes(),raw)
        self.assertFalse((self.root/'RocketSwapRS/car-colors.txt').exists())
        self.assertFalse((self.root/'RocketSwapRS/preset-slot-pending.json').exists())
        self.assertEqual(json.loads((self.root/'RocketSwapRS/spawned-local-products.json').read_text()),[])

    def test_explicit_save_diagnostic_cannot_restore_another_files_pending_import(self):
        self.simulate_interruption();root=self.root/'RocketSwapRS'
        before={p:p.read_bytes() for p in (self.save,self.root/'player_1.save')}
        from nixwrap.save_file._validation import SaveProblem
        with self.assertRaises(SaveProblem) as caught:garage.recover_pending(root,selected_save=self.save)
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        for path,raw in before.items():self.assertEqual(path.read_bytes(),raw)
        self.assertTrue((root/'preset-slot-pending.json').exists())

    def test_interrupted_import_never_overwrites_an_external_save_change(self):
        originals=self.simulate_interruption();self.save.write_bytes(b'external save change')
        from nixwrap.save_file._validation import SaveProblem
        with self.assertRaises(SaveProblem) as caught:garage.recover_pending(self.root/'RocketSwapRS')
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        self.assertEqual(self.save.read_bytes(),b'external save change')
        self.assertEqual((self.root/'player_1.save').read_bytes(),originals[self.root/'player_1.save'])
        self.assertTrue((self.root/'RocketSwapRS/preset-slot-pending.json').exists())

    def test_corrupt_interrupted_backup_is_retained_without_writing_a_save(self):
        self.simulate_interruption();root=self.root/'RocketSwapRS'
        state=json.loads((root/'preset-slot-pending.json').read_text());Path(state['files'][0]['backup']).write_bytes(b'corrupt')
        live=self.save.read_bytes()
        from nixwrap.save_file._validation import SaveProblem
        with self.assertRaises(SaveProblem) as caught:garage.recover_pending(root)
        self.assertEqual(caught.exception.outcome,'recovery_pending')
        self.assertEqual(self.save.read_bytes(),live);self.assertTrue((root/'preset-slot-pending.json').exists())

    def test_retired_watcher_cannot_recover_a_newer_owners_import(self):
        self.simulate_interruption();root=self.root/'RocketSwapRS';live=self.save.read_bytes()
        (root/'session-owner.json').write_text(json.dumps(dict(token='new owner')))
        garage.recover_pending(root,'old owner')
        self.assertEqual(self.save.read_bytes(),live);self.assertTrue((root/'preset-slot-pending.json').exists())

    def test_old_auto_equip_marker_no_longer_reapplies_a_car(self):
        root=self.root/'RocketSwapRS';root.mkdir()
        (root/'car-preset-active.json').write_text('{"obsolete":"old auto-equip setting"}')
        original=self.save.read_bytes()
        self.assertEqual(recovery.prepare_session(self.save)['prepared'],0)
        self.assertEqual(self.save.read_bytes(),original)

    def test_game_preset_limit_refuses_an_extra_slot_without_writing(self):
        for number in range(48):garage.create_slot(self.save,f'Extra {number}')
        original=self.save.read_bytes()
        with self.assertRaisesRegex(ValueError,'50 presets'):garage.create_slot(self.save,'One too many')
        self.assertEqual(self.save.read_bytes(),original)

    def test_secondary_local_profile_is_ignored_in_favor_of_primary_profile(self):
        parsed = s.parse_savedata(self.save)
        p2_loadout = {'__type': 'TAGame.ProfileLoadoutSave_TA', 'LoadoutSets': [1], 'EquippedLoadoutSet': 1}
        p2_idx = len(parsed['objects'])
        parsed['objects'].append(p2_loadout)
        p1_profile_idx = len(parsed['objects'])
        parsed['objects'].append({'__type': 'TAGame.Profile_TA', 'ProfileName': 'Player 1', 'SaveObjects': [0]})
        p2_profile_idx = len(parsed['objects'])
        parsed['objects'].append({'__type': 'TAGame.Profile_TA', 'LocalId': 1, 'ProfileName': 'Player 2', 'SaveObjects': [p2_idx]})
        parsed['properties']['Profiles'] = [p2_profile_idx, p1_profile_idx]
        idx, value = garage.profile(parsed)
        self.assertEqual(idx, 0)
        self.assertEqual(value['LoadoutSets'], [1, 2])
        self.assertEqual(car.equipped_set(parsed)[0], 1)

    def test_profile_allows_existing_saves_with_more_than_50_presets(self):
        parsed = s.parse_savedata(self.save)
        refs = list(parsed['objects'][0]['LoadoutSets'])
        for n in range(53):
            ref = len(parsed['objects'])
            parsed['objects'].append({'__type': 'TAGame.LoadoutSet_TA', 'LoadoutSetName': f'Legacy {n}', 'Loadouts': [3, 4]})
            refs.append(ref)
        parsed['objects'][0]['LoadoutSets'] = refs
        parsed['objects'][0]['EquippedLoadoutSet'] = refs[-1]
        idx, value = garage.profile(parsed)
        self.assertEqual(idx, 0)
        self.assertEqual(len(value['LoadoutSets']), 55)

    def test_multiple_loadout_saves_without_profiles_table_are_still_rejected(self):
        parsed = s.parse_savedata(self.save)
        parsed['objects'].append({'__type': 'TAGame.ProfileLoadoutSave_TA', 'LoadoutSets': [1], 'EquippedLoadoutSet': 1})
        with self.assertRaisesRegex(ValueError, 'unsupported garage profile'):
            garage.profile(parsed)


if __name__=='__main__': unittest.main()
