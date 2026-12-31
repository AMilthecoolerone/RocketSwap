import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
import unittest
import uuid
import ctypes
import subprocess
import sys
from unittest.mock import Mock, patch

import spawn_item as s
import session_recovery as recovery


def instance(ident, typed=False):
    value = {'UpperBits': s.QWord(ident >> 64), 'LowerBits': s.QWord(ident & ((1 << 64) - 1))}
    if typed: value['__type'] = 'ProductInstanceID'
    return value


def fixture(path, fake, real, preferences=None, extra_loadouts=None):
    data = bytearray(s.simple_blob({'OnlineProducts': [0, 1], 'Credits': 12345, **(preferences or {})}))
    objects = [
        ('TAGame.OnlineProduct_TA', {'ProductID': 63, 'InstanceID': instance(real, True)}),
        ('TAGame.OnlineProduct_TA', {'ProductID': 4284, 'InstanceID': instance(fake, True)}),
        ('TAGame.ProductsSave_TA', {'OnlineProductInstanceIDs128': [instance(real), instance(fake)],
                                  'NewProductIDs128': [instance(fake)], 'LastUnlockDisplayId128': instance(fake, True)}),
        ('TAGame.Loadout_TA', {'Products': [4284, 63], 'OnlineProducts128': [instance(fake), instance(real)]}),
    ]
    objects.extend(('TAGame.Loadout_TA', obj) for obj in (extra_loadouts or []))
    table = []
    for index, (kind, properties) in enumerate(objects):
        table.append((kind, len(data) + 4, index)); data += s.simple_blob(properties)
    payload = struct.pack('<IIiiii', 0xF005BA11, 0x7FFFFFFF, 1, 1, 1, len(data) + 4) + data + struct.pack('<i', len(table)) + b''.join(
        s.write_ue3(kind) + struct.pack('<II', position, index) for kind, position, index in table)
    encrypted = s.aes_encrypt(bytes(payload))
    path.write_bytes(struct.pack('<II', len(encrypted), s.crc32(encrypted)) + encrypted)


class SessionRecoveryTests(unittest.TestCase):
    def test_process_check_reports_running_and_unavailable_separately(self):
        kernel = Mock()
        kernel.CreateToolhelp32Snapshot.return_value = ctypes.c_void_p(-1).value
        with patch.object(ctypes, 'WinDLL', return_value=kernel), patch.object(ctypes, 'get_last_error', return_value=5):
            self.assertTrue(recovery.game_running())
            with self.assertRaises(recovery.GameProcessBlocked) as failed:
                recovery.require_closed()
        self.assertEqual(failed.exception.diagnostic(), dict(
            stage='game_process_check', result='check_failed', api='CreateToolhelp32Snapshot', winerror=5))

        with patch.object(recovery, 'game_running', return_value=True), self.assertRaises(recovery.GameProcessBlocked) as running:
            recovery.require_closed()
        self.assertEqual(running.exception.diagnostic()['result'], 'game_running')

    def test_new_car_designs_survive_cleanup_and_relaunch(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); state=root/'RocketSwapRS';state.mkdir()
            save=root/'profile.save';fake,real=123456,987654
            new_design={'PresetName':'New blue design','Products':[4284,63],
                        'OnlineProducts128':[instance(fake),instance(real)]}
            fixture(save,fake,real,{'PresetCount':2,'GameVolume':77},[new_design])
            (state/'spawned-local-products.json').write_text(json.dumps([s.local_product_document(4284,0,fake,1234)]))
            original=s.parse_savedata(save)
            os.utime(save,ns=(200_000_000_000,200_000_000_000))
            with patch.dict(os.environ,{'LOCALAPPDATA':directory}), patch.object(recovery,'game_running',return_value=False):
                for _ in range(3):
                    recovery.restore_session(save)
                    clean=s.parse_savedata(save)
                    self.assertEqual(clean['objects'][4]['PresetName'],'New blue design')
                    self.assertNotEqual(s.numeric_instance_id(clean['objects'][4]['OnlineProducts128'][0]),fake)
                    recovery.prepare_session(save)
                    relaunched=s.parse_savedata(save)
                    self.assertEqual(relaunched['properties'],original['properties'])
                    for index in (3,4):self.assertEqual(relaunched['objects'][index],original['objects'][index])
                    self.assertEqual(save.stat().st_mtime_ns,200_000_000_000)

    def test_normal_play_edits_and_removed_items_are_not_overwritten(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);state=root/'RocketSwapRS';state.mkdir();save=root/'profile.save'
            fake,real=123456,987654
            records=[s.local_product_document(4284,0,fake,1234)]
            registry=state/'spawned-local-products.json';registry.write_text(json.dumps(records))
            fixture(save,fake,real)
            with patch.dict(os.environ,{'LOCALAPPDATA':directory}), patch.object(recovery,'game_running',return_value=False):
                recovery.restore_session(save)
                registry.write_text('[]')
                # A removed RocketSwap selection must not be resurrected.
                recovery.prepare_session(save)
                self.assertNotEqual(s.numeric_instance_id(s.parse_savedata(save)['objects'][3]['OnlineProducts128'][0]),fake)
                registry.write_text(json.dumps(records))
                # A design edited during normal play wins over the saved replay.
                fixture(save,real,real,extra_loadouts=[{'PresetName':'User normal-play edit','Products':[63],
                       'OnlineProducts128':[instance(real)]}])
                edited=s.parse_savedata(save)['objects'][3:]
                recovery.prepare_session(save)
                self.assertEqual(s.parse_savedata(save)['objects'][3:5],edited)

    def test_new_registered_title_stays_unseen_until_game_reveals_it(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            save = root / 'player.save'; fixture(save, 123456, 987654)
            registry_path = data / 'spawned-local-products.json'
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(s.register_local_variants([(3036, 0, 'BackupPlan')]), (1, 0))
                records = json.loads(registry_path.read_text())
                title_id = int(records[0]['InstanceID'], 16)
                self.assertIs(records[0]['RevealPending'], True)
                self.assertEqual(s.register_local_variants([(3036, 0, 'BackupPlan')]), (0, 1))
                # Exercise legacy save-based title reveal after reward delivery.
                records[0]['DeliveryPending'] = False
                registry_path.write_text(json.dumps(records))
                for _ in range(2):
                    recovery.prepare_session(save)
                    parsed = s.parse_savedata(save)
                    products_save_index = next(i for i, obj in enumerate(parsed['objects']) if obj.get('__type') == 'TAGame.ProductsSave_TA')
                    known = {s.numeric_instance_id(v) for v in parsed['objects'][products_save_index]['OnlineProductInstanceIDs128']}
                    self.assertNotIn(title_id, known)
                    self.assertIn(987654, known)
                    recovery.restore_session(save)
                    self.assertIs(json.loads(registry_path.read_text())[0]['RevealPending'], True)
                recovery.prepare_session(save)
                # Simulate the game's completed reveal: it persists the new title
                # in the known list, without a pending new-product entry.
                parsed = s.parse_savedata(save)
                products_save_index = next(i for i, obj in enumerate(parsed['objects']) if obj.get('__type') == 'TAGame.ProductsSave_TA')
                header, raw, table = s.read_envelope(save)
                known = [s.numeric_instance_id(v) for v in parsed['objects'][products_save_index]['OnlineProductInstanceIDs128']]
                table = s.set_instance_array(raw, table, products_save_index, 'OnlineProductInstanceIDs128', known + [title_id])
                struct.pack_into('<i', header, 20, len(raw) + 4)
                payload = bytes(header) + bytes(raw) + struct.pack('<i', len(table)) + b''.join(
                    s.write_ue3(kind) + struct.pack('<II', position, index) for kind, position, index in table)
                encrypted = s.aes_encrypt(payload)
                save.write_bytes(struct.pack('<II', len(encrypted), s.crc32(encrypted)) + encrypted)
                recovery.restore_session(save)
                self.assertIs(json.loads(registry_path.read_text())[0]['RevealPending'], False)
                recovery.prepare_session(save)
                parsed = s.parse_savedata(save)
                product_save = next(o for o in parsed['objects'] if o.get('__type') == 'TAGame.ProductsSave_TA')
                self.assertIn(title_id, {s.numeric_instance_id(v) for v in product_save['OnlineProductInstanceIDs128']})
                self.assertEqual(json.loads(registry_path.read_text())[0]['InstanceID'], records[0]['InstanceID'])
                self.assertEqual(parsed['properties']['Credits'], 12345)

    def test_offline_rewards_are_not_preinserted_before_game_acknowledgement(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            saves = [root / 'profile.save', root / 'profile_1.save']
            for index, save in enumerate(saves):
                fixture(save, 123456, 987654, {'GameVolume': 77 - index})
                os.utime(save, ns=(200_000_000_000 - index * 100, 200_000_000_000 - index * 100))
            registry_path = data / 'spawned-local-products.json'
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False), \
                    patch.object(s, 'locate_latest_save', return_value=saves[0]):
                s.register_local_variants([(23, 3, None), (4284, 14, None), (3036, 0, 'BackupPlan')])
                records = json.loads(registry_path.read_text())
                wanted = {int(record['InstanceID'], 16) for record in records}
                originals = {save: save.read_bytes() for save in saves}
                for _ in range(2):
                    self.assertEqual(recovery.prepare_session()['prepared'], 0)
                    for save in saves:
                        self.assertEqual(save.read_bytes(), originals[save])
                        parsed = s.parse_savedata(save)
                        active = {s.numeric_instance_id(parsed['objects'][index]['InstanceID'])
                                  for index in parsed['properties']['OnlineProducts']}
                        self.assertFalse(active & wanted)
                    recovery.restore_session(saves[0])
                    self.assertEqual(json.loads(registry_path.read_text()), records)
                # Simulate the relay's successful game ACK, then prepare again.
                # Confirmed items remain cacheable for equipped preset replay.
                for record in records: record['DeliveryPending'] = False
                registry_path.write_text(json.dumps(records))
                self.assertEqual(recovery.prepare_session()['prepared'], 6)
                for index, save in enumerate(saves):
                    parsed = s.parse_savedata(save)
                    active = {s.numeric_instance_id(parsed['objects'][i]['InstanceID']): parsed['objects'][i]
                              for i in parsed['properties']['OnlineProducts']}
                    self.assertTrue(wanted <= active.keys())
                    self.assertEqual(s.product_paint_id(parsed, active[int(records[1]['InstanceID'], 16)]), 14)
                    self.assertEqual(s.product_title_id(parsed, active[int(records[2]['InstanceID'], 16)]), 'BackupPlan')
                    self.assertEqual(parsed['properties']['Credits'], 12345)
                    self.assertEqual(parsed['properties']['GameVolume'], 77 - index)
                    self.assertEqual(save.stat().st_mtime_ns, 200_000_000_000 - index * 100)

    def test_inventory_edits_keep_newest_presets_and_settings_newest_in_rotating_saves(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            newest, older = root / 'profile.save', root / 'profile_1.save'
            fixture(newest, 123456, 987654, {'PresetName': 'New Fennec preset', 'CameraDistance': 290, 'GameVolume': 77})
            fixture(older, 123456, 987654, {'PresetName': 'Old preset', 'CameraDistance': 260, 'GameVolume': 10})
            os.utime(newest, ns=(200_000_000_000, 200_000_000_000))
            os.utime(older, ns=(100_000_000_000, 100_000_000_000))
            originals = {path: s.parse_savedata(path)['properties'] for path in (newest, older)}
            records = [s.local_product_document(4284, 0, 123456, 1234)]
            (data / 'spawned-local-products.json').write_text(json.dumps(records))
            def latest(): return max((newest, older), key=lambda path: path.stat().st_mtime_ns)
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False), \
                    patch.object(s, 'locate_all_saves', return_value=[newest, older]), patch.object(s, 'locate_latest_save', side_effect=latest):
                for _ in range(3):
                    recovery.restore_session()
                    self.assertEqual(latest(), newest)
                    recovery.prepare_session()
                    self.assertEqual(latest(), newest)
                    for path in (newest, older):
                        props = s.parse_savedata(path)['properties']
                        for name in ('PresetName', 'CameraDistance', 'GameVolume', 'Credits'):
                            self.assertEqual(props[name], originals[path][name])
                self.assertEqual(newest.stat().st_mtime_ns, 200_000_000_000)
                self.assertEqual(older.stat().st_mtime_ns, 100_000_000_000)
    def test_cleaned_inventory_is_prepared_before_launch_with_stable_ids_paints_and_titles(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            save = root / 'player.save'; fake, real = 123456, 987654
            fixture(save, fake, real)
            records = [s.local_product_document(4284, 0, fake, 1234),
                       s.local_product_document(23, 3, 222222, 1234),
                       s.local_product_document(3036, 0, 333333, 1234, 'BackupPlan')]
            registry = data / 'spawned-local-products.json'; registry.write_text(json.dumps(records))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False):
                recovery.restore_session(save)
                clean = s.parse_savedata(save)
                self.assertEqual(len(clean['properties']['OnlineProducts']), 1)
                before = save.read_bytes()
                result = recovery.prepare_session(save)
                self.assertEqual(result['prepared'], 3)
                self.assertEqual(next((root / 'RocketSwap Backups').glob('*-prepare-*.save')).read_bytes(), before)
                parsed = s.parse_savedata(save)
                products = {s.numeric_instance_id(parsed['objects'][index].get('InstanceID')): parsed['objects'][index]
                            for index in parsed['properties']['OnlineProducts']}
                self.assertEqual(set(products), {real, fake, 222222, 333333})
                self.assertEqual(s.product_paint_id(parsed, products[222222]), 3)
                self.assertEqual(s.product_title_id(parsed, products[333333]), 'BackupPlan')
                self.assertEqual(parsed['properties']['Credits'], 12345)
                prepared = save.read_bytes(); objects = len(parsed['objects'])
                self.assertEqual(recovery.prepare_session(save)['prepared'], 0)
                self.assertEqual(save.read_bytes(), prepared)
                for _ in range(3):
                    recovery.restore_session(save)
                    self.assertEqual(recovery.prepare_session(save)['prepared'], 3)
                    self.assertEqual(len(s.parse_savedata(save)['objects']), objects)
                recovery.restore_session(save)
                self.assertEqual(len(s.parse_savedata(save)['properties']['OnlineProducts']), 1)
                self.assertEqual(json.loads(registry.read_text()), records)

    def test_preparation_refuses_running_game_and_invalid_selection_without_modifying_save(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            save = root / 'player.save'; fixture(save, 123456, 987654)
            registry = data / 'spawned-local-products.json'; registry.write_text(json.dumps([{'ProductID': 3036, 'InstanceID': uuid.uuid4().hex}]))
            original = save.read_bytes()
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}):
                with patch.object(recovery, 'game_running', return_value=True), self.assertRaises(OSError): recovery.prepare_session(save)
                with patch.object(recovery, 'game_running', return_value=False), self.assertRaises(ValueError): recovery.prepare_session(save)
            self.assertEqual(save.read_bytes(), original)

    def test_default_preparation_covers_rotating_caches_of_active_profile_only(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            saves = [root / name for name in ('profile.save', 'profile_1.save', 'profile_2.save', 'another.save')]
            for save in saves: fixture(save, 123456, 987654)
            unrelated = saves[-1].read_bytes()
            record = s.local_product_document(23, 3, 222222, 1234)
            (data / 'spawned-local-products.json').write_text(json.dumps([record]))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False), \
                    patch.object(s, 'locate_latest_save', return_value=saves[1]):
                self.assertEqual(recovery.prepare_session()['prepared'], 3)
            for save in saves[:-1]:
                parsed = s.parse_savedata(save)
                self.assertTrue(any(s.numeric_instance_id(parsed['objects'][index].get('InstanceID')) == 222222
                    for index in parsed['properties']['OnlineProducts']))
            self.assertEqual(saves[-1].read_bytes(), unrelated)
    def test_cleans_inventory_notifications_and_equipment_but_keeps_choices_and_real_progress(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            fake, real = uuid.uuid4().int, uuid.uuid4().int
            choices = [{'ProductID': 4284, 'InstanceID': uuid.UUID(int=fake).hex}]
            registry = data / 'spawned-local-products.json'; registry.write_text(json.dumps(choices))
            save = root / 'player.save'; fixture(save, fake, real)
            original = save.read_bytes()
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(recovery.restore_session(save)['removed'], 1)
                self.assertEqual(json.loads(registry.read_text()), choices)
                checked = s.parse_savedata(save)
                self.assertEqual(checked['properties']['Credits'], 12345)
                self.assertEqual(checked['properties']['OnlineProducts'], [0])
                self.assertEqual(s.numeric_instance_id(checked['objects'][0]['InstanceID']), real)
                self.assertEqual(s.numeric_instance_id(checked['objects'][2]['LastUnlockDisplayId128']), 0)
                loadout = checked['objects'][3]
                self.assertEqual(loadout['Products'], [23, 63])
                self.assertEqual(s.numeric_instance_id(loadout['OnlineProducts128'][1]), real)
                self.assertNotEqual(s.numeric_instance_id(loadout['OnlineProducts128'][0]), fake)
                backup = next((root / 'RocketSwap Backups').glob('*.save'))
                self.assertEqual(backup.read_bytes(), original)
                clean = save.read_bytes()
                recovery.restore_session(save)
                self.assertEqual(save.read_bytes(), clean)

    def test_removed_selection_is_still_cleaned_from_session_ownership_ledger(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            fake = uuid.uuid4().int; save = root / 'player.save'; fixture(save, fake, uuid.uuid4().int)
            (data / 'spawned-local-products.json').write_text('[]')
            records = [{'ProductID': 4284, 'InstanceID': uuid.UUID(int=fake).hex}]
            ledger = data / 'local-product-session.json'; ledger.write_text(json.dumps(records))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(recovery.restore_session(save)['removed'], 1)
                self.assertEqual(json.loads(ledger.read_text()), records)

    def test_running_game_and_newer_session_are_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            save = root / 'player.save'; save.write_bytes(b'unchanged')
            (data / 'session-owner.json').write_text(json.dumps({'token': 'new-session'}))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=True):
                with self.assertRaises(OSError): recovery.restore_session(save)
                self.assertEqual(save.read_bytes(), b'unchanged')
            with patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(recovery.restore_inventory(data, save, 'old-session'), 0)
                self.assertEqual(save.read_bytes(), b'unchanged')

    def test_webcache_restores_only_verified_owned_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); intro = root / 'IntroLogo'; backup = intro / 'TransactionOriginal'; backup.mkdir(parents=True)
            cache = root / 'TAGame' / 'Cache' / 'WebCache'; cache.mkdir(parents=True)
            (cache / 'image').write_bytes(b'discord ad'); (backup / 'image').write_bytes(b'original')
            marker = intro / 'installed.json'
            record = {'name': 'image', 'originalSha256': recovery.digest(backup / 'image'),
                      'installedSha256': recovery.digest(cache / 'image')}
            marker.write_text(json.dumps({'webCache': str(cache), 'files': [record]}))
            with patch.object(recovery, 'game_running', return_value=False):
                self.assertEqual(recovery.restore_webcache(root), 1)
                self.assertEqual((cache / 'image').read_bytes(), b'original')
                self.assertFalse(marker.exists())
                # Issues 219 and 221: the game downloaded a newer picture over the
                # branded one. Keep it and finish, or every later launch is blocked.
                marker.write_text(json.dumps({'webCache': str(cache), 'files': [record]}))
                (cache / 'image').write_bytes(b'new game cache')
                self.assertEqual(recovery.restore_webcache(root), 0)
                self.assertEqual((cache / 'image').read_bytes(), b'new game cache')
                self.assertFalse(marker.exists())
                # Anything that is not a readable file proves nothing, so it still blocks.
                marker.write_text(json.dumps({'webCache': str(cache), 'files': [record]}))
                (cache / 'image').unlink(); (cache / 'image').mkdir()
                with self.assertRaises(OSError): recovery.restore_webcache(root)
                self.assertTrue(marker.exists())
                (cache / 'image').rmdir(); (cache / 'image').write_bytes(b'discord ad')
                with patch.object(recovery, 'digest', side_effect=PermissionError(13, 'Permission denied')):
                    with self.assertRaises(OSError): recovery.restore_webcache(root)
                self.assertTrue(marker.exists())
                self.assertEqual((cache / 'image').read_bytes(), b'discord ad')

    def test_parent_exit_watchdog_cleans_a_disposable_session(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            fake = uuid.uuid4().int; save = root / 'player.save'; fixture(save, fake, uuid.uuid4().int)
            (data / 'spawned-local-products.json').write_text(json.dumps([{'ProductID': 4284, 'InstanceID': uuid.UUID(int=fake).hex}]))
            kernel = ctypes.WinDLL('kernel32', use_last_error=True)
            kernel.CreateEventW.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_bool, ctypes.c_wchar_p]
            kernel.CreateEventW.restype = ctypes.c_void_p
            kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
            kernel.CloseHandle.argtypes = [ctypes.c_void_p]
            name = 'Local\\RocketSwapRS.SaveSessionReady.Test.' + uuid.uuid4().hex
            event = kernel.CreateEventW(None, True, False, name)
            parent = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(300)'], creationflags=subprocess.CREATE_NO_WINDOW)
            code = "import sys; from pathlib import Path; sys.path.insert(0,sys.argv[1]); import spawn_item as s,session_recovery as r; r.game_running=lambda **kwargs:False; s.locate_all_saves=lambda:[Path(sys.argv[2])]; r.watch_session(int(sys.argv[3]),sys.argv[4])"
            env = dict(os.environ, LOCALAPPDATA=directory)
            watcher = subprocess.Popen([sys.executable, '-c', code, str(Path(s.__file__).parent), str(save), str(parent.pid), name],
                env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
            try:
                self.assertEqual(kernel.WaitForSingleObject(event, 10000), 0)
                self.assertIsNone(watcher.poll())
                parent.terminate(); parent.wait(timeout=5)
                stdout, stderr = watcher.communicate(timeout=10)
                self.assertEqual(watcher.returncode, 0, stderr.decode())
                self.assertEqual(len(s.parse_savedata(save)['properties']['OnlineProducts']), 1)
                self.assertFalse((data / 'session-owner.json').exists())
            finally:
                if parent.poll() is None: parent.kill(); parent.wait()
                if watcher.poll() is None: watcher.kill(); watcher.wait()
                kernel.CloseHandle(event)


class BlockedSaveFolder(unittest.TestCase):
    """Issue 179: Windows refuses new files in a save folder that does exist."""
    def session(self, refuse):
        import builtins
        real_open = builtins.open
        def guarded(file, mode='r', *args, **kwargs):
            if refuse and 'w' in mode and str(file).startswith(str(self.saves)): raise refuse(file)
            return real_open(file, mode, *args, **kwargs)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            self.saves = root / 'SaveData'; self.saves.mkdir()
            save = self.saves / 'profile.save'; fixture(save, 123456, 987654); before = save.read_bytes()
            (data / 'spawned-local-products.json').write_text(json.dumps([s.local_product_document(4284, 0, 123456, 1234)]))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}), patch.object(recovery, 'game_running', return_value=False), \
                 patch('builtins.open', guarded), patch('io.open', guarded):
                try: return recovery.prepare_session(save)
                finally:
                    self.assertEqual(save.read_bytes(), before)
                    self.assertEqual([p.name for p in self.saves.iterdir() if p.name != 'RocketSwap Backups'], ['profile.save'])

    def test_a_refused_new_file_names_the_windows_setting(self):
        for refuse in (lambda file: FileNotFoundError(2, 'No such file or directory', str(file)),
                       lambda file: PermissionError(13, 'Permission denied', str(file))):
            with self.assertRaises(ValueError) as caught: self.session(refuse)
            self.assertEqual(caught.exception.outcome, 'write_blocked')
            self.assertIn('[RS-S09]', str(caught.exception))
            self.assertNotIn('SaveData\\', json.dumps(caught.exception.diagnostic()))

    def test_other_errors_and_a_normal_session_are_unchanged(self):
        with self.assertRaises(OSError) as caught: self.session(lambda file: OSError(28, 'No space left on device', str(file)))
        self.assertEqual(caught.exception.errno, 28)
        self.assertIs(self.session(None)['success'], True)
        with tempfile.TemporaryDirectory() as directory:
            for missing in (Path(directory) / 'gone' / 'new.save', Path(directory) / 'new.save'):
                other = Path(directory) / 'gone' / 'source.save'
                with self.assertRaises(FileNotFoundError), recovery.creating(missing):
                    open(missing if missing.parent.name == 'gone' else other, 'wb' if missing.parent.name == 'gone' else 'rb')


class NoSaveYet(unittest.TestCase):
    """Report 30: saved spawned items but no save anywhere must not block launch."""
    def test_missing_save_warns_and_keeps_items_for_next_launch(self):
        import save_profiles
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); data = root / 'RocketSwapRS'; data.mkdir()
            documents = root / 'Documents'; documents.mkdir()
            registry_path = data / 'spawned-local-products.json'
            records = [s.local_product_document(4284, 0, 123456, 1234)]
            registry_path.write_text(json.dumps(records))
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}),                  patch.object(recovery, 'game_running', return_value=False),                  save_profiles.using(documents=[str(documents)]):
                result = recovery.prepare_session()
            self.assertIs(result['success'], True)
            self.assertIn('[RS-S08]', result['warning'])
            self.assertEqual(json.loads(registry_path.read_text()), records)

    def test_an_explicit_save_that_is_missing_still_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); (root / 'RocketSwapRS').mkdir()
            with patch.dict(os.environ, {'LOCALAPPDATA': directory}),                  patch.object(recovery, 'game_running', return_value=False):
                with self.assertRaises(Exception):
                    recovery.prepare_session(root / 'missing.save')


if __name__ == '__main__': unittest.main()
