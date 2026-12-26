"""Execute generated menu commands against a mock native runtime.

Validates serialized branch offsets and native calls; in-game acceptance and
GPU/CPU frame-time measurements remain separate checks.
"""
from pathlib import Path
import json
import struct
import tempfile
import unittest
import live_lobby as lobby
import rl_upk_editor as editor
from test_developer_native_bridge import Decoder, VM
from live_appearance import prepare_package

ROOT = Path(__file__).resolve().parents[2]


class LobbyDecoder(Decoder):
    def expr(self):
        op = self.data[self.at]
        if op == 0x02:
            self.read(1); return ('ref', 2, self.integer())
        if op == 0x12:
            self.read(1); self.read(1); obj = self.expr(); self.read(2); self.integer(); self.read(1)
            return ('context', obj, self.expr())
        if op == 0x48:
            self.read(1);return ('literal',None)
        if op==0x21:
            self.read(1);return ('literal',struct.unpack('<ii',self.read(8))[0])
        if op == 0x24:
            self.read(1); return ('literal', self.read(1)[0])
        if op == 0x38:
            self.read(1)
            kind=self.read(1)[0]
            if kind not in (0x3a,0x44,0x4c,0x60): raise ValueError('Unexpected cast')
            return ('convert',kind,self.expr())
        if op == 0x1e:
            self.read(1); return ('literal',struct.unpack('<f',self.read(4))[0])
        if op == 0x1b:
            self.read(1); name=struct.unpack('<ii',self.read(8));args=[]
            while self.data[self.at]!=0x16:args.append(self.expr())
            self.read(1);return ('virtual',name,args)
        if op == 0x57:
            self.read(1);kind=self.read(1)[0]
            if kind==0:self.read(1);index=self.expr();return ('array',index,self.expr())
            if kind==5:
                array=self.expr();assert self.read(1)==b'\x00';self.read(2);field=self.expr();target=self.expr();assert self.read(1)==b'\x16';return ('find',array,field,target)
            if kind==1:return ('length',self.expr())
            raise ValueError('Unexpected array operator')
        if op == 0x35:
            self.read(1);field=self.integer();self.integer();self.read(2)
            return ('structfield',field,self.expr())
        if op == 0x42:
            self.read(1)
            if self.read(1) != b'\0': raise ValueError('Unexpected delegate owner')
            target = self.integer(); self.read(8)
            if self.read(1) != b'\x16': raise ValueError('Unexpected delegate args')
            return ('broadcast', target)
        return super().expr()


class LobbyVM(VM):
    def __init__(self, paths):
        super().__init__(paths); self.config = {}; self.broadcasts = 0; self.in_menu = True

    def expr(self, node, owner=None):
        if node[0] == 'convert':return self.expr(node[2],owner)
        if node[0] == 'cast' and self.paths[node[1]] == 'GameInfo_GFxMenu_TA':
            return {'menu':True} if self.in_menu else None
        if node[0] == 'broadcast':
            assert owner is self.config
            assert self.paths[node[1]] == 'UIConfig_TA.__MainMenuBG__ChangeNotify'
            self.broadcasts += 1; return None
        if node[0] == 'call':
            if node[1] == 0x1c and self.paths[node[2]] == 'Engine.WorldInfo.GetWorldInfo':
                return {}
            if node[1] == 0x1c and self.paths[node[2]] == 'Core.Object.GetSingleton':
                return self.config if self.available else None
            if node[1] == 0x9b:
                return self.deref(self.expr(node[3][0], owner)) != self.deref(self.expr(node[3][1], owner))
        return super().expr(node, owner)

    def run(self, script):
        statements, end = LobbyDecoder(script).statements(); pc = 0; self.stock = False
        for _ in range(1000):
            if pc == end: self.stock = True; return None
            following, node = statements[pc]; kind = node[0]
            if kind == 'branch': pc = following if self.deref(self.expr(node[2])) else node[1]
            elif kind == 'return': return self.deref(self.expr(node[1]))
            elif kind == 'assign': self.expr(node[1]).set(self.deref(self.expr(node[2]))); pc = following
            else: self.expr(node[1]); pc = following
        raise ValueError('Lobby command did not terminate')


class LobbyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        p = prepare_package(editor.parse_decrypted_package(ROOT/'build/lobby-research/verified/TAGame.upk'),editor.parse_decrypted_package(ROOT/'build/live-appearance-v2-check/Engine.plain'))
        cls.paths = {i:p.resolve_object_path(i) for i in range(1,len(p.exports)+1)}
        cls.paths.update({-i:p.resolve_object_path(-i) for i in range(1,len(p.imports)+1)})
        edits = lobby.changes(p)
        assert len(edits) == 1
        index, new = next(iter(edits.items())); old = p.object_data(p.exports[index-1])
        size = struct.unpack_from('<I',new,44)[0]-struct.unpack_from('<I',old,44)[0]
        cls.code = new[48:48+size]
        assert new[48+size:] == old[48:], 'Stock function or metadata changed'
        _, memory = LobbyDecoder(cls.code).statements()
        assert struct.unpack_from('<I',new,40)[0] == struct.unpack_from('<I',old,40)[0]+memory
        cls.prop = next(i for i,s in cls.paths.items() if s == 'UIConfig_TA.MainMenuBG')
        enum = next(x for i,x in enumerate(p.exports,1) if cls.paths[i] == '_Types_TA.EMainMenuBackground')
        raw = p.object_data(enum)
        cls.ids = [p.resolve_name(editor.FNameRef(*struct.unpack_from('<ii',raw,20+i*8)))
                   for i in range(struct.unpack_from('<i',raw,16)[0])]

    def test_all_choices_default_and_retry(self):
        vm = LobbyVM(self.paths); vm.config[self.prop] = -1
        for arena in ('MMBG_Default',)+lobby.ARENAS:
            before = vm.broadcasts; vm.argument = lobby.ABI+':'+arena
            self.assertEqual(vm.run(self.code),lobby.ABI+':ok:'+arena)
            self.assertEqual(vm.config[self.prop],self.ids.index(arena))
            self.assertEqual(vm.broadcasts,before+1)
            for _ in range(100): vm.run(self.code)
            self.assertEqual(vm.broadcasts,before+1)

    def test_stock_text_probe_missing_config_and_unknown_arena(self):
        vm = LobbyVM(self.paths)
        for argument in ('Normal text &amp;', lobby.ABI+':MMBG_Unknown'):
            vm.argument=argument; vm.run(self.code); self.assertTrue(vm.stock)
        vm.argument=lobby.ABI+':probe'; self.assertEqual(vm.run(self.code),lobby.ABI)
        vm.available=False; vm.argument=lobby.ABI+':'+lobby.ARENAS[0]
        self.assertEqual(vm.run(self.code),lobby.ABI+':unavailable')
        self.assertEqual(vm.broadcasts,0); self.assertEqual(vm.config,{})

    def test_match_defers_without_mutating_config(self):
        vm=LobbyVM(self.paths); vm.in_menu=False
        vm.argument=lobby.ABI+':'+lobby.ARENAS[0]
        self.assertEqual(vm.run(self.code),lobby.ABI+':deferred')
        self.assertEqual(vm.config,{}); self.assertEqual(vm.broadcasts,0)
        vm.in_menu=True
        self.assertEqual(vm.run(self.code),lobby.ABI+':ok:'+lobby.ARENAS[0])
        self.assertEqual(vm.broadcasts,1)

    def test_wire_missing_malformed_rejected_and_explicit_default(self):
        from datetime import datetime
        summer = datetime(2026, 7, 1)
        christmas = datetime(2026, 12, 25)
        dec26 = datetime(2026, 12, 26)
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder); path=root/'title-swaps.json'
            branding=root/'christmas-branding.json'
            # Without opting in, missing config stays empty in all seasons.
            self.assertEqual(lobby.wire(root, now=summer),'')
            self.assertEqual(lobby.wire(root, now=christmas),'')
            for value in ([],None, {}, {'MainMenuBackground':[]},
                          {'MainMenuBackground':{'Enabled':True,'ID':'MMBG_Unknown'}}):
                path.write_text(json.dumps(value)); self.assertEqual(lobby.wire(root, now=summer),'')
            # Opting into Intro + Lobby (mode=2) activates UtopiaSnow during Dec 1 - Dec 25,
            # reverts automatically on Dec 26 unless enabledOffSeason=True.
            path.unlink()
            branding.write_text(json.dumps({'mode':2,'enabledOffSeason':False,'hadLobby':True}))
            self.assertEqual(lobby.wire(root, now=christmas), lobby.SEASONAL_CHRISTMAS_ARENA)
            self.assertEqual(lobby.wire(root, now=datetime(2026, 12, 1)), lobby.SEASONAL_CHRISTMAS_ARENA)
            self.assertEqual(lobby.wire(root, now=dec26), 'MMBG_Default')
            self.assertEqual(lobby.wire(root, now=summer), 'MMBG_Default')
            branding.write_text(json.dumps({'mode':2,'enabledOffSeason':True,'hadLobby':True}))
            self.assertEqual(lobby.wire(root, now=summer), lobby.SEASONAL_CHRISTMAS_ARENA)
            # Turning off after having used lobby returns MMBG_Default so open games revert live.
            branding.write_text(json.dumps({'mode':1,'enabledOffSeason':False,'hadLobby':True}))
            self.assertEqual(lobby.wire(root, now=christmas), 'MMBG_Default')
            branding.unlink()
            path.write_text(json.dumps({'MainMenuBackground':{'Enabled':True,'ID':lobby.ARENAS[0]}}))
            self.assertEqual(lobby.wire(root, now=summer),lobby.ARENAS[0])
            (root/'Profiles').mkdir(); explicit=root/'Profiles/lobby.json'
            explicit.write_text('{"Enabled":false}')
            self.assertEqual(lobby.wire(root, now=summer),'MMBG_Default')
            # Christmas Branding (Intro + Lobby) takes priority over saved Profiles/lobby.json,
            # and switching back to Intro only / Off resumes the saved lobby.
            branding.write_text(json.dumps({'mode':2,'enabledOffSeason':False,'hadLobby':True}))
            explicit.write_text(json.dumps({'Enabled':True,'ID':'MMBG_Beach'}))
            self.assertEqual(lobby.wire(root, now=christmas), lobby.SEASONAL_CHRISTMAS_ARENA)
            branding.write_text(json.dumps({'mode':1,'enabledOffSeason':False,'hadLobby':True}))
            self.assertEqual(lobby.wire(root, now=christmas), 'MMBG_Beach')
            explicit.write_text('broken'); self.assertEqual(lobby.wire(root, now=christmas),'')

    def test_new_year_lobby_dates_and_priority(self):
        from datetime import datetime
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder); branding=root/'christmas-branding.json'
            def arena(*day, **state):
                branding.write_text(json.dumps({'hadLobby':True, **state}))
                return lobby.wire(root, now=datetime(*day))
            both={'mode':2,'newYearMode':2}
            self.assertEqual(arena(2026,12,25,23,59,59,**both),'MMBG_UtopiaSnow')
            for day in ((2026,12,26),(2026,12,31,23,59,59),(2027,1,1),(2027,1,2,23,59,59)):
                self.assertEqual(arena(*day,**both),'MMBG_China')
            for day in ((2027,1,3),(2027,1,5),(2027,7,1)):
                self.assertEqual(arena(*day,**both),'MMBG_Default')
            # A Christmas choice alone never picks the New Year lobby, and Intro only leaves the lobby.
            self.assertEqual(arena(2026,12,26,mode=2),'MMBG_Default')
            self.assertEqual(arena(2026,12,26,mode=2,newYearMode=1),'MMBG_Default')
            # New Year wins over an off-season Christmas choice, which resumes afterwards.
            self.assertEqual(arena(2027,1,1,enabledOffSeason=True,**both),'MMBG_China')
            self.assertEqual(arena(2027,1,3,enabledOffSeason=True,**both),'MMBG_UtopiaSnow')
            (root/'Profiles').mkdir(); (root/'Profiles/lobby.json').write_text(json.dumps({'Enabled':True,'ID':'MMBG_Beach'}))
            self.assertEqual(arena(2026,12,28,newYearMode=2),'MMBG_China')
            self.assertEqual(arena(2027,1,3,newYearMode=2),'MMBG_Beach')

    def test_new_year_day_or_night(self):
        from datetime import datetime
        import lobby_menu
        day_slot,other_slot=lobby.DAY_TEMPLE_SLOTS; night='MMBG_China'
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder); branding=root/'christmas-branding.json'; session=root/'NativeUnderglow/session.json'
            (root/'Profiles').mkdir(); session.parent.mkdir()
            def save(**state): branding.write_text(json.dumps({'newYearMode':2,'hadLobby':True, **state}))
            def saved(arena): (root/'Profiles/lobby.json').write_text(json.dumps({'Enabled':True,'ID':arena}))
            def launch(*when):
                record=lobby.day_temple_session(root, now=datetime(*when)); session.write_text(json.dumps({'files':{}, **record})); return record
            def shown(*when): return lobby.wire(root, now=datetime(*when))
            evening=(2026,12,26,18,20)
            # One launch prepares both maps, then every choice works while the game is open.
            save(); self.assertEqual(launch(*evening),{'dayTempleSlot':day_slot,'dayTime':False})
            for choice,expected in ((lobby.TEMPLE_DAY,day_slot),(lobby.TEMPLE_NIGHT,night),(lobby.TEMPLE_REAL_TIME,night),(None,night),('day',night),(9,night)):
                save(newYearLobby=choice); self.assertEqual(shown(*evening),expected,choice)
            # Real time follows the hour of the launch and stays put until the next one.
            save(newYearLobby=lobby.TEMPLE_REAL_TIME)
            self.assertEqual([h for h in range(24) if launch(2026,12,28,h,59,59)['dayTime']],list(range(7,17)))
            launch(2026,12,28,16,59); self.assertEqual(shown(2026,12,28,17,30),day_slot)
            save(newYearLobby=lobby.TEMPLE_NIGHT); self.assertEqual(shown(2026,12,28,17,30),night)
            # A menu without the day map (older launch, missing or damaged record) keeps the night map.
            save(newYearLobby=lobby.TEMPLE_DAY)
            for text in ('{}','broken','[]','{"dayTempleSlot":"MMBG_Beach"}'):
                session.write_text(text); self.assertEqual(shown(*evening),night)
            session.unlink(); self.assertEqual(shown(*evening),night)
            # The player's own lobby never loses its slot, and a borrowed slot is never shown as that arena.
            saved(day_slot); self.assertEqual(launch(*evening)['dayTempleSlot'],other_slot); self.assertEqual(shown(*evening),other_slot)
            save(newYearMode=1,newYearLobby=lobby.TEMPLE_DAY); self.assertEqual(shown(*evening),day_slot)
            saved(other_slot); self.assertEqual(shown(*evening),'')
            saved('MMBG_Beach'); self.assertEqual(shown(*evening),'MMBG_Beach')
            # Nothing is borrowed for Off, Intro only or any date outside the season.
            for state in ({'newYearMode':0},{'newYearMode':1}): save(**state); self.assertEqual(launch(*evening),{})
            save(mode=2,enabledOffSeason=True)
            for when in ((2026,12,25,12),(2027,1,3,12)): self.assertEqual(launch(*when),{})
            branding.write_text('broken'); self.assertEqual(launch(*evening),{})
            # Only the borrowed slot changes.
            self.assertIs(lobby_menu.lobby_maps(),lobby_menu.EXTRA)
            changed=lobby_menu.lobby_maps(day_slot)
            self.assertEqual({k for k in changed if changed[k]!=lobby_menu.EXTRA[k]},{day_slot})
            self.assertEqual(changed[day_slot],(lobby_menu.EXTRA[day_slot][0],lobby_menu.DAY_TEMPLE))
            self.assertFalse(lobby_menu.day_temple_installed(root))
            for name in lobby_menu.DAY_TEMPLE: (root/(name+'.upk')).touch()
            self.assertTrue(lobby_menu.day_temple_installed(root))


if __name__ == '__main__': unittest.main()
