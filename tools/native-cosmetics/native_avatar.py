"""Native avatar package preparation and verified session recovery."""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import uuid

from avatar_movie import patch_movie, portrait
import rl_upk_editor as editor
from rocketswap_car_colors_patcher import repair_alignment
from prepared_cache import PreparedCache

STOCK = {
    'GFxShell_SF.upk': '10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c',
    'Startup.upk': '062682f1c9c5bca132b5aaca18c68fc0df5743ad3a2fdac420566fe18fb644b1',
    'GFX_StartMenu_SF.upk': '355d5308a147686fde9cd26a8ccd1c088fe45424a839522c11f57e61151ff715',
    'GFX_PlayMenuV4_SF.upk': 'c7fa844bf7436cb176428ae69ca928bfe2491f56ba4af03efef38f3ce0e2d092',
}
SHELL = '9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5'
UPDATED_SHELL = 'daa5cd5d3fbb823be0104ab8517347c90c310b0e94f46a3c849e3e351be99356'
# Verified export/movie layouts from Rocket League 10897. Each session journals
# the actual revision so restoration never substitutes an older package.
UPDATED_STOCK = {
    'Startup.upk': 'c4050f0a05cf304215bbe7200d4b3ff7f2995970bcb51f6847594020361d8957',
    'GFxShell_SF.upk': '5a636b32161918571b4a46111b995ad3d50fcd6a41c4c8ace89d97f307c1bdf1',
}
UPDATE60_STOCK = {
    'Startup.upk': '343efb7f02734cd9b693d56cb8e967b9618c4ad3dc3314de4a8cdc0d8c7f187b',
    'GFxShell_SF.upk': '936ffb471c126bcb678836d7a76136d0b6041a8eecd6376371b70d008f839382',
}
UPDATE60_SHELL = '34585783ac498de6ac6553d5fe2084959587d5b1d197e67fc5de0781a8647efa'
UPDATE61_STOCK = {
    'Startup.upk': 'bb792e247316a7b2491c5b14cb3384ac9f66db546f6a77569eb043c707c22a75',
    'GFxShell_SF.upk': '5918e62740d77e9c00907aa8c33c4e545c73c4926a9aec5db50621f93539f40c',
    'GFX_StartMenu_SF.upk': '71d3061ffe1e4fcf6545c5bd97de7182eaa7779cedde0145ea2dd7802106c742',
}
UPDATE62_STOCK = {
    'Startup.upk': 'f81d9a1204de27ee0cea8316f2fd362db985a287b7afca6e3545b7a4af46c8cf',
    'GFxShell_SF.upk': '9fbc7dc31074649fe647c2d840b2bdb3b9c0cb1cbde9a8eba871b16f01aea93f',
}
UPDATE61_SHELL = 'f9e5bfb2b9f2f10f26ec60782fb8e55fbe3ebec466a70854b2dabe55efe19a85'
UPDATE62_SHELL = '181104e606c48f3b7188845459203da364dd98019e0e3a1edcd628206e2e5dc7'
SHELL_ORIGINALS = {
    SHELL: STOCK['GFxShell_SF.upk'],
    UPDATED_SHELL: UPDATED_STOCK['GFxShell_SF.upk'],
    UPDATE60_SHELL: UPDATE60_STOCK['GFxShell_SF.upk'],
    UPDATE61_SHELL: UPDATE61_STOCK['GFxShell_SF.upk'],
    UPDATE62_SHELL: UPDATE62_STOCK['GFxShell_SF.upk'],
}
INSTANT_PACKAGES = {'GFxShell_SF.upk'}
RANK_PACKAGES = {'GFX_PlayMenuV4_SF.upk'}
# Extra verified stock revisions per package, registered by the feature modules
# (underglow, ping) whose sessions can own those packages.
VERIFIED_STOCK: dict[str, set[str]] = {}


class RecoveryError(ValueError):
    """A recovery failure that names its stage and the observed package bytes."""
    def __init__(self, message, stage, package, observed_hash, **extra):
        super().__init__(message)
        fields = [f'stage={stage}', f'package={package}', f'observed_sha256={observed_hash}']
        fields += [f'{key}={value}' for key, value in extra.items()]
        self.technical_reason = ' '.join(fields)


class PackageCompatibilityError(ValueError):
    """A game package whose bytes match no revision this helper can patch."""
    def __init__(self, package, observed_hash, supported, features):
        super().__init__(PACKAGE_COMPATIBILITY_MESSAGE)
        self.technical_reason = ' '.join([
            'stage=package_compatibility', f'package={package}', f'observed_sha256={observed_hash}',
            'supported_sha256_prefixes=' + ','.join(sorted(value[:12] for value in supported)),
            'features=' + ','.join(features)])


PACKAGE_COMPATIBILITY_MESSAGE = ('Profile Pictures and Instant Suite do not support this game version yet, so no game '
    'files were changed. Verify game files in your launcher and retry; if it repeats, turn off Profile Pictures and '
    'Instant Suite to launch. [RS-P04]')


def verified_stock(name):
    """Every unmodified game revision of this package that RocketSwap has verified."""
    known = set(VERIFIED_STOCK.get(name, ()))
    for table in (STOCK, UPDATED_STOCK, UPDATE60_STOCK, UPDATE61_STOCK, UPDATE62_STOCK):
        if name in table: known.add(table[name])
    if name == 'ProjectX.upk':
        from inventory_package import SUPPORTED_STOCK
        known |= SUPPORTED_STOCK
    if name == 'TAGame.upk':
        import native_underglow
        known.add(native_underglow.STOCK['TAGame.upk'])
        known |= native_underglow.UPDATED_TAGAME
    if name == 'MENU_Main_p.upk':
        import lobby_menu
        known |= lobby_menu.SUPPORTED
    return known



def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def atomic(path, data, *, sync=True):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    stage = path.with_name(path.name + '.rs-avatar-' + uuid.uuid4().hex)
    try:
        with stage.open('wb') as stream:
            stream.write(data)
            if sync:
                stream.flush(); os.fsync(stream.fileno())
        os.replace(stage, path)
    finally:
        stage.unlink(missing_ok=True)


def running():
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    class Entry(ctypes.Structure):
        _fields_ = [('size',wintypes.DWORD),('usage',wintypes.DWORD),('pid',wintypes.DWORD),
                   ('heap',ctypes.c_void_p),('module',wintypes.DWORD),('threads',wintypes.DWORD),
                   ('parent',wintypes.DWORD),('priority',wintypes.LONG),('flags',wintypes.DWORD),
                   ('name',wintypes.WCHAR*260)]
    kernel.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
    kernel.Process32FirstW.argtypes = [ctypes.c_void_p, ctypes.POINTER(Entry)]
    kernel.Process32NextW.argtypes = [ctypes.c_void_p, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel.CreateToolhelp32Snapshot(2,0)
    if handle in (None,ctypes.c_void_p(-1).value): return True
    try:
        entry=Entry();entry.size=ctypes.sizeof(entry)
        more=kernel.Process32FirstW(handle,ctypes.byref(entry))
        if not more: return True
        while more:
            if entry.name.lower()=='rocketleague.exe': return True
            more=kernel.Process32NextW(handle,ctypes.byref(entry))
        return False
    finally: kernel.CloseHandle(handle)


def closed():
    if running(): raise ValueError('Close Rocket League before changing or restoring game files.')


def write_package(source, target, modified, provider):
    editor.build_reencrypted_package(source, bytes(modified), provider, target)
    repair_alignment(source, target, provider)
    original, _, _, _ = editor.find_valid_key(source, provider)
    rebuilt, _, _, _ = editor.find_valid_key(target, provider)
    for field in ('name_offset', 'depends_offset', 'total_header_size',
                  'name_count', 'import_count', 'export_count'):
        if getattr(original, field) != getattr(rebuilt, field):
            raise ValueError('The cosmetic package changed its loader layout: ' + field)
    # The generic editor changes an opaque loader field named last_block_size.
    # The game uses it even though the offline decoder does not. Preserve the
    # complete original prefix for these export-only edits, also when aligned.
    data = bytearray(target.read_bytes())
    data[:original.name_offset] = source.read_bytes()[:original.name_offset]
    target.write_bytes(data)


def build(source, target, keys, pixel_payload, module, work, developer=False, instant=None):
    provider=editor.DecryptionProvider(str(keys))
    plain=work/(source.name+'.plain')
    editor.unpack_package(str(source),str(plain),provider)
    package=editor.parse_decrypted_package(plain)
    modified=bytearray(package.file_bytes)
    count=0;instant_hooks=0
    for item in package.exports:
        if package.export_class_name(item)!='SwfMovie': continue
        prop=next((p for p in editor.parse_serialized_properties(package,item,None) if p.name=='RawData'),None)
        if prop is None: continue
        start=item.serial_offset+prop.value_offset
        size=struct.unpack_from('<i',modified,start)[0]
        if size!=prop.size-4: raise ValueError('Invalid game movie allocation')
        original=bytes(modified[start+4:start+4+size])
        result=patch_movie(original,pixel_payload,module) if pixel_payload is not None else None
        if developer:
            from developer_movie import patch_movie as developer_movie
            updated=developer_movie(result or original,Path(__file__).with_name('DeveloperTitle.abc').read_bytes())
            if updated is not None:result=updated
        if instant is not None and source.name in INSTANT_PACKAGES:
            from instant_suite_movie import patch_movie as instant_movie
            updated=instant_movie(result or original,Path(__file__).with_name('InstantSuite.abc').read_bytes(),instant)
            if updated is not None:result=updated;instant_hooks+=1
        if result is not None:
            modified[start+4:start+4+size]=result;count+=1
    if instant is not None and source.name in INSTANT_PACKAGES and instant_hooks==0:
        raise ValueError('Unsupported Instant Suite game UI; no files were installed')
    if not count: raise ValueError('No supported appearance control in '+source.name)
    if source.name == 'Startup.upk' and pixel_payload is not None:
        from avatar_texture import add_private_texture
        modified=add_private_texture(package,modified,pixel_payload)
    write_package(source,target,modified,provider)
    verified=work/(source.name+'.verified')
    editor.unpack_package(str(target),str(verified),provider)
    actual=verified.read_bytes()
    if actual!=bytes(modified):
        raise ValueError('The rebuilt avatar package failed its full byte roundtrip')
    plain.unlink();verified.unlink()
    return count


def restore_reward_layer(state, cooked, records):
    # A terminated rank owner may leave a reward edit on top of this title
    # session. Only unwrap an exact, journal-linked layer while rank_lock is
    # owned; arbitrary modified packages still fail the normal recovery check.
    title=records.get('files',{}).get('GFxShell_SF.upk')
    journal=state.parent/'RankSpoofing/reward-session.json'
    if not title or not journal.exists():return
    if journal.is_symlink() or journal.stat().st_size>16384:
        raise ValueError('Invalid reward recovery journal')
    reward=json.loads(journal.read_text('utf-8'))
    if not isinstance(reward,dict) or any(not isinstance(reward.get(key),str) for key in ('Before','After','Target')):
        raise ValueError('Invalid reward recovery fields')
    if reward.get('Before','').lower()!=title['applied']:return
    live=cooked/'GFxShell_SF.upk'
    backup=journal.parent/'Backups/GFxShell_SF.session-original'
    before=reward.get('Before','').lower();after=reward.get('After','').lower()
    if (Path(reward.get('Target','')).resolve()!=live.resolve() or live.is_symlink() or
        backup.is_symlink() or any(len(h)!=64 or any(c not in '0123456789abcdef' for c in h) for h in (before,after)) or
        digest(backup)!=before):
        raise ValueError('Reward recovery does not match this title session')
    current=digest(live)
    if current==after:
        closed()
        if digest(live)!=current:raise ValueError('The menu changed during reward recovery')
        atomic(live,backup.read_bytes())
        if digest(live)!=before:raise ValueError('Reward recovery failed verification')
    elif current!=before:
        original=state/'backups'/(title['original']+'.upk')
        if current!=title['original'] or not original.is_file() or digest(original)!=current:
            if not (title['original'] in verified_stock('GFxShell_SF.upk') and current in verified_stock('GFxShell_SF.upk')):
                raise ValueError('The menu changed outside title/reward preparation; it was preserved')
    journal.unlink()


def relocated_cooked(recorded, game=None):
    """The CookedPCConsole folder of the game RocketSwap uses now, when it is
    not the folder this session recorded (the game was moved or reinstalled).
    Uses the folder passed by the app, else the folder saved in Settings."""
    roots=[]
    if game:roots.append(Path(game))
    try:
        saved=(Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS'/'game-path.txt').read_text('utf-8-sig').strip()
        if saved:roots.append(Path(saved))
    except (OSError,KeyError,ValueError):pass
    for root in roots:
        try:
            candidate=(root/'TAGame'/'CookedPCConsole').resolve()
        except OSError:
            continue
        if candidate!=recorded and candidate.is_dir() and not candidate.is_symlink():return candidate
    return None


def restore(state, token=None, game=None):
    closed()
    journal=state/'session.json'
    if not journal.exists(): return
    records=json.loads(journal.read_text(encoding='utf-8'))
    if records.get('kind') == 'appearance':
        import appearance
        appearance.restore(state,token)
        return
    if records.get('kind') == 'customCars':
        import custom_cars
        custom_cars.restore(state, token)
        return
    if records.get('kind') == 'matchMap':
        import match_map
        return match_map.restore(state, token, game=game)
    if records.get('kind') == 'aerialTrainer':
        import aerial_trainer
        aerial_trainer.restore(state, token)
        return
    if token is not None and records.get('token')!=token: return
    cooked=Path(records['cooked']).resolve()
    if cooked.name.lower()!='cookedpcconsole' or cooked.parent.name.lower()!='tagame':
        raise ValueError('Invalid avatar recovery location')
    session=state.name
    # The game may have been moved or reinstalled since this session was
    # prepared. A recorded folder on a drive that is not connected stays
    # pending: its changed files may come back with the drive.
    if not cooked.is_dir():
        anchor=Path(cooked.anchor) if cooked.anchor else None
        if anchor is None or not anchor.exists():
            raise RecoveryError('The drive with the game folder from this session is not available. Reconnect it, then retry.',
                                'recovery_location',next(iter(records['files']),'none'),'none',session=session,location='drive_unavailable')
    moved=relocated_cooked(cooked,game)
    if cooked.is_dir():restore_reward_layer(state,cooked,records)
    owned=[];unresolved=[];retired=[]
    for name, record in records['files'].items():
        if name not in STOCK: raise ValueError('Invalid avatar recovery file')
        live=cooked/name
        if live.is_symlink(): raise ValueError('The game package is redirected')
        if not live.exists():
            # The recorded game no longer has this package. If the game the app
            # uses now holds RocketSwap's changed copy, restore it there;
            # otherwise there is nothing left to undo, so retire this file's
            # record (its backup is kept) instead of blocking every launch.
            other=moved/name if moved else None
            if other is None or not other.exists() or other.is_symlink():
                retired.append(name);continue
            live=other
        current=digest(live)
        if current==record['original']: continue
        # The rank/ticker cleanup may already have restored the pre-avatar
        # shell. Its exact recorded hash is also owned by this transaction.
        if current in (record['applied'],record['before']):
            owned.append((name,record,current,live));continue
        # A launcher repair or game update can replace the file before an old
        # journal is removed. A verified stock revision needs no write, and its
        # record is resolved; the backup is kept. Unknown bytes stay unresolved.
        # The recorded original may be missing from the tables: Startup.upk can
        # start from RocketSwap's own No Decal patch, and the lobby menu is also
        # accepted by its contents (issues 77 and 147).
        # The session may also have started from RocketSwap's own menu-ticker
        # shell over that original (report 27: the Nov 6 update replaced it).
        own_layer=record['before']==record['original'] or (
            name=='GFxShell_SF.upk' and SHELL_ORIGINALS.get(record['before'])==record['original'])
        if own_layer and current in verified_stock(name):
            continue
        unresolved.append((name,record,current))
    # Restore every file this session still owns, even when another file is
    # unresolved, so a repeat recovery only has the unresolved files left.
    for name,record,current,live in owned:
        backup=state/'backups'/(record['original']+'.upk')
        if not backup.is_file():
            raise RecoveryError('Avatar recovery backup failed verification','recovery_backup_check',name,current,session=session,backup='missing')
        if (actual:=digest(backup))!=record['original']:
            raise RecoveryError('Avatar recovery backup failed verification','recovery_backup_check',name,current,session=session,backup_sha256=actual)
        closed()
        if digest(live)!=current:
            raise RecoveryError('The game package changed during avatar recovery','recovery_write',name,digest(live),session=session)
        atomic(live,backup.read_bytes())
        if (actual:=digest(live))!=record['original']:
            raise RecoveryError('Restored avatar package failed verification','recovery_verify',name,actual,session=session)
    if unresolved:
        name,record,current=unresolved[0]
        message='The game package changed outside avatar preparation; it was preserved: '+name
        if name=='ProjectX.upk' and len(records['files'])==1:
            from inventory_package import InventoryPackageError
            raise InventoryPackageError(message,'inventory_recovery_check',current)
        raise RecoveryError(message,'recovery_check',name,current,session=session,
            recorded_original=record['original'][:12],recorded_before=record['before'][:12],recorded_applied=record['applied'][:12],
            unresolved=','.join(item[0] for item in unresolved))
    for ename in records.get('ephemeral', ()):
        if isinstance(ename, str) and ename.startswith('rs_lobby_') and ename.endswith('.upk') and '/' not in ename and '\\' not in ename:
            (cooked / ename).unlink(missing_ok=True)
    journal.unlink()
    return retired


def rank_lock():
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.CreateMutexW.argtypes=[ctypes.c_void_p,wintypes.BOOL,wintypes.LPCWSTR]
    kernel.CreateMutexW.restype=ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes=[ctypes.c_void_p,wintypes.DWORD]
    handle=kernel.CreateMutexW(None,False,r'Local\RocketSwapRS.Rank.Owner')
    if not handle: raise OSError('Could not coordinate avatar recovery')
    result=kernel.WaitForSingleObject(handle,20000)
    if result not in (0,0x80):
        kernel.CloseHandle.argtypes=[ctypes.c_void_p];kernel.CloseHandle(handle)
        raise OSError('Other game changes are still restoring; retry shortly')
    return kernel,handle


def restore_coordinated(state, token=None, game=None):
    kernel,handle=rank_lock()
    try: return restore(state,token,game)
    finally:
        kernel.ReleaseMutex.argtypes=[ctypes.c_void_p];kernel.ReleaseMutex(handle)
        kernel.CloseHandle.argtypes=[ctypes.c_void_p];kernel.CloseHandle(handle)


def watch(state,parent,ready,token):
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD]
    kernel.OpenProcess.restype=ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes=[ctypes.c_void_p,wintypes.DWORD]
    handle=kernel.OpenProcess(0x100000,False,parent)
    bridge=None
    developer=(state/('developer-'+token)).exists()
    titles=state.parent/'DeveloperTitles'
    failure=[None,0.0]
    def start_bridge():
        # An optional badge service must not hold up launch or recovery, but a
        # refused listener (for example a port Windows reserved) is recorded so
        # RocketSwap can explain why titles are missing instead of failing silently.
        from developer_bridge import Bridge,write_failure
        try:
            started=Bridge(titles);started.start();return started
        except OSError as error:
            code=getattr(error,'winerror',None) or getattr(error,'errno',None)
            now=time.monotonic()
            if code!=failure[0] or now-failure[1]>=10:
                failure[0]=code;failure[1]=now
                try:write_failure(titles,error)
                except OSError:pass
            return None
    # The journal is committed after readiness. Preparation supplies this
    # explicit watcher flag via a marker scoped to this exact launch token.
    if developer:bridge=start_bridge()
    atomic(ready,b'ready')
    began=time.monotonic();last=None;bridge_retry=began+2;committed=False
    try:
        while True:
            now=time.monotonic();active=running()
            if developer:
                journal=state/'session.json'
                try:
                    owns=journal.exists() and json.loads(journal.read_text('utf-8')).get('token')==token
                    if owns:committed=True
                    elif committed:return
                except (OSError,ValueError):pass
                # A previous preview's recovery watcher can hold the port for
                # ten seconds after game exit. Retry without delaying launch.
                if bridge is None and now>=bridge_retry:
                    bridge_retry=now+2
                    bridge=start_bridge()
            if active: last=now
            alive=handle and kernel.WaitForSingleObject(handle,0)==0x102
            if not active and (last is None or now-last>=10) and (last is not None or not alive or now-began>=180):
                for _ in range(60):
                    try: restore_coordinated(state,token);return
                    except (OSError,ValueError): time.sleep(1)
                return
            time.sleep(.25)
    finally:
        if bridge:bridge.close()
        (state/('developer-'+token)).unlink(missing_ok=True)
        if handle:
            kernel.CloseHandle.argtypes=[ctypes.c_void_p];kernel.CloseHandle(handle)
        ready.unlink(missing_ok=True)


def title_package_status(state,package=None,observed=None):
    """Record whether special titles could be prepared for this game revision.
    RocketSwap shows the reason in Settings until a later launch prepares them."""
    status=dict(format=1,supported=package is None,observedAtMs=int(time.time()*1000))
    if package:status.update(package=package,observedSha256=observed)
    try:atomic(state.parent/'DeveloperTitles'/'prepare-status.json',json.dumps(status).encode())
    except OSError:pass


def prepare(args):
    began=time.monotonic(); cache_hits=0
    closed()
    state=args.state
    if (state/'session.json').exists(): restore_coordinated(state)
    config=json.loads(args.config.read_text(encoding='utf-8')) if args.config.exists() else {}
    picture=config.get('enabled',False)
    developer=getattr(args,'developer_titles',False)
    from instant_suite import normalize as normalize_instant
    instant_path=state.parent/'Profiles/instant-suite.json'
    instant=normalize_instant(json.loads(instant_path.read_text('utf-8')) if instant_path.exists() else {})
    if not instant['enabled'] and not instant['autoGG']:instant=None
    if not picture and not developer and instant is None: return 'Native profile picture and Instant Suite are disabled.' 
    if developer:
        inbox=state.parent/'NativeInventory/session.json'
        transport=json.loads(inbox.read_text('utf-8')) if inbox.exists() else {}
        expected=transport.get('files',{}).get('ProjectX.upk',{}).get('applied')
        if transport.get('developerBridge')!=2 or not expected or digest(args.game/'TAGame/CookedPCConsole/ProjectX.upk')!=expected:
            raise ValueError('The native developer-title connection is missing. Launch with the complete updated preview.')
    cooked=args.game/'TAGame/CookedPCConsole'
    pixel_payload=portrait(Path(config['image'])) if picture else None
    module=Path(__file__).with_name('NativeAvatar.abc').read_bytes()
    state.mkdir(parents=True,exist_ok=True)
    (state/'backups').mkdir(exist_ok=True)
    records={'cooked':str(cooked.resolve()),'files':{},'token':uuid.uuid4().hex}
    with tempfile.TemporaryDirectory(prefix='prepare-',dir=state) as folder:
        work=Path(folder)
        for name, expected in STOCK.items():
            if not picture and name not in INSTANT_PACKAGES:continue
            # Rank Spoofer owns the Play menu for this launch. The picture still
            # shows everywhere else, and the two edits never share this file.
            if name in RANK_PACKAGES and getattr(args,'rank_display',False):continue
            # The live scoreboard also exists in GFxShell's shared code library.
            # Badge viewers need the same UI coverage with or without portraits.
            # pixel_payload=None already leaves all avatar imagery unchanged.
            closed()
            source=cooked/name;before=digest(source)
            if before in (UPDATED_STOCK.get(name), UPDATE60_STOCK.get(name), UPDATE61_STOCK.get(name), UPDATE62_STOCK.get(name)): expected = before
            if name=='Startup.upk' and before!=expected:
                try:
                    nd=json.loads((state.parent/'CustomTextures/Backups/Custom Decals/_Active/no_decal_slot.json').read_text('utf-8'))
                    if (nd.get('body')=='Startup.upk' and nd.get('patchedHash')==before and
                            nd.get('originalHash') in (STOCK.get(name),UPDATED_STOCK.get(name),UPDATE60_STOCK.get(name),UPDATE61_STOCK.get(name),UPDATE62_STOCK.get(name))):
                        expected=before
                except Exception:
                    pass
            original=source
            if name=='GFxShell_SF.upk' and before in SHELL_ORIGINALS:
                expected = SHELL_ORIGINALS[before]
                original=state.parent/('MenuTicker/Backups/GFxShell_SF.'+expected[:8]+'.orig.upk')
            elif before!=expected:
                if developer and not picture and instant is None:
                    # Titles are optional, so launch continues, but say why they are missing.
                    title_package_status(state,name,before)
                    return 'Developer titles are unavailable for this game package. The game file was preserved.'
                features=(['profile_picture'] if picture else [])+(['instant_suite'] if instant is not None and name in INSTANT_PACKAGES else [])
                supported={STOCK[name]}|{table[name] for table in (UPDATED_STOCK,UPDATE60_STOCK,UPDATE61_STOCK,UPDATE62_STOCK) if name in table}
                if name=='GFxShell_SF.upk':supported|=set(SHELL_ORIGINALS)
                raise PackageCompatibilityError(name,before,supported,features)
            if digest(original)!=expected: raise ValueError('The original game package failed verification: '+name)
            backup=state/'backups'/(expected+'.upk')
            if not backup.exists(): atomic(backup,original.read_bytes())
            if digest(backup)!=expected: raise ValueError('The profile-picture backup failed verification')
            output=work/name
            cache=PreparedCache(state/'prepared-cache',dict(file=name,source=before,
                pixels=hashlib.sha256(pixel_payload or b'').hexdigest(),module=hashlib.sha256(module).hexdigest(),
                developer=hashlib.sha256(Path(__file__).with_name('DeveloperTitle.abc').read_bytes()).hexdigest() if developer else '',
                developerRenderer=2 if developer else 0,instant=instant if name in INSTANT_PACKAGES else None,
                instantModule=digest(Path(__file__).with_name('InstantSuite.abc')) if instant is not None and name in INSTANT_PACKAGES else '',
                instantRenderer=3 if instant is not None and name in INSTANT_PACKAGES else 0,
                keys=digest(args.keys)))
            if cache.load(work,[name]): cache_hits+=1
            else:
                build(source,output,args.keys,pixel_payload,module,work,developer,instant)
                cache.save(work,[name])
            records['files'][name]={'before':before,'original':expected,'applied':digest(output)}
        # A detached helper owns rollback even when the desktop app crashes.
        ready=state/('ready-'+uuid.uuid4().hex)
        if developer:atomic(state/('developer-'+records['token']),b'1')
        command=([sys.executable] if getattr(sys,'frozen',False) else [sys.executable,str(Path(__file__).resolve())])
        command+=['--watch','--state',str(state),'--parent',str(args.parent),'--ready',str(ready),'--token',records['token']]
        process=subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists(): break
            if process.poll() is not None: raise ValueError('Native avatar recovery could not start')
            time.sleep(.05)
        else:
            process.terminate();raise ValueError('Native avatar recovery did not become ready')
        records['watcher']=process.pid
        atomic(state/'session.json',json.dumps(records).encode())
        try:
            for name,record in records['files'].items():
                closed()
                if digest(cooked/name)!=record['before']: raise ValueError('The game package changed while the portrait was prepared')
                atomic(cooked/name,(work/name).read_bytes())
                if digest(cooked/name)!=record['applied']: raise ValueError('Installed profile picture failed verification')
        except Exception:
            restore(state)
            raise
    atomic(state/'preparation-timing.json',json.dumps(dict(seconds=round(time.monotonic()-began,3),
        cachedFiles=cache_hits,totalFiles=len(records['files']))).encode())
    if developer:title_package_status(state)
    if instant is not None and not picture and not developer:return 'Instant Suite prepared. Settings apply to this game launch.'
    if developer:return 'Native profile picture and developer title UI prepared.' if picture else 'Developer title UI prepared.'
    return 'Native profile picture prepared. Restart through RocketSwap after changing it.'


def failure_reason(error, args):
    """Structured cause for error reports when a failure carries none of its own.

    Names the stage, session, error type and Windows/errno codes, and the
    missing or failing file by name only. Folder paths never leave the PC.
    """
    stage = 'restore' if args.restore else 'import' if getattr(args, 'import_car', None) else 'prepare'
    session = ('inventory' if args.inventory else 'ping' if args.ping else 'underglow' if args.underglow else
               'wheel_trim' if args.wheel_trim else 'custom_cars' if args.custom_cars else
               'appearance' if args.appearance else 'match_map' if getattr(args, 'match_map', False) else 'avatar')
    parts = ['stage=' + stage, 'session=' + session, 'reason=' + type(error).__name__]
    if isinstance(error, OSError):
        if error.errno is not None: parts.append('errno=' + str(error.errno))
        if getattr(error, 'winerror', None) is not None: parts.append('winerror=' + str(error.winerror))
        for key, value in (('file', error.filename), ('file2', getattr(error, 'filename2', None))):
            if value:
                name = re.sub(r'[^A-Za-z0-9._-]', '_', Path(str(value)).name)[:80]
                if name: parts.append(key + '=' + name)
    else:
        # RocketSwap's own messages; the report filter still removes any path.
        detail = ' '.join(str(error).split())[:160]
        if detail: parts.append('detail=' + detail)
    return ' '.join(parts)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--game',type=Path)
    parser.add_argument('--state',type=Path,required=True)
    parser.add_argument('--config',type=Path)
    parser.add_argument('--keys',type=Path)
    parser.add_argument('--parent',type=int,default=0)
    parser.add_argument('--ready',type=Path)
    parser.add_argument('--token')
    parser.add_argument('--result',type=Path)
    parser.add_argument('--restore',action='store_true')
    parser.add_argument('--watch',action='store_true')
    parser.add_argument('--underglow',action='store_true')
    parser.add_argument('--ping',action='store_true')
    parser.add_argument('--inventory',action='store_true')
    parser.add_argument('--custom-cars',action='store_true')
    parser.add_argument('--wheel-trim',action='store_true')
    parser.add_argument('--appearance',action='store_true')
    parser.add_argument('--match-map',action='store_true')
    parser.add_argument('--aerial-trainer',action='store_true')
    parser.add_argument('--import-car',type=Path)
    parser.add_argument('--developer-titles',action='store_true')
    parser.add_argument('--rank-display',action='store_true')
    parser.add_argument('--live-lobby',action='store_true')
    args=parser.parse_args()
    if args.underglow:
        import native_underglow
        STOCK.update(native_underglow.STOCK)
        STOCK.update(native_underglow.BODY_STOCK)
        import lobby_menu
        STOCK['MENU_Main_p.upk']=lobby_menu.STOCK
        VERIFIED_STOCK.setdefault('MENU_Main_p.upk',set()).update(lobby_menu.SUPPORTED)
        for name,revisions in native_underglow.VERIFIED_STOCK.items():VERIFIED_STOCK.setdefault(name,set()).update(revisions)
    if args.ping:
        import native_ping
        STOCK.update(native_ping.STOCK)
        VERIFIED_STOCK.setdefault('Engine.upk',set()).update(native_ping.SUPPORTED_STOCK)
    if args.inventory:
        import native_inventory
        STOCK.update(native_inventory.STOCK)
    if args.watch:
        watch(args.state,args.parent,args.ready,args.token);return
    try:
        if args.custom_cars and args.import_car:
            import custom_cars
            cars = custom_cars.import_pack(args.import_car, args.state/'library')
            all_cars = custom_cars.catalog(args.state/'library')
            atomic(args.state/'catalog.json', json.dumps(all_cars).encode())
            message = 'Imported '+str(len(cars))+' custom car model(s).'
        elif args.restore:
            retired=restore_coordinated(args.state,game=args.game)
            message='Original match maps restored.' if args.match_map else 'Original freeplay files restored.' if args.aerial_trainer else 'Original wheel materials restored.' if args.wheel_trim else 'Original car files restored.' if args.custom_cars else 'Original inventory files restored.' if args.inventory else 'Original ping files restored.' if args.ping else 'Original underglow files restored.' if args.underglow else 'Original profile pictures restored.'
            if retired:
                message+=(' The game folder from the earlier session no longer has '+', '.join(retired)+
                          ', so there was nothing to restore there. If the game looks wrong, verify its files in Epic or Steam.')
        elif args.match_map:
            import match_map
            message=match_map.prepare(args)
        elif args.aerial_trainer:
            import aerial_trainer
            message=aerial_trainer.prepare(args)
        elif args.appearance:
            import appearance
            message=appearance.prepare(args)
        elif args.wheel_trim:
            import wheel_trim
            message = wheel_trim.prepare(args)
        elif args.custom_cars:
            import custom_cars
            message = custom_cars.prepare(args)
        else: message=native_inventory.prepare(args) if args.inventory else native_ping.prepare(args) if args.ping else native_underglow.prepare(args) if args.underglow else prepare(args)
        result={'success':True,'message':message}
    except Exception as error:
        result={'success':False,'message':str(error)}
        result['technicalReason'] = getattr(error, 'technical_reason', '') or failure_reason(error, args)
    if args.result: atomic(args.result,json.dumps(result).encode())
    print(json.dumps(result))
    if not result['success']: raise SystemExit(1)


if __name__=='__main__':
    import multiprocessing
    multiprocessing.freeze_support()
    main()
