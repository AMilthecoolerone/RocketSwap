"""Remove session-only products and WebCache branding without deleting RS selections."""
import contextlib
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time
import uuid

import local_product_registry as registry


@contextlib.contextmanager
def creating(path):
    """Explain a new file or folder that Windows refused in the save folder.

    Controlled folder access can answer "file not found" or "access denied" when
    a program it does not know creates a file in Documents. The save folder does
    exist then, so "a required file is missing" sent players the wrong way
    (issue 179). Any other failure keeps its own error.
    """
    try:
        yield
    except (FileNotFoundError, PermissionError) as error:
        if (error.filename is None or os.path.normcase(os.path.abspath(error.filename)) != os.path.normcase(os.path.abspath(path))
                or path.exists() or not path.parent.is_dir()):
            raise
        from nixwrap.save_file._validation import SaveProblem
        raise SaveProblem('write_blocked', 'save_folder_write', type(error).__name__, errno=error.errno) from error


class GameProcessBlocked(OSError):
    def __init__(self, api=None, winerror=None):
        self.api = api
        super().__init__('Windows could not check whether Rocket League is running. Retry after closing the game.'
                         if api else 'Close Rocket League before restoring its normal inventory and WebCache.')
        self.winerror = winerror

    def diagnostic(self):
        if self.api:
            return dict(stage='game_process_check', result='check_failed', api=self.api, winerror=self.winerror)
        return dict(stage='game_process_check', result='game_running', process='RocketLeague.exe')


def game_running(*, raise_on_error=False):
    def failed(api):
        if raise_on_error:
            raise GameProcessBlocked(api, ctypes.get_last_error())
        return True

    from ctypes import wintypes as w
    class Entry(ctypes.Structure):
        _fields_ = [('size', w.DWORD), ('usage', w.DWORD), ('pid', w.DWORD),
                    ('heap', ctypes.c_void_p), ('module', w.DWORD), ('threads', w.DWORD),
                    ('parent', w.DWORD), ('priority', w.LONG), ('flags', w.DWORD), ('name', w.WCHAR * 260)]
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]
    kernel.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
    kernel.Process32FirstW.argtypes = [ctypes.c_void_p, ctypes.POINTER(Entry)]
    kernel.Process32NextW.argtypes = [ctypes.c_void_p, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel.CreateToolhelp32Snapshot(2, 0)
    if handle in (None, ctypes.c_void_p(-1).value):
        return failed('CreateToolhelp32Snapshot')
    try:
        entry = Entry(); entry.size = ctypes.sizeof(entry)
        more = kernel.Process32FirstW(handle, ctypes.byref(entry))
        if not more:
            return failed('Process32FirstW')
        while more:
            if entry.name.lower() == 'rocketleague.exe': return True
            more = kernel.Process32NextW(handle, ctypes.byref(entry))
        # ERROR_NO_MORE_FILES is the normal end of a successful enumeration.
        return False if ctypes.get_last_error() == 18 else failed('Process32NextW')
    finally: kernel.CloseHandle(handle)


def require_closed():
    if game_running(raise_on_error=True):
        raise GameProcessBlocked()


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def scrub_references(path, wanted):
    import spawn_item as s
    parsed = s.parse_savedata(path)
    header, data, table = s.read_envelope(path)
    fallback = {}
    for obj in parsed['objects']:
        if obj.get('__type') != 'TAGame.Loadout_TA': continue
        for slot, (product, ident) in enumerate(zip(obj.get('Products', []), obj.get('OnlineProducts128', []))):
            if product > 0 and s.numeric_instance_id(ident) not in wanted:
                fallback.setdefault(slot, (product, ident))
    edits = []
    for kind, position, index in table:
        obj = parsed['objects'][index]
        if obj.get('__type') not in ('TAGame.Loadout_TA', 'TAGame.ProductsSave_TA'): continue
        cursor = position
        properties = {}
        while True:
            name, after_name = s.read_ue3(data, cursor)
            if name == 'None': break
            tag, after_tag = s.read_ue3(data, after_name)
            length = struct.unpack_from('<i', data, after_tag)[0]
            value = after_tag + 8
            decoded, end = s._parse_value(data, value, tag, length)
            properties[name] = (tag, length, value, after_tag, decoded)
            cursor = end
        for name in ('OnlineProducts128', 'OnlineProductInstanceIDs128', 'NewProductIDs128'):
            if name not in properties: continue
            tag, length, value, length_pos, decoded = properties[name]
            if tag != 'ArrayProperty' or not isinstance(decoded, list): raise ValueError('Unsupported inventory instance array.')
            count = struct.unpack_from('<i', data, value)[0]
            cursor = value + 4; kept = []; removed = 0
            for slot in range(count):
                start = cursor
                ident, cursor = s.parse_property_stream(data, cursor)
                raw = bytearray(data[start:cursor])
                if s.numeric_instance_id(ident) in wanted:
                    if name != 'OnlineProducts128': removed += 1; continue
                    product, replacement = fallback.get(slot, (23 if slot == 0 else 0, {'UpperBits': 0, 'LowerBits': 23 if slot == 0 else 0}))
                    scan = 0
                    while True:
                        field, nend = s.read_ue3(raw, scan)
                        if field == 'None': break
                        field_tag, tend = s.read_ue3(raw, nend)
                        size = struct.unpack_from('<i', raw, tend)[0]; field_value = tend + 8
                        if field in ('UpperBits', 'LowerBits'):
                            if field_tag != 'QWordProperty' or size != 8: raise ValueError('Unsupported loadout instance ID.')
                            struct.pack_into('<Q', raw, field_value, int(replacement.get(field, 0)))
                        _, scan = s._parse_value(raw, field_value, field_tag, size)
                    if 'Products' in properties:
                        _, _, products_value, _, products = properties['Products']
                        if slot < len(products): struct.pack_into('<i', data, products_value + 4 + slot * 4, product)
                kept.append(bytes(raw))
            replacement = struct.pack('<i', count - removed) + b''.join(kept)
            edits.append((value, value + length, replacement, length_pos))
        if 'LastUnlockDisplayId128' in properties:
            tag, length, value, _, decoded = properties['LastUnlockDisplayId128']
            if isinstance(decoded, dict) and s.numeric_instance_id(decoded) in wanted:
                _, scan = s.read_ue3(data, value)
                if struct.unpack_from('<I', data, scan)[0] == s.OBJHEADER: scan += 4
                while True:
                    field, nend = s.read_ue3(data, scan)
                    if field == 'None': break
                    field_tag, tend = s.read_ue3(data, nend)
                    size = struct.unpack_from('<i', data, tend)[0]; field_value = tend + 8
                    if field in ('UpperBits', 'LowerBits'): struct.pack_into('<Q', data, field_value, 0)
                    _, scan = s._parse_value(data, field_value, field_tag, size)
    for start, end, value, length_pos in sorted(edits, reverse=True):
        delta = len(value) - (end - start)
        data[start:end] = value
        struct.pack_into('<i', data, length_pos, len(value))
        table = [(kind, pos + (delta if pos >= end else 0), index) for kind, pos, index in table]
    struct.pack_into('<i', header, 20, len(data) + 4)
    payload = bytes(header) + bytes(data) + struct.pack('<i', len(table)) + b''.join(
        s.write_ue3(kind) + struct.pack('<II', pos, index) for kind, pos, index in table)
    encrypted = s.aes_encrypt(payload)
    path.write_bytes(struct.pack('<II', len(encrypted), s.crc32(encrypted)) + encrypted)
    checked = s.parse_savedata(path)
    for obj in checked['objects']:
        for name in ('OnlineProducts128', 'OnlineProductInstanceIDs128', 'NewProductIDs128'):
            if any(s.numeric_instance_id(ident) in wanted for ident in obj.get(name, [])):
                raise ValueError('A session product remains referenced by the save.')


NO_SAVE_WARNING = ('No Rocket League save was found, so your saved spawned items were not added this time. '
                   'Rocket League creates its save when it starts; they will be added on your next launch. [RS-S08]')


def prepare_session(selected_save=None):
    import spawn_item as s
    import save_recovery_targets as targets
    from nixwrap.save_file._validation import read_save
    root = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS'
    require_closed()
    if selected_save:
        from nixwrap.save_file._validation import read_save
        read_save(selected_save)
    import game_preset_slots
    game_preset_slots.recover_pending(root,selected_save=selected_save)
    with registry.locked(root / 'session-cleanup.lock'):
        records = registry.update(root / 'spawned-local-products.json')
        if not records: return {'success': True, 'prepared': 0}
        if any(isinstance(r, dict) and s.is_fake_drop_product(int(r.get('ProductID', 0) or 0)) and
               not s.has_local_drop_prefix(r.get('InstanceID')) for r in records):
            records = registry.update(
                root / 'spawned-local-products.json',
                lambda current: s.migrate_legacy_drop_records(current)[0],
            )
        fake_credits_active = False
        try:
            appearance_cfg = root / 'Appearance' / 'settings.json'
            if appearance_cfg.exists():
                raw_cfg = json.loads(appearance_cfg.read_text('utf-8'))
                fake_credits_active = bool(raw_cfg.get('fakeCreditsDisclaimerAccepted', False)) and bool(
                    raw_cfg.get('creditsEnabled', False) or raw_cfg.get('tournamentCreditsEnabled', False)
                )
        except Exception:
            fake_credits_active = False
        if not fake_credits_active:
            records = [r for r in records if r.get('FakeShopPurchase') is not True]
            if not records: return {'success': True, 'prepared': 0}
        # New offline selections must first arrive as acknowledged rewards.
        # Pre-inserting them in the save makes RewardResult see duplicates and
        # suppresses the NEW ITEM reveal. Keep confirmed items cached for presets.
        cached_records = [record for record in records if record.get('DeliveryPending') is not True]
        try:
            latest = Path(selected_save) if selected_save else s.locate_latest_save()
        except FileNotFoundError as error:
            # Report 30: saved spawned items, but no save anywhere (Documents
            # moved, cloud sync reset). Launching creates the save, so do not
            # block it; the items stay registered for the next launch.
            if selected_save or 'No Rocket League save was found' not in str(error): raise
            return {'success': True, 'prepared': 0, 'registered': 0, 'warning': NO_SAVE_WARNING}
        stem = latest.stem[:-2] if latest.stem.endswith(('_1', '_2')) else latest.stem
        # Rocket League can select the base cache or either rotating cache.
        # Prepare the active profile's family, rather than only newest mtime.
        import save_profiles
        sources = [latest] if selected_save else save_profiles.family_paths(latest)
        stages = [];snapshots={}
        try:
            for source in sources:
                require_closed()
                source_stat = source.stat()
                snapshots[source]=read_save(source)
                before = snapshots[source].sha256
                stage = source.with_name(source.name + '.prepare-' + uuid.uuid4().hex)
                stages.append([source, stage, before, 0, source_stat])
                with creating(stage): stages[-1][3] = s.build_registered(source, cached_records, stage)
                import car_preset
                import preset_recovery
                replayed = preset_recovery.replay(root, stage, source, records)
                if replayed and not stages[-1][3]: stages[-1][3] = 1
                # Preset codes now occupy normal garage slots. Legacy auto-equip
                # markers are retained for migration, but never reassert a car.
            def merge(owned):
                known = {uuid.UUID(str(item['InstanceID'])).hex for item in owned}
                for record in records:
                    ident = uuid.UUID(str(record['InstanceID'])).hex
                    if ident not in known: owned.append(record); known.add(ident)
                return owned
            # Record ownership before commit, including instances already cached.
            registry.update(root / 'local-product-session.json', merge)
            for source, stage, before, prepared, source_stat in stages:
                if not prepared: continue
                backup = source.parent / 'RocketSwap Backups' / (source.stem + '-prepare-' + uuid.uuid4().hex + '.save')
                with creating(backup.parent): backup.parent.mkdir(exist_ok=True)
                with creating(backup): shutil.copyfile(source, backup)
                require_closed()
                if digest(source) != before or digest(backup) != before or source.stat().st_mtime_ns != source_stat.st_mtime_ns:
                    raise OSError('The game save changed during inventory preparation; it was preserved.')
                # The game rotates saves and discovers the latest by mtime.
                # Editing inventory must never promote an older settings/preset
                # snapshot above the save that the game most recently wrote.
                os.utime(stage, ns=(source_stat.st_atime_ns, source_stat.st_mtime_ns))
                nonce=targets.record_mutation(root,source,records,snapshots[source],stage,backup,'prepare')
                require_closed();snapshots[source].revalidate()
                os.replace(stage, source)
                targets.mark(root,source,nonce)
            return {'success': True, 'prepared': sum(row[3] for row in stages), 'registered': len(records)}
        finally:
            for _, stage, _, _, _ in stages: stage.unlink(missing_ok=True)


def restore_inventory(root, selected_save=None, owner_token=None, only_instances=None):
    import spawn_item as s
    import save_recovery_targets as targets
    require_closed()
    with registry.locked(root / 'session-cleanup.lock'):
        if owner_token and json.loads((root / 'session-owner.json').read_text()).get('token') != owner_token: return 0
        records = registry.update(root / 'spawned-local-products.json') + registry.update(root / 'local-product-session.json')
        managed=targets.cleanup_targets(root,records,selected_save)
        removed = 0
        revealed_titles = set()
        for target in managed:
            source=target['source'];snapshot=target['snapshot']
            ids=list(targets.normalized(target['owned']))
            if only_instances is not None:ids=[i for i in ids if i in only_instances]
            wanted={int(i,16) for i in ids}
            require_closed()
            source_stat = source.stat()
            parsed = snapshot.parsed
            active = parsed['properties'].get('OnlineProducts', [])
            active_ids = {s.numeric_instance_id(parsed['objects'][index].get('InstanceID')) for index in active}
            for obj in parsed['objects']:
                if obj.get('__type') != 'TAGame.ProductsSave_TA': continue
                known = {s.numeric_instance_id(value) for value in obj.get('OnlineProductInstanceIDs128', [])}
                unseen = {s.numeric_instance_id(value) for value in obj.get('NewProductIDs128', [])}
                revealed_titles.update(active_ids & (known - unseen) & wanted)
            inventory_match = any(s.numeric_instance_id(parsed['objects'][index].get('InstanceID')) in wanted for index in active)
            reference_match = any(s.numeric_instance_id(ident) in wanted
                for obj in parsed['objects'] for name in ('OnlineProducts128', 'OnlineProductInstanceIDs128', 'NewProductIDs128')
                for ident in obj.get(name, []))
            if not inventory_match and not reference_match: continue
            before = snapshot.sha256
            stage = source.with_name(source.name + '.session-' + uuid.uuid4().hex)
            try:
                with creating(stage): count = s.remove_instances(source, ids, stage)
                scrub_references(stage, wanted)
                if digest(stage) == before: continue
                import preset_recovery
                preset_recovery.remember(root, source, parsed, s.parse_savedata(stage), wanted)
                backup = source.parent / 'RocketSwap Backups' / (source.stem + '-session-' + uuid.uuid4().hex + '.save')
                with creating(backup.parent): backup.parent.mkdir(exist_ok=True)
                with creating(backup): shutil.copyfile(source, backup)
                require_closed()
                if digest(source) != before or digest(backup) != before or source.stat().st_mtime_ns != source_stat.st_mtime_ns:
                    raise OSError('The game save changed during cleanup; it was preserved.')
                os.utime(stage, ns=(source_stat.st_atime_ns, source_stat.st_mtime_ns))
                nonce=targets.record_mutation(root,source,target['owned'],snapshot,stage,backup,'cleanup')
                require_closed();snapshot.revalidate()
                if owner_token and json.loads((root/'session-owner.json').read_text()).get('token')!=owner_token:
                    from nixwrap.save_file._validation import SaveProblem
                    raise SaveProblem('recovery_pending','cleanup_owner','A newer session owns recovery')
                os.replace(stage, source)
                targets.mark(root,source,nonce,'cleaned')
                removed += count
            finally: stage.unlink(missing_ok=True)
        # Keep the ownership ledger: removed selections can still occur in an
        # older local/cloud cache. Only the selection registry drives replay.
        if revealed_titles:
            def acknowledge(products):
                for record in products:
                    if record.get('ProductID') == 3036 and record.get('RevealPending') is True and \
                            uuid.UUID(record['InstanceID']).int in revealed_titles:
                        record['RevealPending'] = False
                return products
            registry.update(root / 'spawned-local-products.json', acknowledge)
        return removed


def restore_webcache(root):
    require_closed()
    marker = root / 'IntroLogo' / 'installed.json'
    if not marker.is_file(): return 0
    journal = json.loads(marker.read_text(encoding='utf-8-sig'))
    cache = Path(journal['webCache'])
    if cache.name.lower() != 'webcache' or cache.parent.name.lower() != 'cache': raise ValueError('Unexpected WebCache recovery folder.')
    restored = 0
    for record in journal['files']:
        name = record['name']
        if not name or name in ('.', '..') or any(c in name for c in '/\\:\x00'): raise ValueError('Unsafe WebCache recovery name.')
        live = cache / name; backup = root / 'IntroLogo' / 'TransactionOriginal' / name
        original = record['originalSha256'].lower()
        # WebCache is disposable: the launcher can delete it between sessions.
        # A missing branded file needs no restoration or resurrection.
        if not live.exists(): continue
        if live.is_file() and digest(live) == original: continue
        if not live.is_file(): raise OSError('A branded WebCache entry is no longer a file; recovery was preserved.')
        # The game also downloads newer pictures over branded ones. That file is
        # the game's own and the branding is already gone, so leave it alone.
        if digest(live) != record['installedSha256'].lower(): continue
        if not backup.is_file() or digest(backup) != original:
            raise OSError('The WebCache recovery backup is missing or failed verification; recovery was preserved.')
        stage = live.with_name(live.name + '.session-restore')
        try:
            shutil.copyfile(backup, stage); require_closed()
            if digest(stage) != original or digest(live) != record['installedSha256'].lower(): raise OSError('WebCache changed during cleanup.')
            os.replace(stage, live); restored += 1
        finally: stage.unlink(missing_ok=True)
    marker.unlink(missing_ok=True)
    return restored


def restore_session(selected_save=None, owner_token=None):
    require_closed()
    root = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS'
    import game_preset_slots
    if selected_save:
        from nixwrap.save_file._validation import read_save
        read_save(selected_save)
    game_preset_slots.recover_pending(root,owner_token,selected_save)
    removed = restore_inventory(root, selected_save, owner_token)
    with registry.locked(root / 'session-cleanup.lock'):
        if owner_token and json.loads((root / 'session-owner.json').read_text()).get('token') != owner_token:
            return {'success': True, 'superseded': True}
        restored = restore_webcache(root)
    return {'success': True, 'removed': removed, 'restoredWebCacheFiles': restored,'scopedRecovery':True}


def watch_failure(root,token,error):
    """Keep one private, deduplicated pending result for the current owner."""
    from nixwrap.save_file._validation import SaveProblem
    detail=error.diagnostic() if isinstance(error,(SaveProblem,GameProcessBlocked)) else dict(stage='watchdog_recovery',detail=type(error).__name__+': '+str(error))
    path=root/'session-recovery-pending.json'
    with registry.locked(root/'session-cleanup.lock'):
        owner=root/'session-owner.json'
        if not owner.exists() or json.loads(owner.read_text()).get('token')!=token:return
        value=dict(owner=token,diagnostic=detail)
        old=registry.update(path)
        if old!=[value]:registry.update(path,lambda _:[value])


def watch_session(parent_id, ready_event):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_bool, ctypes.c_uint32]
    kernel.OpenProcess.restype = ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    parent = kernel.OpenProcess(0x100000, False, parent_id)
    if not parent and ctypes.get_last_error() not in (87, 1168): raise ctypes.WinError(ctypes.get_last_error())
    root = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS'; root.mkdir(parents=True, exist_ok=True)
    owner = root / 'session-owner.json'; token = uuid.uuid4().hex
    if not parent and owner.is_file():
        try:
            previous = kernel.OpenProcess(0x100000, False, json.loads(owner.read_text())['parent'])
            if previous:
                alive = kernel.WaitForSingleObject(previous, 0) == 258
                kernel.CloseHandle(previous)
                if alive: return
        except (OSError, ValueError, KeyError): pass
    with registry.locked(root / 'session-cleanup.lock'):
        stage = owner.with_name(owner.name + '.' + token)
        stage.write_text(json.dumps({'parent': parent_id, 'watcher': os.getpid(), 'token': token})); os.replace(stage, owner)
    kernel.OpenEventW.argtypes = [ctypes.c_uint32, ctypes.c_bool, ctypes.c_wchar_p]; kernel.OpenEventW.restype = ctypes.c_void_p
    kernel.SetEvent.argtypes = [ctypes.c_void_p]
    event = kernel.OpenEventW(2, False, ready_event)
    if event: kernel.SetEvent(event); kernel.CloseHandle(event)
    try:
        if parent: kernel.WaitForSingleObject(parent, 0xFFFFFFFF)
        deadline = time.monotonic() + 43200
        delay=.5
        while time.monotonic() < deadline:
            if json.loads(owner.read_text()).get('token') != token: return
            if not game_running():
                try:
                    restore_session(owner_token=token)
                    with registry.locked(root / 'session-cleanup.lock'):
                        if json.loads(owner.read_text()).get('token') == token:
                            registry.update(root/'session-recovery-pending.json',lambda records:[r for r in records if r.get('owner')!=token])
                            owner.unlink(missing_ok=True)
                    return
                except (OSError, ValueError) as error:
                    watch_failure(root,token,error)
                    delay=min(30,delay*2)
            time.sleep(delay)
    finally:
        if parent: kernel.CloseHandle(parent)


def watchdog_image(source):
    # An independent watcher may run long after the app exits. Keep its exact
    # build in app data so its mapped image cannot block repair or an update.
    version = digest(source)
    runtime = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS' / 'WatchdogRuntime'
    folder = runtime / version
    for directory in (runtime.parent, runtime, folder):
        directory.mkdir(exist_ok=True)
        if directory.is_symlink() or directory.is_junction():
            raise OSError('The watchdog runtime folder is redirected.')
    image = folder / source.name
    if image.is_symlink() or image.is_junction():
        raise OSError('The watchdog runtime image is redirected.')
    if not image.is_file():
        stage = folder / (uuid.uuid4().hex + '.part')
        try:
            shutil.copyfile(source, stage)
            if digest(stage) != version:
                raise OSError('The staged watchdog image failed verification.')
            try:
                stage.rename(image)
            except FileExistsError:
                # Another RocketSwap copy prepared the same build concurrently.
                pass
        finally:
            stage.unlink(missing_ok=True)
    return image, version


def open_watchdog_image(image):
    import msvcrt
    from ctypes import wintypes as w
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE]
    kernel.CreateFileW.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]
    # Verify with a read handle that denies changes until CreateProcess returns.
    handle = kernel.CreateFileW(str(image), 0x80000000, 1, None, 3, 0x00200000, None)
    if handle in (None, ctypes.c_void_p(-1).value):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        descriptor = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except OSError:
        kernel.CloseHandle(handle)
        raise
    return os.fdopen(descriptor, 'rb')


def prune_watchdog_images(active):
    for folder in active.parent.parent.iterdir():
        if (folder == active.parent or not re.fullmatch(r'[0-9a-f]{64}', folder.name)
                or folder.is_symlink() or folder.is_junction()):
            continue
        image = folder / active.name
        try:
            if image.is_symlink() or image.is_junction():
                continue
            if image.exists() and time.time() - image.stat().st_mtime < 86400:
                continue
            image.unlink(missing_ok=True)
            folder.rmdir()
        except OSError:
            # An older watcher still owns its image. Try again on a later startup.
            pass


def launch_watch(parent_id, ready_event):
    if not getattr(sys, 'frozen', False): return watch_session(parent_id, ready_event)
    import save_profiles
    context=save_profiles.current()
    arguments=['--platform',context.platform]
    if context.account:arguments+=['--account-id',context.account]
    if context.profile:arguments+=['--profile',context.profile]
    for document in context.documents:arguments+=['--documents-root',str(document)]
    def start(image):
        subprocess.Popen([str(image), '--watch-session', str(parent_id), '--watch-child', '--ready-event', ready_event]+arguments,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         env=dict(os.environ, PYINSTALLER_RESET_ENVIRONMENT='1'),
                         creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
    source = Path(sys.executable)
    try:
        image, version = watchdog_image(source)
        with open_watchdog_image(image) as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest() != version:
                raise OSError('The cached watchdog image failed verification.')
            start(image)
    except OSError:
        # Preserve recovery on systems whose application control only permits
        # the original installed path. Repair can resume at the next startup.
        start(source)
        return
    try:
        prune_watchdog_images(image)
    except OSError:
        pass
