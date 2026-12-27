"""RS-R02 regression: stale recovery records, verified stock and unknown bytes.

The in-process cases use disposable fixture bytes whose hashes are registered
as verified stock only for the test. The end-to-end cases copy verified stock
packages from ROCKETSWAP_STOCK_PACKAGES (a CookedPCConsole folder; read only)
into a temporary game folder and run the real helper or a frozen build named by
ROCKETSWAP_RECOVERY_TEST_RUNTIME. Installed game files are never written.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import native_avatar as avatar  # noqa: E402

STOCK_PACKAGES = os.environ.get('ROCKETSWAP_STOCK_PACKAGES')
RUNTIME = os.environ.get('ROCKETSWAP_RECOVERY_TEST_RUNTIME')


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Session:
    """A fake game folder plus a recovery journal over it."""
    def __init__(self, root, files):
        self.cooked = root/'game/TAGame/CookedPCConsole'
        self.cooked.mkdir(parents=True)
        self.state = root/'NativeUnderglow'
        (self.state/'backups').mkdir(parents=True)
        self.records = dict(cooked=str(self.cooked), token='old-session', files={})
        for name, (original, applied, current) in files.items():
            (self.state/'backups'/(sha(original)+'.upk')).write_bytes(original)
            (self.cooked/name).write_bytes(current)
            self.records['files'][name] = dict(original=sha(original), before=sha(original), applied=sha(applied))
        self.journal = self.state/'session.json'
        self.journal.write_text(json.dumps(self.records), encoding='utf-8')

    def live(self, name):
        return sha((self.cooked/name).read_bytes())

    def backups(self):
        return sorted(path.name for path in (self.state/'backups').iterdir())


class InProcess(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='recovery-')
        self.root = Path(self.temp.name)
        self.saved = (dict(avatar.STOCK), {k: set(v) for k, v in avatar.VERIFIED_STOCK.items()}, avatar.closed)
        avatar.closed = lambda: None
        # TAGame: an old and a newer verified stock revision. Garage: one stock.
        self.old, self.new = b'tagame stock old', b'tagame stock new'
        self.garage = b'garage stock'
        avatar.STOCK.update({'TAGame.upk': sha(self.old), 'GFx_GarageMenu_SF.upk': sha(self.garage)})
        avatar.VERIFIED_STOCK['TAGame.upk'] = {sha(self.new)}

    def tearDown(self):
        stock, verified, closed = self.saved
        avatar.STOCK.clear(); avatar.STOCK.update(stock)
        avatar.VERIFIED_STOCK.clear(); avatar.VERIFIED_STOCK.update(verified)
        avatar.closed = closed
        self.temp.cleanup()

    def session(self, tagame_current, garage_current=b'garage applied'):
        return Session(self.root, {'TAGame.upk': (self.old, b'tagame applied', tagame_current),
                                   'GFx_GarageMenu_SF.upk': (self.garage, b'garage applied', garage_current)})

    def test_stale_record_retired_on_verified_stock_mixed_with_owned_file(self):
        s = self.session(self.new)
        backups = s.backups()
        avatar.restore(s.state)
        self.assertFalse(s.journal.exists())
        self.assertEqual(s.live('TAGame.upk'), sha(self.new))        # no write over the update
        self.assertEqual(s.live('GFx_GarageMenu_SF.upk'), sha(self.garage))  # owned file restored
        self.assertEqual(s.backups(), backups)

    def test_unknown_bytes_preserved_and_repeat_recovery_is_stable(self):
        unknown = b'tagame unknown bytes'
        s = self.session(unknown)
        for attempt in range(2):
            with self.assertRaises(avatar.RecoveryError) as caught:
                avatar.restore(s.state)
            self.assertIn('changed outside avatar preparation; it was preserved: TAGame.upk', str(caught.exception))
            reason = caught.exception.technical_reason
            self.assertTrue(reason.startswith('stage=recovery_check package=TAGame.upk observed_sha256=' + sha(unknown)), reason)
            self.assertIn('session=NativeUnderglow', reason)
            self.assertIn('unresolved=TAGame.upk', reason)
            self.assertEqual(json.loads(s.journal.read_text('utf-8')), s.records)
            self.assertEqual((s.cooked/'TAGame.upk').read_bytes(), unknown)
            self.assertEqual(s.live('GFx_GarageMenu_SF.upk'), sha(self.garage))
        # Once the launcher verifies the file to a stock revision, recovery finishes.
        (s.cooked/'TAGame.upk').write_bytes(self.new)
        avatar.restore(s.state)
        self.assertFalse(s.journal.exists())
        self.assertEqual(len(s.backups()), 2)

    def test_layered_session_is_not_retired(self):
        s = self.session(self.new, self.garage)
        s.records['files']['TAGame.upk']['before'] = sha(b'another layer')
        s.journal.write_text(json.dumps(s.records), encoding='utf-8')
        with self.assertRaises(avatar.RecoveryError):
            avatar.restore(s.state)
        self.assertTrue(s.journal.exists())

    def test_game_updated_shell_over_rocketswap_menu_patch_is_retired(self):
        # Report 27: the session started from RocketSwap's menu-ticker shell over
        # the 10897 stock shell; the Nov 6 update replaced it with new stock.
        updated, update60 = avatar.UPDATED_STOCK['GFxShell_SF.upk'], avatar.UPDATE60_STOCK['GFxShell_SF.upk']
        s = Session(self.root, {'GFxShell_SF.upk': (b'shell original fixture', b'shell applied', b'shell update60 fixture')})
        record = s.records['files']['GFxShell_SF.upk']
        record.update(original=updated, before=avatar.UPDATED_SHELL)
        s.journal.write_text(json.dumps(s.records), encoding='utf-8')
        real = avatar.digest
        live = s.cooked/'GFxShell_SF.upk'
        avatar.digest = lambda path: update60 if Path(path) == live else real(path)
        try:
            avatar.restore(s.state)
        finally:
            avatar.digest = real
        self.assertFalse(s.journal.exists())
        self.assertEqual(live.read_bytes(), b'shell update60 fixture')   # never written

    def test_shell_over_an_unknown_layer_is_not_retired(self):
        updated, update60 = avatar.UPDATED_STOCK['GFxShell_SF.upk'], avatar.UPDATE60_STOCK['GFxShell_SF.upk']
        s = Session(self.root, {'GFxShell_SF.upk': (b'shell original fixture', b'shell applied', b'shell update60 fixture')})
        s.records['files']['GFxShell_SF.upk'].update(original=updated, before=sha(b'another tool shell'))
        s.journal.write_text(json.dumps(s.records), encoding='utf-8')
        real = avatar.digest
        live = s.cooked/'GFxShell_SF.upk'
        avatar.digest = lambda path: update60 if Path(path) == live else real(path)
        try:
            with self.assertRaises(avatar.RecoveryError) as caught:
                avatar.restore(s.state)
        finally:
            avatar.digest = real
        self.assertIn('recorded_before=', caught.exception.technical_reason)
        self.assertTrue(s.journal.exists())

    def test_unlisted_original_is_retired_once_an_official_file_is_back(self):
        # Issues 77 and 147: the session started from a copy that no table lists
        # (No Decal's Startup.upk, or a lobby menu accepted by its contents). An
        # official file is in place now, so there is nothing left to undo.
        avatar.STOCK['TAGame.upk'] = sha(b'some other stock')
        s = self.session(self.new, self.garage)
        backups = s.backups()
        avatar.restore(s.state)
        self.assertFalse(s.journal.exists())
        self.assertEqual(s.live('TAGame.upk'), sha(self.new))
        self.assertEqual(s.backups(), backups)

    def test_unlisted_original_with_an_unknown_file_is_not_retired(self):
        avatar.STOCK['TAGame.upk'] = sha(b'some other stock')
        s = self.session(b'tagame from another tool', self.garage)
        with self.assertRaises(avatar.RecoveryError):
            avatar.restore(s.state)
        self.assertTrue(s.journal.exists())
        self.assertEqual(s.live('TAGame.upk'), sha(b'tagame from another tool'))

    def test_unlisted_original_is_restored_while_rocketswaps_copy_is_live(self):
        avatar.STOCK['TAGame.upk'] = sha(b'some other stock')
        s = self.session(b'tagame applied')
        avatar.restore(s.state)
        self.assertFalse(s.journal.exists())
        self.assertEqual(s.live('TAGame.upk'), sha(self.old))

    def test_missing_backup_reports_stage_without_writing(self):
        s = self.session(self.old, b'garage applied')
        (s.state/'backups'/(sha(self.garage)+'.upk')).unlink()
        with self.assertRaises(avatar.RecoveryError) as caught:
            avatar.restore(s.state)
        self.assertTrue(caught.exception.technical_reason.startswith(
            'stage=recovery_backup_check package=GFx_GarageMenu_SF.upk observed_sha256=' + sha(b'garage applied')))
        self.assertIn('backup=missing', caught.exception.technical_reason)
        self.assertEqual(s.live('GFx_GarageMenu_SF.upk'), sha(b'garage applied'))
        self.assertTrue(s.journal.exists())

    def test_inventory_only_unknown_keeps_inventory_stage(self):
        avatar.STOCK['ProjectX.upk'] = '860325bd64cbbfd9094c21518f19ff20058a6d06544cb58f9b91353d0f88094d'
        s = Session(self.root, {'ProjectX.upk': (b'projectx original', b'projectx applied', b'projectx unknown')})
        s.records['files']['ProjectX.upk'].update(original=avatar.STOCK['ProjectX.upk'], before=avatar.STOCK['ProjectX.upk'])
        s.journal.write_text(json.dumps(s.records), encoding='utf-8')
        from inventory_package import InventoryPackageError
        with self.assertRaises(InventoryPackageError) as caught:
            avatar.restore(s.state)
        self.assertEqual(caught.exception.technical_reason,
                         'stage=inventory_recovery_check package=ProjectX.upk observed_sha256=' + sha(b'projectx unknown'))
        self.assertTrue(s.journal.exists())

    def test_wheel_trim_stale_journal_retired_when_tagame_is_verified_stock(self):
        import custom_cars
        cooked = self.root/'wt_game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        (cooked/'TAGame.upk').write_bytes(self.old)  # clean stock TAGame.upk
        state = self.root/'WheelTrim'
        (state/'backups').mkdir(parents=True)
        # Simulate v2.6.x WheelTrim layered on top of Underglow (H1 -> H2) while
        # TAGame.upk was restored underneath to stock H0 (self.old).
        underglow_h1 = b'tagame with underglow'
        wheeltrim_h2 = b'tagame with underglow and wheeltrim'
        (state/'backups'/(sha(underglow_h1)+'.upk')).write_bytes(underglow_h1)
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            kind='customCars', runtimeFile='TAGame.upk', token='wt-old',
            cooked=str(cooked), original=sha(underglow_h1), bodyHash=sha(wheeltrim_h2), models=[]
        )), encoding='utf-8')
        custom_cars.restore(state)
        self.assertFalse(journal.exists())
        self.assertEqual(sha((cooked/'TAGame.upk').read_bytes()), sha(self.old))
        self.assertTrue((state/'backups'/(sha(underglow_h1)+'.upk')).exists())

    def test_wheel_trim_unknown_tagame_preserved_with_accurate_message(self):
        import custom_cars
        cooked = self.root/'wt_unknown/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        unknown = b'tagame modified by another tool'
        (cooked/'TAGame.upk').write_bytes(unknown)
        state = self.root/'WheelTrim'
        (state/'backups').mkdir(parents=True)
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            kind='customCars', runtimeFile='TAGame.upk', token='wt-old',
            cooked=str(cooked), original=sha(b'h1'), bodyHash=sha(b'h2'), models=[]
        )), encoding='utf-8')
        with self.assertRaises(ValueError) as caught:
            custom_cars.restore(state)
        self.assertEqual(str(caught.exception), 'TAGame.upk changed outside Wheel Trim; it was preserved.')
        self.assertTrue(journal.exists())
        self.assertEqual(sha((cooked/'TAGame.upk').read_bytes()), sha(unknown))

    def test_underglow_stale_body_journal_retired_after_game_update(self):
        import native_underglow
        import wheel_camber
        legacy = wheel_camber.legacy_bodies()
        self.assertIn('Body_Octane_SF.upk', legacy)
        old_hash = legacy['Body_Octane_SF.upk'][0]
        new_hash = native_underglow.BODY_STOCK['Body_Octane_SF.upk']
        self.assertNotEqual(old_hash, new_hash)
        avatar.STOCK.update(native_underglow.BODY_STOCK)
        for name, revisions in native_underglow.VERIFIED_STOCK.items():
            avatar.VERIFIED_STOCK.setdefault(name, set()).update(revisions)
        cooked = self.root/'ug_body/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        (cooked/'Body_Octane_SF.upk').write_bytes(b'updated stock body')
        state = self.root/'NativeUnderglow'
        (state/'backups').mkdir(parents=True)
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            cooked=str(cooked), token='ug-old',
            files={'Body_Octane_SF.upk': dict(original=old_hash, before=old_hash, applied='a' * 64)}
        )), encoding='utf-8')
        orig_digest = avatar.digest
        avatar.digest = lambda path: new_hash if Path(path).name == 'Body_Octane_SF.upk' else orig_digest(path)
        try:
            avatar.restore_coordinated(state)
        finally:
            avatar.digest = orig_digest
        self.assertFalse(journal.exists())
        self.assertEqual((cooked/'Body_Octane_SF.upk').read_bytes(), b'updated stock body')

    def test_reward_layer_retired_when_shell_is_verified_stock_update(self):
        old_shell = avatar.UPDATE61_STOCK['GFxShell_SF.upk']
        new_shell = avatar.UPDATE62_STOCK['GFxShell_SF.upk']
        cooked = self.root/'reward_game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        live = cooked/'GFxShell_SF.upk'
        live.write_bytes(b'new stock shell')
        state = self.root/'NativeAvatar'
        (state/'backups').mkdir(parents=True)
        (state/'backups'/(old_shell + '.upk')).write_bytes(b'old stock shell')
        before_bytes = b'avatar applied shell'
        before_hash = sha(before_bytes)
        after_hash = sha(b'reward applied shell')
        reward_dir = self.root/'RankSpoofing'
        (reward_dir/'Backups').mkdir(parents=True)
        (reward_dir/'Backups'/'GFxShell_SF.session-original').write_bytes(before_bytes)
        reward_journal = reward_dir/'reward-session.json'
        reward_journal.write_text(json.dumps(dict(
            Before=before_hash, After=after_hash, Target=str(live)
        )), encoding='utf-8')
        avatar_journal = state/'session.json'
        avatar_journal.write_text(json.dumps(dict(
            cooked=str(cooked), token='av-old',
            files={'GFxShell_SF.upk': dict(original=old_shell, before=old_shell, applied=before_hash)}
        )), encoding='utf-8')
        orig_digest = avatar.digest
        avatar.digest = lambda path: new_shell if Path(path) == live else orig_digest(path)
        try:
            avatar.restore(state)
        finally:
            avatar.digest = orig_digest
        self.assertFalse(reward_journal.exists())
        self.assertFalse(avatar_journal.exists())
        self.assertEqual(live.read_bytes(), b'new stock shell')

    def test_match_map_stale_arena_retired_when_verified_stock(self):
        import match_map
        cooked = self.root/'mm_game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        live = cooked/'ARC_Darc_P.upk'
        live.write_bytes(b'dec17 stock arc darc')
        state = self.root/'NativeMatchMap'
        (state/'backups').mkdir(parents=True)
        orig_hash = '1' * 64
        applied_hash = '2' * 64
        stock_dec17 = '3f284c09c0c952a33209973206851982c93926dfb8ee7c3870586423db9250bb'
        (state/'backups'/(orig_hash + '.upk')).write_bytes(b'old arc darc')
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            kind='matchMap', cooked=str(cooked), donor='Stadium_P.upk', token='mm-old',
            files={'ARC_Darc_P.upk': dict(original=orig_hash, applied=applied_hash)},
            created={}
        )), encoding='utf-8')
        orig_digest = avatar.digest
        avatar.digest = lambda path: stock_dec17 if Path(path) == live else orig_digest(path)
        try:
            match_map.restore(state)
        finally:
            avatar.digest = orig_digest
        self.assertFalse(journal.exists())
        self.assertEqual(live.read_bytes(), b'dec17 stock arc darc')
        # Unknown modified arena must still be preserved and raise RecoveryError.
        live.write_bytes(b'unknown third party arena mod')
        journal.write_text(json.dumps(dict(
            kind='matchMap', cooked=str(cooked), donor='Stadium_P.upk', token='mm-old',
            files={'ARC_Darc_P.upk': dict(original=orig_hash, applied=applied_hash)},
            created={}
        )), encoding='utf-8')
        with self.assertRaises(avatar.RecoveryError):
            match_map.restore(state)
        self.assertTrue(journal.exists())

    def test_appearance_stale_journal_retired_when_tagame_is_verified_stock(self):
        import appearance
        cooked = self.root/'app_game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        (cooked/'TAGame.upk').write_bytes(self.new)
        state = self.root/'Appearance'
        (state/'backups').mkdir(parents=True)
        stale_before = sha(b'old tagame before appearance')
        stale_after = sha(b'old tagame after appearance')
        (state/'backups'/stale_before).write_bytes(b'old tagame before appearance')
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            kind='appearance', token='app-old', cooked=str(cooked),
            changes=[dict(name='TAGame.upk', offset=0, size=len(self.new), before=stale_before, after=stale_after)]
        )), encoding='utf-8')
        appearance.restore(state)
        self.assertFalse(journal.exists())
        self.assertEqual((cooked/'TAGame.upk').read_bytes(), self.new)
        self.assertTrue((state/'backups'/stale_before).exists())

    def test_appearance_unknown_tagame_preserved_and_keeps_journal(self):
        import appearance
        cooked = self.root/'app_unknown/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        unknown = b'tagame modified by another tool'
        (cooked/'TAGame.upk').write_bytes(unknown)
        state = self.root/'Appearance'
        (state/'backups').mkdir(parents=True)
        journal = state/'session.json'
        journal.write_text(json.dumps(dict(
            kind='appearance', token='app-old', cooked=str(cooked),
            changes=[dict(name='TAGame.upk', offset=0, size=len(unknown), before=sha(b'h1'), after=sha(b'h2'))]
        )), encoding='utf-8')
        with self.assertRaises(ValueError) as caught:
            appearance.restore(state)
        self.assertEqual(str(caught.exception), 'Appearance file changed elsewhere; recovery backup preserved.')
        self.assertTrue(journal.exists())
        self.assertEqual((cooked/'TAGame.upk').read_bytes(), unknown)

    def test_restore_reward_layer_missing_backup_falls_through_to_verified_stock(self):
        cooked = self.root/'reward_game/TAGame/CookedPCConsole'
        cooked.mkdir(parents=True)
        live = cooked/'GFxShell_SF.upk'
        live.write_bytes(b'verified shell stock')
        state = self.root/'NativeAvatar'
        state.mkdir(parents=True)
        rank_dir = self.root/'RankSpoofing'
        (rank_dir/'Backups').mkdir(parents=True)
        applied_title = b'applied title shell'
        applied_hash = sha(applied_title)
        (rank_dir/'Backups'/'GFxShell_SF.session-original').write_bytes(applied_title)
        stock_hash = next(iter(avatar.verified_stock('GFxShell_SF.upk')))
        journal = rank_dir/'reward-session.json'
        journal.write_text(json.dumps(dict(
            Target=str(live.resolve()),
            Before=applied_hash,
            After=sha(b'applied reward shell'),
        )), encoding='utf-8')
        records = dict(files={'GFxShell_SF.upk': dict(original=stock_hash, applied=applied_hash)})
        orig_digest = avatar.digest
        avatar.digest = lambda path: stock_hash if Path(path) == live else orig_digest(path)
        try:
            avatar.restore_reward_layer(state, cooked, records)
        finally:
            avatar.digest = orig_digest
        self.assertFalse(journal.exists())


@unittest.skipUnless(STOCK_PACKAGES, 'set ROCKETSWAP_STOCK_PACKAGES to a verified stock CookedPCConsole folder')
class EndToEnd(unittest.TestCase):
    """Report 16: an underglow journal from an older TAGame over a verified newer stock copy."""
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='recovery-e2e-')
        root = Path(self.temp.name)
        source = Path(STOCK_PACKAGES)
        self.cooked = root/'game/TAGame/CookedPCConsole'
        self.cooked.mkdir(parents=True)
        for name in ('TAGame.upk', 'GFx_GarageMenu_SF.upk', 'ProjectX.upk'):
            shutil.copyfile(source/name, self.cooked/name)
        self.stock = {name: avatar.digest(self.cooked/name) for name in ('TAGame.upk', 'GFx_GarageMenu_SF.upk', 'ProjectX.upk')}
        import native_underglow
        assert self.stock['TAGame.upk'] in native_underglow.UPDATED_TAGAME, 'TAGame copy is not a newer verified stock revision'
        assert self.stock['GFx_GarageMenu_SF.upk'] == native_underglow.STOCK['GFx_GarageMenu_SF.upk']
        self.root = root

    def tearDown(self):
        self.temp.cleanup()

    def helper(self, *args):
        command = [RUNTIME] if RUNTIME else [sys.executable, str(HERE/'native_avatar.py')]
        result = subprocess.run(command+[*map(str, args)], capture_output=True, text=True, encoding='utf-8',
                                timeout=180, creationflags=0x08000000)
        return result.returncode, json.loads(result.stdout.strip().splitlines()[-1])

    def journal(self, folder, files):
        state = self.root/folder
        state.mkdir()
        (state/'session.json').write_text(json.dumps(dict(cooked=str(self.cooked), token='old', files=files)), encoding='utf-8')
        return state

    def test_stale_underglow_journal_on_verified_stock_tagame(self):
        old = 'ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972'
        state = self.journal('NativeUnderglow', {
            'TAGame.upk': dict(original=old, before=old, applied='a'*64),
            'GFx_GarageMenu_SF.upk': dict(original=self.stock['GFx_GarageMenu_SF.upk'],
                                          before=self.stock['GFx_GarageMenu_SF.upk'], applied='b'*64)})
        code, value = self.helper('--underglow', '--restore', '--state', state)
        self.assertEqual((code, value['success']), (0, True), value)
        self.assertFalse((state/'session.json').exists())
        self.assertEqual({n: avatar.digest(self.cooked/n) for n in self.stock}, self.stock)

    def test_unknown_tagame_reports_stage_and_hash(self):
        data = bytearray((self.cooked/'TAGame.upk').read_bytes()); data[-1] ^= 1
        (self.cooked/'TAGame.upk').write_bytes(data)
        bad = sha(bytes(data))
        record = dict(original=self.stock['TAGame.upk'], before=self.stock['TAGame.upk'], applied='a'*64)
        state = self.journal('NativeUnderglow', {'TAGame.upk': record})
        for _ in range(2):
            code, value = self.helper('--underglow', '--restore', '--state', state)
            self.assertEqual(code, 1)
            self.assertTrue(value['technicalReason'].startswith(
                'stage=recovery_check package=TAGame.upk observed_sha256=' + bad), value)
            self.assertEqual(json.loads((state/'session.json').read_text('utf-8'))['files']['TAGame.upk'], record)
            self.assertEqual(avatar.digest(self.cooked/'TAGame.upk'), bad)

    def test_inventory_journal_retired_on_verified_projectx(self):
        old = '860325bd64cbbfd9094c21518f19ff20058a6d06544cb58f9b91353d0f88094d'
        if self.stock['ProjectX.upk'] == old: self.skipTest('ProjectX copy matches the recorded original')
        state = self.journal('NativeInventory', {'ProjectX.upk': dict(original=old, before=old, applied='a'*64)})
        code, value = self.helper('--inventory', '--restore', '--state', state)
        self.assertEqual((code, value['success']), (0, True), value)
        self.assertFalse((state/'session.json').exists())


if __name__ == '__main__':
    unittest.main()
