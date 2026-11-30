"""Read-only automatic save discovery, scoped by launcher and active account."""
from __future__ import annotations
from contextlib import contextmanager
from contextvars import ContextVar
from dataclasses import dataclass,field
import hashlib
import os
from pathlib import Path
import re
import sys
import time

sys.path.insert(0,str(Path(__file__).resolve().parent/'vendor/nixwrap/src'))
from nixwrap.save_file._validation import SaveProblem,file_error_evidence,probe_save,read_save

@dataclass
class Context:
    platform:str='auto'
    account:str=''
    profile:str=''
    documents:tuple=()
    diagnostics:list=field(default_factory=list)

_context=ContextVar('game_save_context',default=None)

def current():
    value=_context.get()
    if value is None:value=Context();_context.set(value)
    return value

def configure(platform='auto',account='',profile='',documents=()):
    if platform=='heroic':platform='epic'
    if platform not in ('auto','steam','epic'):raise ValueError('Choose a valid launcher.')
    if account and not re.fullmatch(r'[A-Za-z0-9:_-]{1,128}',account):raise ValueError('Invalid game account context.')
    if profile and not re.fullmatch(r'[a-f0-9]{64}',profile):raise ValueError('Invalid save profile selection.')
    _context.set(Context(platform,account,profile,tuple(map(Path,documents))))

@contextmanager
def using(**options):
    previous=_context.get();configure(**options)
    try:yield current()
    finally:_context.set(previous)

def canonical(path):return os.path.normcase(str(Path(path).resolve()))

def diagnostic(event,**details):
    values=current().diagnostics
    if len(values)<32:values.append(dict(event=event,**details))

def documents_roots():
    if current().documents:return list(current().documents)
    result=[]
    if os.name=='nt':
        import ctypes
        from ctypes import wintypes
        buffer=ctypes.create_unicode_buffer(32768);get_folder=ctypes.windll.shell32.SHGetFolderPathW
        get_folder.argtypes=[wintypes.HWND,ctypes.c_int,wintypes.HANDLE,wintypes.DWORD,wintypes.LPWSTR];get_folder.restype=ctypes.c_long
        if get_folder(None,5,None,0,buffer)==0 and buffer.value:result.append(Path(buffer.value))
    result.append(Path.home()/'Documents')
    result.extend(Path(os.environ[v])/'Documents' for v in ('OneDrive','OneDriveConsumer','OneDriveCommercial') if os.environ.get(v))
    result.append(Path.home()/'OneDrive/Documents')
    return list({canonical(p):p for p in result}.values())

def discover_paths():
    result=[];failures=[];seen=set()
    for document in documents_roots():
        for name in ('SaveData','SaveDataEpic'):
            folder=document/'My Games/Rocket League/TAGame'/name/'DBE_Production'
            try:
                if not folder.exists():continue
                for path in folder.glob('*.save'):
                    try:
                        value=path.stat();key=(value.st_dev,value.st_ino) if value.st_ino else canonical(path)
                    except OSError as error:
                        key=canonical(path);failures.append(error)
                    if key not in seen:result.append(path);seen.add(key)
            except OSError as error:
                failures.append(error);diagnostic('discovery_unavailable',folder=folder.name,reason=type(error).__name__)
    if not result:
        if failures:
            error = failures[0]
            raise SaveProblem('temporarily_unavailable','discovery',type(error).__name__,
                              **file_error_evidence(error))
        raise FileNotFoundError('No Rocket League save was found. Launch Rocket League, reach the main menu, then close it and retry.')
    return result

def descriptor(path):
    path=Path(path);platform='unknown'
    for parent in path.parents:
        if parent.name.casefold()=='savedataepic':platform='epic';break
        if parent.name.casefold()=='savedata':platform='steam';break
    match=re.fullmatch(r'(.+)_([0-9]+)',path.stem)
    hint=match.group(1) if match else path.stem
    key=hashlib.sha256((platform+'\0'+canonical(path.parent)+'\0'+hint.casefold()).encode()).hexdigest()
    return dict(key=key,platform=platform,hint=hint,parent=canonical(path.parent),source=canonical(path))

def groups(paths=None, *, found_launchers=None):
    result={};seen=set()
    for path in (discover_paths() if paths is None else paths):
        path=Path(path);info=descriptor(path)
        if info['source'] in seen:continue
        seen.add(info['source'])
        if found_launchers is not None:
            found_launchers.add(info['platform'])
        if current().platform!='auto' and info['platform']!=current().platform:continue
        if current().account and info['hint'].casefold()!=current().account.casefold():continue
        group=result.setdefault(info['key'],{**info,'files':[]})
        probe=probe_save(path);group['files'].append(dict(path=path,**probe))
    return list(result.values())

def steam_account():
    # Isolated diagnostic/test roots must not inherit a real launcher's login.
    if os.name!='nt' or current().documents:return ''
    try:
        import ctypes
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,r'Software\Valve\Steam\ActiveProcess') as key:
            account=int(winreg.QueryValueEx(key,'ActiveUser')[0]);pid=int(winreg.QueryValueEx(key,'pid')[0])
        if not 0<account<2**32 or pid<=0:return ''
        kernel=ctypes.WinDLL('kernel32',use_last_error=True)
        kernel.OpenProcess.argtypes=[ctypes.c_uint32,ctypes.c_bool,ctypes.c_uint32];kernel.OpenProcess.restype=ctypes.c_void_p
        kernel.QueryFullProcessImageNameW.argtypes=[ctypes.c_void_p,ctypes.c_uint32,ctypes.c_wchar_p,ctypes.POINTER(ctypes.c_uint32)]
        kernel.CloseHandle.argtypes=[ctypes.c_void_p]
        process=kernel.OpenProcess(0x1000,False,pid)
        if not process:return ''
        try:
            buffer=ctypes.create_unicode_buffer(32768);length=ctypes.c_uint32(len(buffer))
            if not kernel.QueryFullProcessImageNameW(process,0,buffer,ctypes.byref(length)) or Path(buffer.value).name.casefold()!='steam.exe':return ''
        finally:kernel.CloseHandle(process)
        # Public universe, individual account, desktop instance (Valve CSteamID).
        return str((1<<56)|(1<<52)|(1<<32)|account)
    except (OSError,ValueError,TypeError):return ''


def chosen_group(available, found_launchers=()):
    # --profile remains an explicit diagnostic target, never a user-facing step.
    if current().profile:
        selected=next((g for g in available if g['key']==current().profile),None)
        if selected is None:raise SaveProblem('temporarily_unavailable','explicit_profile_missing','The diagnostic target is not available; no fallback was used')
        return selected
    launcher = current().platform
    if (not available and launcher in ('steam', 'epic') and found_launchers
            and launcher not in found_launchers and set(found_launchers) <= {'steam', 'epic'}):
        raise SaveProblem('launcher_save_mismatch', 'launcher_save_selection',
                          'Save candidates belong to a different launcher',
                          selectedLauncher=launcher, foundLaunchers=sorted(found_launchers))
    account=current().account or (steam_account() if current().platform=='steam' else '')
    if account:
        matching=[g for g in available if g['hint'].casefold()==account.casefold()]
        if not matching:raise SaveProblem('temporarily_unavailable','account_missing','The active launcher account has no available game save')
        available=matching
        diagnostic('active_account_matched',platform=current().platform)
    if not available:raise FileNotFoundError('No game save was found for this launcher. Open Rocket League once, close it, then retry.')
    compatible=[]
    for group in available:
        good=[f for f in group['files'] if f['outcome']=='supported']
        if good:compatible.append((group,good))
        else:
            for value in group['files']:diagnostic('unrelated_profile_skipped',profile=group['key'],**value['error'].diagnostic())
    if not compatible:
        # No supported target exists for the known active account/platform.
        error=available[0]['files'][0]['error']
        raise SaveProblem(error.outcome,'active_profile',error.detail,underlying=error.diagnostic())
    # Active account context wins. Without it, normal game-save activity is a
    # local hint, after platform/layout validation and future-time demotion.
    # Never promote an unsupported account merely because its clock is ahead.
    now=time.time()+86400
    def rank(pair):
        group,good=pair;path=latest_file(good)
        snapshot=next(f['snapshot'] for f in good if f['path']==path)
        stamp=snapshot.stat[3]/1e9
        return (stamp<=now,stamp,canonical(path))
    group=max(compatible,key=rank)[0]
    diagnostic('automatic_profile',profile=group['key'],platform=group['platform'],decision='active-account' if account else 'compatible-save-activity')
    return group


def supported(group):
    good=[f for f in group['files'] if f['outcome']=='supported']
    for value in group['files']:
        if value['outcome']!='supported':diagnostic('skipped_snapshot',profile=group['key'],**value['error'].diagnostic())
    if not good:
        error=group['files'][0]['error']
        raise SaveProblem(error.outcome,'selected_profile',error.detail,**error.evidence)
    return good

def latest_file(files):
    now=time.time()+86400
    def rank(value):
        snapshot=value['snapshot'];stamp=snapshot.stat[3]/1e9
        future=stamp>now
        if future:diagnostic('future_timestamp',filename=snapshot.path.name,profile=descriptor(snapshot.path)['key'])
        return (not future,stamp,not bool(re.fullmatch(r'.+_[0-9]+',snapshot.path.stem)),canonical(snapshot.path))
    return max(files,key=rank)['snapshot'].path

def select(paths=None):
    found_launchers = set()
    available = groups(paths, found_launchers=found_launchers)
    group = chosen_group(available, found_launchers)
    good=supported(group);selected=latest_file(good)
    diagnostic('profile_selected',profile=group['key'],platform=group['platform'],filename=selected.name,decision='explicit-diagnostic' if current().profile else 'automatic')
    return selected

def family_paths(selected):
    selected=Path(selected);info=descriptor(selected);files=[]
    for path in selected.parent.glob('*.save'):
        if descriptor(path)['key']!=info['key']:continue
        probe=probe_save(path)
        if probe['outcome']=='supported':files.append(path)
        else:diagnostic('skipped_family_snapshot',profile=info['key'],**probe['error'].diagnostic())
    # A caller's selected file always needs validation, even if directory
    # enumeration raced rotation or omitted a locked file.
    read_save(selected)
    if canonical(selected) not in {canonical(p) for p in files}:files.append(selected)
    return sorted(files,key=canonical)

def profile_list(paths=None):
    found_launchers = set()
    try:available=groups(paths, found_launchers=found_launchers)
    except FileNotFoundError:available=[]
    selected=None;error=None
    try:selected=chosen_group(available, found_launchers)
    except (SaveProblem,FileNotFoundError) as exc:error=exc
    entries=[]
    for group in available:
        good=[f for f in group['files'] if f['outcome']=='supported']
        latest=latest_file(good) if good else group['files'][0]['path']
        layout='supported' if good else group['files'][0]['outcome']
        # This is local diagnostic output, never a required user workflow.
        # A filename hint plus folder type distinguishes shared-PC profiles.
        location='OneDrive' if any('onedrive' in p.casefold() for p in latest.parts) else 'Documents'
        label=f'{group["hint"]} · {location} · {len(group["files"])} save'+('s' if len(group['files'])!=1 else '')
        if layout!='supported':label+=' · '+('Unavailable' if layout=='temporarily_unavailable' else 'Unsupported' if layout=='unsupported_format' else 'Cannot verify')
        entries.append(dict(key=group['key'],label=label,platform=group['platform'],status=layout,selected=selected is not None and selected['key']==group['key']))
    result=dict(success=True,profiles=entries,selectedProfileKey=selected['key'] if selected else '',selectionRequired=error is not None)
    if error:result['selectionMessage']=str(error)
    if selected:
        try:supported(selected)
        except SaveProblem as exc:result.update(selectionMessage=str(exc),selectionRequired=True)
    return result

