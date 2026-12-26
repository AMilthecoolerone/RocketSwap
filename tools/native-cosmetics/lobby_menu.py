"""Restore ALL installed lobby backgrounds (all 32 EMainMenuBackground slots) and soften transitions.

Reuses the stock neutral scene/camera and postprocessing path for legacy BG and arena
packages, includes every arena's visual/audio streaming sublevels, enables a soft fill
skylight for dynamic CarPreview meshes so the car never renders black, clears NetIndex
on cloned Kismet/streaming nodes, and verifies full roundtrip.
"""
from dataclasses import replace
import struct
import hashlib
import rl_upk_editor as editor

EXTRA = {
    'MMBG_UtopiaSnow': (1, ('bg_utopiasnow',)),
    'MMBG_HauntedStation': (2, ('haunted_trainstation_p', 'haunted_trainstation_sfx')),
    'MMBG_Beach': (3, ('beach_p', 'beach_field', 'beach_oob', 'beach_fx', 'beach_cage', 'beach_oob2', 'beach_oobterrain', 'beach_sfx')),
    'MMBG_Beach_Night': (4, ('beach_night_p', 'beach_night_field', 'beach_night_oob', 'beach_night_fx', 'beach_night_cage', 'beach_night_oob2', 'beach_night_oobterrain', 'beach_night_sfx')),
    'MMBG_Halloween': (5, ('farm_hw_p', 'farm_hw_sfx')),
    'MMBG_China': (6, ('chn_stadium_p', 'chn_stadium_field', 'chn_stadium_oob', 'chn_stadium_vfx', 'chn_stadium_oob_mountains', 'chn_stadium_sfx')),
    'MMBG_ParkDay': (7, ('park_p', 'park_sfx')),
    'MMBG_Music': (8, ('music_p', 'music_field', 'music_oob', 'music_effects', 'music_sfx')),
    'MMBG_ThrowbackHockey': (9, ('throwbackhockey_p', 'throwbackhockey_field', 'throwbackhockey_oob', 'eurostadium_snow_sfx')),
    'MMBG_Circuit': (10, ('stadium_race_day_p', 'stadium_race_day_audio_map')),
    'MMBG_Outlaw': (11, ('outlaw_p', 'outlaw_sfx')),
    'MMBG_Arc': (12, ('arc_standard_p', 'arc_standard_field', 'arc_standard_sky', 'arc_standard_grass', 'arc_standard_fx', 'arc_sfx')),
    'MMBG_ParkSnowy': (13, ('bg_park_snowy',)),
    'MMBG_TokyoToon': (14, ('neotokyo_toon_p', 'neotokyo_buildings_s', 'neotokyo_lights_s', 'neotokyo_signs_s', 'neotokyo_toon_sfx')),
    'MMBG_UtopiaLux': (15, ('utopiastadium_lux_p', 'utopiastadium_lux_sfx')),
    'MMBG_Street': (16, ('street_p', 'street_sfx')),
    'MMBG_FireAndIce': (17, ('bg_fni_stadium',)),
    'MMBG_Oasis': (18, ('bg_outlaw_oasis', 'outlaw_oasis_fx_p', 'outlaw_oasis_oob', 'outlaw_oasis_sfx')),
    'MMBG_Vida': (19, ('bg_ff_dusk', 'ff_dusk_sfx')),
    'MMBG_TokyoHax': (20, ('bg_neotokyo_hax', 'neotokyo_hax_signs_off_p', 'neotokyo_hax_signs_p')),
    'MMBG_ParisSnowy': (32, ('eurostadium_snownight_p', 'eurostadium_snownight_sfx')),
}
# The daytime Forbidden Temple. New Year Branding puts it in a borrowed slot (live_lobby.py).
DAY_TEMPLE = ('chn_stadium_day_p', 'chn_stadium_day_field', 'chn_stadium_day_oob', 'chn_stadium_day_vfx', 'chn_stadium_day_mountains', 'chn_stadium_day_sfx')
ISOLATED_LOBBY_MAPS = (
    'beach_p',
    'beach_night_p',
    'farm_hw_p',
    'chn_stadium_p',
    'park_p',
    'music_p',
    'stadium_race_day_p',
    'outlaw_p',
    'arc_standard_p',
    'neotokyo_toon_p',
    'utopiastadium_lux_p',
    'street_p',
    'eurostadium_snownight_p',
)
STOCK='391894eb19637aaa2e134ee50ccbff58553ccb639472a1771b178ccd411c5493'
SUPPORTED={
    STOCK,
    '685663aca35d41941d4dda6cde7939b9b1eee8b8ab6e9d19ceb36933bebc45c4',
    '10545a484683bd2a3036c9978496e75c9608570ad89b33fa34fb103d0e25aeab',
    'b1f7cad680d91238dfee079709d5e99c00db89ba721d05d4fba83ec6b2c1fc46',
}
REQUIRED_EXPORTS={
    1048:'Sequence',
    1423:'WorldInfo',
    2884:'LevelStreamingKismet',
    2972:'SeqAct_CameraFade',
    3204:'SeqAct_MultiLevelStreaming',
    3284:'SeqAct_CameraFade',
    3286:'SeqAct_MultiLevelStreaming',
    3289:'SeqAct_MultiLevelStreaming',
    3290:'SeqAct_SetInt',
    3699:'SeqAct_MainMenuSwitch_TA',
    4029:'SeqAct_MainMenuSwitch_TA',
    4246:'SeqAct_MultiLevelStreaming',
    4318:'SkyLightComponent',
}


def is_supported_package(p):
    for idx, expected_cls in REQUIRED_EXPORTS.items():
        if idx > len(p.exports) or p.export_class_name(p.exports[idx - 1]) != expected_cls:
            return False
    return True


def is_supported_file(source, keys):
    import tempfile
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    if digest in SUPPORTED:
        return True
    try:
        provider = editor.DecryptionProvider(str(keys))
        with tempfile.TemporaryDirectory(prefix='lobby-check-') as tmp:
            plain = source.parent / '.unused'
            plain = editor.Path(tmp) / 'menu.plain'
            editor.unpack_package(str(source), str(plain), provider)
            p = editor.parse_decrypted_package(plain)
            return is_supported_package(p)
    except Exception:
        return False


# In a match the standard Forbidden Temple is darkened by its own color filter (CHN_v2_PP).
# The menu shows added arenas with a plain bright one, so the sunset looked like daytime.
# These are that filter's settings; the map itself is not changed.
SUNSET_FILTER_DONORS = {3708: 'SeqAct_SetPostProcess_TA', 3712: 'SeqAct_SetPostProcess_TA',
                        4232: 'AmbientOcclusionEffect', 4243: 'PostProcessChain', 4261: 'UberPostProcessEffect'}
SUNSET_GRADE = dict(SceneShadows=(.05, .1, -.1), SceneHighLights=(1., 1.1, 1.), SceneMidTones=(1.2, 1.2, 1.2),
                    SceneDesaturation=.15, bScaleEffectsWithViewSize=True, BloomWeightSmall=1., BloomWeightLarge=1.,
                    MotionBlurAmount=.05, FalloffExponent=1., BlurKernelSize=0., MaxNearBlurAmount=0.,
                    MaxFarBlurAmount=.99, FocusInnerRadius=6000., FocusDistance=60000.)
SUNSET_SHADING = dict(OcclusionPower=16., OcclusionScale=8., OcclusionBias=.5, bAngleBasedSSAO=True, OcclusionQuality='AO_Low')
SUNSET_NAMES = (*SUNSET_GRADE, *SUNSET_SHADING, 'AO_Low', 'EAmbientOcclusionQuality', 'Vector',
                'FloatProperty', 'BoolProperty', 'ByteProperty', 'StructProperty', 'None')


def has_sunset_filter(p):
    return all(i <= len(p.exports) and p.export_class_name(p.exports[i - 1]) == name for i, name in SUNSET_FILTER_DONORS.items())


def day_temple_installed(cooked):
    return all((cooked / (lvl + '.upk')).is_file() for lvl in DAY_TEMPLE)


def lobby_maps(day_slot=''):
    return {**EXTRA, day_slot: (EXTRA[day_slot][0], DAY_TEMPLE)} if day_slot else EXTRA


def _resolved_levels(lvls, isolated_aliases):
    if not isolated_aliases:
        return lvls
    return tuple(isolated_aliases.get(lvl, lvl) for lvl in lvls)


def _ensure_names(p, level_names):
    names = list(p.names)
    existing = {n.name for n in names}
    added = False
    for name in level_names:
        if name not in existing:
            editor._ensure_name_entry(names, name)
            existing.add(name)
            added = True
    if not added:
        return p, False
    rebuilt = editor._replace_header_tables(p, names, list(p.imports))
    return editor.parse_decrypted_package_bytes(p.file_path, rebuilt), True


def changes(p, cooked, isolated_aliases=None, day_slot=''):
    names = {n.name: i for i, n in enumerate(p.names)}
    edits = {}
    def raw(i): return edits.get(i, p.object_data(p.exports[i - 1]))
    def props(data, at=4):
        end, items, ok = editor._try_parse_property_stream(p, data, at)
        if not ok: raise ValueError('Unsupported lobby graph properties')
        return end, {v.name: v for v in items}
    def array(data, prop):
        d = data[prop.value_offset:prop.value_offset + prop.size]; at = 4; items = []
        for _ in range(struct.unpack_from('<i', d)[0]):
            end, vs = props(d, at); items.append((at, end, vs)); at = end
        if at != len(d): raise ValueError('Unsupported lobby graph array')
        return d, items
    def setprop(data, key, value, offset=4):
        _, vs = props(data, offset); v = vs[key]; out = bytearray(data)
        out[v.value_offset:v.value_offset + v.size] = value
        struct.pack_into('<i', out, v.tag_offset + 16, len(value))
        return bytes(out)
    def fname(n): return struct.pack('<ii', names[n], 0)
    def boolean(data, key, on):
        end, vs = props(data)
        if key in vs:
            out = bytearray(data); out[vs[key].tag_offset + 24] = int(on); return bytes(out)
        return data[:end - 8] + fname(key) + fname('BoolProperty') + struct.pack('<iiB', 0, 0, on) + data[end - 8:]

    # Build active map list from installed packages so a missing optional map never blocks launch.
    streams = {}
    for i, x in enumerate(p.exports, 1):
        if p.export_class_name(x) == 'LevelStreamingKismet':
            _, vs = props(raw(i)); streams[vs['PackageName'].value] = i

    installed_extra = {}
    missing_streams = []
    for mmbg, (slot, raw_lvls) in lobby_maps(day_slot).items():
        lvls = _resolved_levels(raw_lvls, isolated_aliases)
        if all((cooked / (lvl + '.upk')).is_file() for lvl in lvls):
            installed_extra[mmbg] = (slot, lvls)
            for lvl in lvls:
                if lvl not in streams and lvl not in missing_streams:
                    missing_streams.append(lvl)

    sunset_filter = bool(day_slot) and 'MMBG_China' in installed_extra and has_sunset_filter(p)
    needed_slots = len(installed_extra) * 3 + len(missing_streams) + (5 if sunset_filter else 0)
    free = []
    live = [p.object_data(x) for x in p.exports if x.serial_size]
    for i, x in enumerate(p.exports, 1):
        if x.serial_size or x.class_index or x.super_index or x.outer_index or x.archetype_index or x.object_flags or x.net_objects or p.resolve_name(x.object_name) != 'None':
            continue
        pattern = struct.pack('<i', i)
        if any(pattern in d for d in live): continue
        free.append(i)
        if len(free) == needed_slots: break
    if len(free) != needed_slots: raise ValueError('No safe lobby graph records')

    added = []
    def clone(source, sequence=True):
        i = free.pop(); donor = p.exports[source - 1]
        p.exports[i - 1] = replace(donor, table_index=i - 1,
            object_name=editor.FNameRef(donor.object_name.name_index, 1000 + i),
            net_objects=[], export_flags=0)
        # Clear NetIndex to -1 so cloned Kismet/LevelStreaming nodes never log duplicate NetIndex.
        cloned_raw = bytearray(raw(source))
        struct.pack_into('<i', cloned_raw, 0, -1)
        edits[i] = bytes(cloned_raw)
        if sequence: added.append(i)
        return i

    def output(i, slot, target):
        data = raw(i); _, vs = props(data); d, items = array(data, vs['OutputLinks'])
        donor = raw(3290); _, dp = props(donor); dd, di = array(donor, dp['OutputLinks']); link = di[0][2]['Links']
        template = bytearray(dd[link.value_offset:link.value_offset + link.size]); _, lp = props(template, 4)
        struct.pack_into('<i', template, lp['LinkedOp'].value_offset, target)
        # Extend OutputLinks if slot == len(items) (e.g. slot 32 for MMBG_ParisSnowy).
        if slot >= len(items):
            a0, b0, _ = items[-1]
            extra_elem = bytes(d[a0:b0])
            updated = bytearray(d)
            while len(items) <= slot:
                updated += extra_elem
                struct.pack_into('<i', updated, 0, len(items) + 1)
                data = setprop(data, 'OutputLinks', bytes(updated))
                _, vs = props(data); d, items = array(data, vs['OutputLinks'])
                updated = bytearray(d)
        v = items[slot][2]['Links']; updated = bytearray(d)
        updated[v.value_offset:v.value_offset + v.size] = template
        struct.pack_into('<i', updated, v.tag_offset + 16, len(template))
        edits[i] = setprop(data, 'OutputLinks', bytes(updated))

    def levels(i, selected):
        data = raw(i); _, vs = props(data); d, items = array(data, vs['Levels'])
        a, b, v = items[0]; template = d[a:b]; chunks = []
        for name in selected:
            item = bytearray(template); ref = v['LevelName']
            struct.pack_into('<ii', item, ref.value_offset - a, names[name], 0); chunks.append(item)
        edits[i] = setprop(data, 'Levels', struct.pack('<i', len(chunks)) + b''.join(chunks))

    registered = []
    for name in missing_streams:
        i = clone(2884, False); edits[i] = setprop(raw(i), 'PackageName', fname(name)); registered.append(i)
    if registered:
        data = raw(1423); _, vs = props(data, 26); v = vs['StreamingLevels']
        values = data[v.value_offset:v.value_offset + v.size]; count = struct.unpack_from('<i', values)[0]
        edits[1423] = setprop(data, 'StreamingLevels',
                              struct.pack('<i', count + len(registered)) + values[4:] +
                              struct.pack('<' + 'i' * len(registered), *registered), 26)
        _, unload = props(raw(3289)); d, items = array(raw(3289), unload['Levels'])
        existing = [p.resolve_name(editor.FNameRef(*struct.unpack_from('<ii', d, v['LevelName'].value_offset))) for _, _, v in items]
        levels(3289, existing + missing_streams)

    def settings(values):
        out = b'\xff\xff\xff\xff'
        for key, value in values.items():
            if isinstance(value, bool): out += fname(key) + fname('BoolProperty') + struct.pack('<iiB', 0, 0, value)
            elif isinstance(value, float): out += fname(key) + fname('FloatProperty') + struct.pack('<iif', 4, 0, value)
            elif isinstance(value, str): out += fname(key) + fname('ByteProperty') + struct.pack('<ii', 8, 0) + fname('EAmbientOcclusionQuality') + fname(value)
            else: out += fname(key) + fname('StructProperty') + struct.pack('<ii', 12, 0) + fname('Vector') + struct.pack('<3f', *value)
        return out + fname('None')

    def own_filter():
        """The Forbidden Temple's filter as a separate object next to a filter the menu already owns."""
        def part(source, outer=None):
            i = clone(source, False); donor = p.exports[source - 1]
            p.exports[i - 1] = replace(p.exports[i - 1], export_flags=donor.export_flags,
                                       outer_index=donor.outer_index if outer is None else outer)
            return i
        chain = part(4243); shading = part(4232, chain); grade = part(4261, chain)
        edits[shading] = settings(SUNSET_SHADING); edits[grade] = settings(SUNSET_GRADE)
        edits[chain] = setprop(raw(chain), 'Effects', struct.pack('<iii', 2, shading, grade))
        return chain

    for mmbg, (slot, selected) in installed_extra.items():
        scene = clone(3290); visible = clone(3286); initial = clone(3204)
        levels(visible, selected); levels(initial, selected)
        if sunset_filter and mmbg == 'MMBG_China':
            chain = own_filter()
            for loader, plain_filter in ((visible, 3712), (initial, 3708)):
                action = clone(plain_filter)
                edits[action] = setprop(raw(action), 'Chains', struct.pack('<ii', 1, chain))
                output(loader, 0, action)
        output(scene, 0, visible); output(3699, slot, scene); output(4029, slot, initial)

    output(4029, 25, 4246)
    data = raw(1048); _, vs = props(data); v = vs['SequenceObjects']
    values = data[v.value_offset:v.value_offset + v.size]; count = struct.unpack_from('<i', values)[0]
    edits[1048] = setprop(data, 'SequenceObjects',
                          struct.pack('<i', count + len(added)) + values[4:] +
                          struct.pack('<' + 'i' * len(added), *added))
    for i in [3286, 3289, 3204, 3353, 4097, 4100, 4098, 4152, 4153, 4194, 4195, 4196, 4197, 4246, 4303, 4304, 4366, 4367, 4408, 4409, 4410, 4484, 4540, 4541] + added:
        if p.export_class_name(p.exports[i - 1]) == 'SeqAct_MultiLevelStreaming':
            edits[i] = boolean(raw(i), 'bShouldBlockOnLoad', False)
    for i, duration in ((2972, .3), (3284, .4)):
        data = raw(i); end, vs = props(data)
        if 'FadeTime' in vs: edits[i] = setprop(data, 'FadeTime', struct.pack('<f', duration))
        else: edits[i] = data[:end - 8] + fname('FadeTime') + fname('FloatProperty') + struct.pack('<iif', 4, 0, duration) + data[end - 8:]

    # Enable Dynamic + CompositeDynamic on MENU_Main_p's built-in SkyLight__LC_2 (export 4318,
    # Brightness=0.5) so CarPreviewActor_TA always has ambient fill light and never renders black
    # when an arena background lacks its own dynamic SkyLightComponent (e.g. music_p / night maps).
    sky_idx = 4318
    if sky_idx <= len(p.exports) and p.export_class_name(p.exports[sky_idx - 1]) == 'SkyLightComponent':
        sky_raw = bytearray(raw(sky_idx))
        sky_props = {f.name: f for f in editor.parse_serialized_properties(p, p.exports[sky_idx - 1], None)}
        lc_prop = sky_props.get('LightingChannels')
        if lc_prop is not None:
            lc_slice = bytes(sky_raw[lc_prop.value_offset:lc_prop.value_offset + lc_prop.size])
            _, lc_items, lc_ok = editor._try_parse_property_stream(p, lc_slice, 0)
            if lc_ok:
                for it in lc_items:
                    if it.name in ('Dynamic', 'CompositeDynamic') and it.tag_type == 'BoolProperty':
                        sky_raw[lc_prop.value_offset + it.tag_offset + 24] = 1
                edits[sky_idx] = bytes(sky_raw)

    return edits


def build(source, target, keys, work, isolated_aliases=None, day_slot=''):
    original = hashlib.sha256(source.read_bytes()).hexdigest()
    import native_avatar as avatar
    provider = editor.DecryptionProvider(str(keys)); plain = work / 'lobby-menu.plain'
    editor.unpack_package(str(source), str(plain), provider); p = editor.parse_decrypted_package(plain)
    if original not in SUPPORTED and not is_supported_package(p):
        raise ValueError('Unsupported lobby menu revision')
    all_needed_names = [lvl for _, raw_lvls in lobby_maps(day_slot).values() for lvl in _resolved_levels(raw_lvls, isolated_aliases) if (source.parent / (lvl + '.upk')).is_file()]
    if day_slot and has_sunset_filter(p): all_needed_names += SUNSET_NAMES
    p, grew = _ensure_names(p, all_needed_names)
    edits = changes(p, source.parent, isolated_aliases=isolated_aliases, day_slot=day_slot); data = bytearray(p.file_bytes)
    for i, body in edits.items():
        x = p.exports[i - 1]; x.serial_offset = len(data); x.serial_size = len(body); data += body
    table = b''.join(editor.serialize_export_entry(x, p.summary) for x in p.exports)
    if len(table) != p.summary.depends_offset - p.summary.export_offset: raise ValueError('Lobby loader table changed size')
    data[p.summary.export_offset:p.summary.depends_offset] = table
    if grew:
        editor.build_reencrypted_package(source, bytes(data), provider, target)
        from map_merge import _stock_header_layout
        _stock_header_layout(source, target, provider)
    else:
        avatar.write_package(source, target, data, provider)
    check = work / 'lobby-menu.checked'
    editor.unpack_package(str(target), str(check), provider)
    start = p.summary.name_offset if grew else 0
    if check.read_bytes()[start:] != bytes(data)[start:]: raise ValueError('Lobby menu roundtrip failed')
    return dict(original=original, applied=avatar.digest(target))
