"""One-shot native menu switch; no tick hook, travel, or memory scanning.

The existing shell string function retains its stock body for ordinary inputs.
Only exact reserved commands can write the UIConfig singleton. Its native
change delegate drives the stock scene/streaming graph, including on returning
from a match. Build identity is checked by the shared appearance package owner.
"""
import hashlib
import struct
from underglow_package import Code, Script, bytes_code, ref, integer, call, native, context, value

ABI = 'RocketSwap.Lobby.v1'
FREEPLAY_ABI = 'RocketSwap.Freeplay.v1:'
FREEPLAY_ARENAS = (
    'Labs_Underpass_P',
    'Labs_Utopia_P',
    'Labs_Cosmic_V4_P',
    'Labs_DoubleGoal_V2_P',
    'Labs_CirclePillars_P',
    'Labs_Octagon_02_P',
    'Labs_Corridor_P',
    'Labs_Basin_P',
    'Labs_Galleon_P',
    'Labs_Galleon_Mast_P',
    'Labs_Holyfield_P',
    'Labs_PillarGlass_P',
    'Labs_PillarHeat_P',
    'Labs_PillarWings_P',
    'Labs_Octagon_B2B_02_P',
    'Labs_4v4_Arena15_Blackout_P',
    'Labs_4v4_Arena15_EuroStadium_Night_P',
    'Labs_4v4_Arena15_Retro_P',
)
ARENAS = (
    'MMBG_UtopiaSnow', 'MMBG_HauntedStation', 'MMBG_Beach', 'MMBG_Beach_Night',
    'MMBG_Halloween', 'MMBG_China', 'MMBG_ParkDay', 'MMBG_Music',
    'MMBG_ThrowbackHockey', 'MMBG_Circuit', 'MMBG_Outlaw', 'MMBG_Arc',
    'MMBG_ParkSnowy', 'MMBG_TokyoToon', 'MMBG_UtopiaLux', 'MMBG_Street',
    'MMBG_FireAndIce', 'MMBG_Oasis', 'MMBG_Vida', 'MMBG_TokyoHax',
    'MMBG_EuroDusk', 'MMBG_AquaGrass', 'MMBG_BeachNightGrass', 'MMBG_Woods',
    'MMBG_WoodsNight', 'MMBG_TokyoArcade', 'MMBG_FutureUtopia', 'MMBG_Anniversary',
    'MMBG_Mall', 'MMBG_Paris', 'MMBG_FuturaNight', 'MMBG_ParisSnowy',
)
FUNCTION_HASH = 'cb45d5491d6cce069c69c58ff285953800b3fcddaf5675e5fdf7d36dd8ae4651'
SUPPORTED_FUNCTION_HASHES = frozenset({
    FUNCTION_HASH,
    'ae397826c4f80c81ef78d1a51b4c5e72dbe270ba4d3d83e42a5c330dadb00e9b',
    '8b327a5ea5ba10aa565f4205fd964be9218d6d32e0b69c1af140cae651b733e2',
})


SEASONAL_CHRISTMAS_ARENA = 'MMBG_UtopiaSnow'
SEASONAL_NEW_YEAR_ARENA = 'MMBG_China'


# Keep both date ranges in step with HolidayEvent.h and NewYear.h.
def is_christmas_season(now):
    return now.month == 12 and now.day <= 25


def is_new_year_season(now):
    return (now.month == 12 and now.day >= 26) or (now.month == 1 and now.day <= 2)


# The player's Forbidden Temple choice, in step with TempleLobby in HolidayEvent.h.
TEMPLE_DAY, TEMPLE_NIGHT, TEMPLE_REAL_TIME = range(3)


# The game has one Forbidden Temple slot, which shows the night map. During New Year's
# Intro + Lobby the day map borrows the first of these that is not the player's own lobby,
# so both maps are ready and the choice can change while the game is open.
DAY_TEMPLE_SLOTS = ('MMBG_Halloween', 'MMBG_HauntedStation')


def day_temple_session(root, now=None):
    """What the menu preparation records for this game session, or {} without the New Year lobby.

    Real time follows the clock at launch: day from 7:00 to 16:59, night otherwise.
    """
    from datetime import datetime
    now = datetime.now() if now is None else now
    arena, had_lobby = _seasonal_lobby(root, now)
    if arena != SEASONAL_NEW_YEAR_ARENA: return {}
    saved = _saved_lobby(root, had_lobby)
    return dict(dayTempleSlot=next(slot for slot in DAY_TEMPLE_SLOTS if slot != saved), dayTime=7 <= now.hour < 17)


def _prepared_day_temple(root):
    """(slot, launched in daytime) for the running game; ('', False) when its menu has no day map."""
    import json
    try:
        session = json.loads((root / 'NativeUnderglow/session.json').read_text('utf-8'))
        slot = session.get('dayTempleSlot')
        return (slot, session.get('dayTime') is True) if slot in DAY_TEMPLE_SLOTS else ('', False)
    except (OSError, ValueError, AttributeError):
        return '', False


def _wants_day_temple(root, day_time):
    import json
    try:
        choice = json.loads((root / 'christmas-branding.json').read_text('utf-8')).get('newYearLobby', TEMPLE_REAL_TIME)
    except (OSError, ValueError, AttributeError):
        return False
    return day_time if choice == TEMPLE_REAL_TIME else choice == TEMPLE_DAY


def _seasonal_lobby(root, now=None):
    """Returns (arena or '', had_lobby) from christmas-branding.json."""
    import json
    from datetime import datetime
    now = datetime.now() if now is None else now
    try:
        path = root / 'christmas-branding.json'
        if not path.exists() or path.stat().st_size > 65536:
            return '', False
        data = json.loads(path.read_text('utf-8'))
        if not isinstance(data, dict):
            return '', False
        had_lobby = bool(data.get('hadLobby', False))
        if data.get('newYearMode', 0) == 2 and is_new_year_season(now):
            return SEASONAL_NEW_YEAR_ARENA, had_lobby
        if data.get('mode', 0) == 2 and (is_christmas_season(now) or data.get('enabledOffSeason', False)):
            return SEASONAL_CHRISTMAS_ARENA, had_lobby
        return '', had_lobby
    except (OSError, ValueError, KeyError, TypeError):
        return '', False


def wire(root, now=None):
    """A missing/malformed config is not a request to reset an open lobby.

    When the user opts into Christmas or New Year Branding ("Intro branding + Lobby"),
    that season's arena takes priority over saved lobby settings until switched to
    Intro only / Off (or auto-reverted when the season ends).
    """
    seasonal_arena, had_seasonal_lobby = _seasonal_lobby(root, now)
    day_slot, day_time = _prepared_day_temple(root)
    if seasonal_arena == SEASONAL_NEW_YEAR_ARENA and day_slot and _wants_day_temple(root, day_time):
        return day_slot
    if seasonal_arena:
        return seasonal_arena
    arena = _saved_lobby(root, had_seasonal_lobby)
    # A borrowed slot shows its own arena again after the next launch.
    return '' if day_slot and arena == day_slot else arena


def _saved_lobby(root, had_seasonal_lobby):
    import json
    try:
        path = root / 'Profiles/lobby.json'
        separate = path.exists()
        if not separate:
            path = root / 'title-swaps.json'
            if not path.exists():
                return 'MMBG_Default' if had_seasonal_lobby else ''
        if path.stat().st_size > 2 * 1024 * 1024: return ''
        config = json.loads(path.read_text('utf-8'))
        if not isinstance(config, dict): return ''
        if not separate:
            if 'MainMenuBackground' not in config:
                return 'MMBG_Default' if had_seasonal_lobby else ''
            config = config['MainMenuBackground']
        if not isinstance(config, dict): return ''
        if not isinstance(config.get('Enabled'), bool): return ''
        arena = config.get('ID') if config['Enabled'] else 'MMBG_Default'
        return arena if arena in ARENAS or arena == 'MMBG_Default' else ''
    except (OSError, ValueError, KeyError, TypeError):
        return ''


def build_command_script(p):
    paths = {p.resolve_object_path(i): i for i in range(1, len(p.exports)+1)}
    paths.update({p.resolve_object_path(-i): -i for i in range(1, len(p.imports)+1)})
    names = {n.name:i for i,n in enumerate(p.names)}
    def symbol(name):
        if name not in paths: raise ValueError('Missing live lobby symbol: '+name)
        return paths[name]
    def text(s): return bytes_code(b'\x1f'+s.encode('ascii')+b'\0')
    index = symbol('GFxShell_TA.ReplaceHtmlEntities')
    raw = p.object_data(p.exports[index-1])
    if hashlib.sha256(raw).hexdigest() not in (SUPPORTED_FUNCTION_HASHES | {FUNCTION_HASH}):
        raise ValueError('Unsupported live lobby shell function')
    enum = p.object_data(p.exports[symbol('_Types_TA.EMainMenuBackground')-1])
    import rl_upk_editor as editor
    count = struct.unpack_from('<i', enum, 16)[0]
    if len(enum) != 20+count*8: raise ValueError('Unsupported lobby enum')
    ids = [p.resolve_name(editor.FNameRef(*struct.unpack_from('<ii', enum, 20+i*8))) for i in range(count)]
    argument = ref(0x2b, symbol('GFxShell_TA.ReplaceHtmlEntities.Text'))
    owner = call(symbol('Core.Object.GetSingleton'), ref(0x20, symbol('UIConfig_TA')))
    world = call(symbol('Engine.WorldInfo.GetWorldInfo'))
    game = value(context(world, ref(1, symbol('Engine.WorldInfo.Game')), symbol('Engine.WorldInfo.Game')))
    menu = ref(0x2e, symbol('GameInfo_GFxMenu_TA'))+game
    prop = symbol('UIConfig_TA.MainMenuBG')
    field = value(context(owner, ref(1, prop), prop))
    delegate = symbol('UIConfig_TA.__MainMenuBG__ChangeNotify')
    # Same DelegateFunction layout as the stock GFxShell modal events.
    broadcast = (bytes_code(b'\x42\x00')+Code(struct.pack('<i', delegate), 8)+
                 bytes_code(struct.pack('<ii', names['__MainMenuBG__ChangeNotifyFunc'], 0)+b'\x16'))
    NAME_ABI = 'RocketSwap.Name.v1:'
    script = Script()
    script.unless(native(0xcc, native(0x80, argument, integer(len(NAME_ABI))), text(NAME_ABI)), 'freeplay_cmd')
    new_name = native(0xd0, argument, integer(len(NAME_ABI)), integer(64))
    online_game = call(symbol('Core.Object.GetSingleton'), ref(0x20, symbol('ProjectX.OnlineGame_X')))
    script.unless(native(0xce, online_game, bytes_code(b'\x2a')), 'name_missing')
    primary_player = value(context(
        online_game,
        call(symbol('ProjectX.OnlineGame_X.GetPrimaryPlayer')),
        symbol('ProjectX.OnlineGame_X.GetPrimaryPlayer.ReturnValue'),
    ))
    script.unless(native(0xce, primary_player, bytes_code(b'\x2a')), 'name_missing')
    script.add(value(context(primary_player, call(symbol('ProjectX.OnlinePlayer_X.SetPlayerName'), new_name))))
    script.add(bytes_code(b'\x04') + text(NAME_ABI + 'ok'))
    script.mark('name_missing')
    script.add(bytes_code(b'\x04') + text(NAME_ABI + 'unavailable'))

    script.mark('freeplay_cmd')
    script.unless(native(0xcc, native(0x80, argument, integer(len(FREEPLAY_ABI))), text(FREEPLAY_ABI)), 'lobby_cmd')
    datastore = ref(0x01, symbol('ProjectX.GFxShell_X.DataStore'))
    script.unless(native(0xce, datastore, bytes_code(b'\x2a')), 'freeplay_missing')
    training_class = symbol('GFxData_Training_TA')
    get_training = value(context(
        datastore,
        call(symbol('ProjectX.GFxDataStore_X.CreateObject'), ref(0x20, training_class),
             bytes_code(b'\x48'), bytes_code(b'\x48')),
        symbol('ProjectX.GFxDataStore_X.CreateObject.ReturnValue'),
    ))
    training = ref(0x2e, training_class) + get_training
    script.unless(native(0xce, training, bytes_code(b'\x2a')), 'freeplay_missing')
    script.unless(native(0xcc, argument, text(FREEPLAY_ABI + 'probe')), 'freeplay_arenas')
    script.add(bytes_code(b'\x04') + text(FREEPLAY_ABI))
    script.mark('freeplay_arenas')
    play_freeplay_fn = symbol('GFxData_Training_TA.PlayFreeplayMap')
    matched_arenas = [(idx, arena) for idx, arena in enumerate(FREEPLAY_ARENAS) if arena in names]
    for pos, (idx, arena) in enumerate(matched_arenas):
        next_label = f'freeplay_next_{idx}'
        script.unless(native(0xcc, argument, text(FREEPLAY_ABI + arena)), next_label)
        map_name = bytes_code(b'\x21' + struct.pack('<ii', names[arena], 0))
        script.add(value(context(training, call(play_freeplay_fn, map_name, integer(0)))))
        script.add(bytes_code(b'\x04') + text(FREEPLAY_ABI + 'ok:' + arena))
        script.mark(next_label)
    script.jump('stock')
    script.mark('freeplay_missing')
    script.add(bytes_code(b'\x04') + text(FREEPLAY_ABI + 'unavailable'))

    script.mark('lobby_cmd')
    script.unless(native(0xcc, native(0x80, argument, integer(len(ABI)+1)), text(ABI+':')), 'stock')
    script.unless(native(0xcc, argument, text(ABI+':probe')), 'commands')
    script.add(bytes_code(b'\x04')+text(ABI))
    script.mark('commands')
    if 'MMBG_Default' not in ids: raise ValueError('Missing lobby enum: MMBG_Default')
    supported_arenas = tuple(a for a in ARENAS if a in ids)
    if not supported_arenas: raise ValueError('No supported lobby arenas found in EMainMenuBackground')
    for n, arena in enumerate(('MMBG_Default',) + supported_arenas):
        script.unless(native(0xcc, argument, text(ABI+':'+arena)), 'next'+str(n))
        script.unless(native(0xce, menu, bytes_code(b'\x2a')), 'deferred'+str(n))
        script.unless(native(0xce, owner, bytes_code(b'\x2a')), 'missing'+str(n))
        # Compare as bytes, following SeqEvent_MainMenuSwitched_TA. The guard
        # makes retries and repeated bridge replies free of streaming work.
        script.unless(native(0x9b, bytes_code(b'\x38\x3a')+field,
                             bytes_code(b'\x38\x3a\x24'+bytes((ids.index(arena),)))), 'done'+str(n))
        script.add(bytes_code(b'\x0f')+field+bytes_code(b'\x24'+bytes((ids.index(arena),))))
        script.add(value(context(owner, broadcast)))
        script.mark('done'+str(n))
        script.add(bytes_code(b'\x04')+text(ABI+':ok:'+arena))
        script.mark('missing'+str(n)); script.add(bytes_code(b'\x04')+text(ABI+':unavailable'))
        script.mark('deferred'+str(n)); script.add(bytes_code(b'\x04')+text(ABI+':deferred'))
        script.mark('next'+str(n))
    script.mark('stock')
    return index, raw, script


def changes(p, operators=None, bootstrap=""):
    index, raw, script = build_command_script(p)
    memory, size = struct.unpack_from('<II', raw, 40)
    from live_appearance import script as appearance_script
    from script_validation import core_operators,validate
    if operators is None:
        from pathlib import Path
        import rl_upk_editor as editor
        operators=core_operators(editor.parse_decrypted_package(Path(__file__).resolve().parents[2]/'build/live-appearance-v2-check/Core.plain'))
    appearance=appearance_script(p,operators,bootstrap)
    addition=appearance+script.finish(appearance.memory)
    validate(addition,p,operators)
    # The verified stock function has no branch operands to relocate.
    out = bytearray(raw[:48]+addition.data+raw[48:])
    struct.pack_into('<II', out, 40, memory+addition.memory, size+len(addition.data))
    return {index:bytes(out)}
