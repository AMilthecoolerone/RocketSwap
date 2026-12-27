"""Prepare native garage lighting with the shared verified recovery owner."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import uuid
import native_avatar as avatar
from prepared_cache import PreparedCache
from appearance_cache import LegacyAppearance, body_cache, prepare_body_job
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
from underglow_brightness import normalize_brightness
from wheel_camber import normalize_camber, supported_bodies, legacy_bodies, selected_bodies

BODY_STOCK = supported_bodies()

STOCK={
    'TAGame.upk':'ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972',
}
# Later verified stock TAGame revisions (same set as probe_underglow_tab.SUPPORTED_HASHES).
UPDATED_TAGAME = frozenset({'6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
                            '599bbd96ae751d7700484c287a94906b090ecd4c1e4c77493e5c9628cce34215',
                            'b233261704826de92b5b58332152e3ec986da1febbac712629681a9a7adea0a1',
                            'a2ddd009f8d6266ae39199375f8646466714d8bb9127187d90e306b52ec04eea'})
VERIFIED_STOCK = {'TAGame.upk': set(UPDATED_TAGAME)}
for _body_name, _body_revisions in legacy_bodies().items():
    VERIFIED_STOCK.setdefault(_body_name, set()).update(_body_revisions)


def compatibility_notice(parts):
    """Warning appended to the result when game files were skipped.

    parts holds (sentence, features, [(package, observed_sha256)]). The app
    shows one RS-P05 warning; the technical part carries every skipped
    package and its observed hash for error reports. RS-P04 belongs to
    Profile Pictures / Instant Suite and must not be reused here.
    """
    if not parts:return ''
    features=sorted({feature for _,names,_ in parts for feature in names})
    packages=[package for _,_,found in parts for package in found]
    return ('\n'+' '.join(sentence for sentence,_,_ in parts)+' [RS-P05]'
            '\nTechnical cause:\nstage=appearance_compatibility features='+','.join(features)+
            ' skipped='+str(len(packages))+' '+
            ' '.join('package='+name+' observed_sha256='+observed for name,observed in packages[:4]))


def car_skip_sentence(skipped):
    names=', '.join(name for name,_ in skipped)
    return ('Wheel camber skipped '+str(len(skipped))+' car(s) whose game files are a version RocketSwap does not '
            'support yet: '+names+'. Other cars and underglow are unaffected; no game files were changed for them.')


def camber_skip_notice(skipped):
    """Notice for cars whose package is not a verified version."""
    if not skipped:return ''
    return compatibility_notice([(car_skip_sentence(skipped),['wheel_camber'],skipped)])


def file_skip_sentence(label, name):
    return (label+' skipped because the game file '+name+' is a version RocketSwap does not support. '
            'No game files were changed and other features are unaffected. Verify game files in your launcher, then retry.')


def _ensure_dynamic_lights():
    """UE3 skips all PointLightComponents when DynamicLights=False in TASystemSettings.ini.

    Flip only DynamicLights=True under [SystemSettings] when underglow is enabled,
    leaving DynamicShadows, Bloom, DetailMode, and all other FPS settings untouched.
    """
    candidates = []
    try:
        import ctypes
        buf = ctypes.create_unicode_buffer(260)
        if ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, buf) == 0 and buf.value:
            candidates.append(Path(buf.value))
    except Exception:
        pass
    candidates.append(Path.home() / 'Documents')
    candidates.append(Path.home() / 'OneDrive' / 'Documents')
    seen = set()
    for docs in candidates:
        ini = docs / 'My Games' / 'Rocket League' / 'TAGame' / 'Config' / 'TASystemSettings.ini'
        key = str(ini).lower()
        if key in seen or not ini.is_file():
            continue
        seen.add(key)
        try:
            raw = ini.read_text(encoding='utf-8', errors='ignore')
            lines = raw.splitlines(keepends=True)
            in_ss = False
            changed = False
            for idx, line in enumerate(lines):
                stripped = line.strip()
                if stripped.startswith('['):
                    in_ss = (stripped.lower() == '[systemsettings]')
                    continue
                if in_ss and stripped.lower() == 'dynamiclights=false':
                    eol = '\r\n' if line.endswith('\r\n') else ('\n' if line.endswith('\n') else '')
                    lines[idx] = 'DynamicLights=True' + eol
                    changed = True
            if changed:
                ini.write_text(''.join(lines), encoding='utf-8')
        except Exception:
            pass


def needs_live_body_templates(config):
    """Only patch car body UPKs in live_lobby mode when Wheel Camber is enabled."""
    return bool(config.get('camberEnabled', False))


def prepare(args):
    began=time.monotonic()
    avatar.STOCK.update(STOCK)
    avatar.STOCK.update(BODY_STOCK)
    for name, revisions in VERIFIED_STOCK.items():
        avatar.VERIFIED_STOCK.setdefault(name, set()).update(revisions)
    import lobby_menu
    avatar.STOCK['MENU_Main_p.upk']=lobby_menu.STOCK
    avatar.VERIFIED_STOCK.setdefault('MENU_Main_p.upk',set()).update(lobby_menu.SUPPORTED)
    avatar.closed()
    state=args.state
    if (state/'session.json').exists():avatar.restore_coordinated(state)
    config=json.loads(args.config.read_text(encoding='utf-8')) if args.config.exists() else {}
    enabled = False
    live_lobby = bool(getattr(args, 'live_lobby', False))
    camber = normalize_camber(config.get('camberDegrees', 0.0)) if config.get('camberEnabled',True) and not live_lobby else 0.0
    # Live wheel edits need the neutral rotation-enabled body templates loaded
    # before native animation setup. Skip all 183 body UPKs when Wheel Camber
    # is disabled so normal launches only prepare TAGame.upk + MENU_Main_p.upk.
    body_camber = (1.0 if needs_live_body_templates(config) else 0.0) if live_lobby else camber
    from live_appearance import wire as appearance_wire
    appearance_config=appearance_wire(state.parent) if live_lobby else ''
    if not enabled and camber == 0 and not live_lobby:return 'Underglow and wheel camber are disabled.'
    brightness = normalize_brightness(config.get('brightness', 100.0))
    cooked=args.game/'TAGame/CookedPCConsole'
    # Underglow and camber both patch TAGame.upk at verified positions. A copy
    # that is none of the verified versions (changed by another tool, damaged,
    # or a newer game) is left alone and reported (report 23) instead of
    # failing the whole launch.
    def _stat_digest(path):
        st1 = path.stat()
        h = avatar.digest(path)
        st2 = path.stat()
        sig = (st1.st_size, st1.st_mtime_ns) if (st1.st_size == st2.st_size and st1.st_mtime_ns == st2.st_mtime_ns) else None
        return h, sig
    verified_stats = {}
    revision, tagame_sig = _stat_digest(cooked/'TAGame.upk')
    if tagame_sig is not None:
        verified_stats['TAGame.upk'] = tagame_sig
    if revision!=STOCK['TAGame.upk'] and revision not in UPDATED_TAGAME:
        features=[name for name,on in (('underglow',enabled),('wheel_camber',bool(camber))) if on]
        label=('Underglow and wheel camber were' if len(features)==2 else
               'Underglow was' if enabled else 'Wheel camber was')
        return ('Underglow and wheel camber were not prepared.'+
                compatibility_notice([(file_skip_sentence(label,'TAGame.upk'),features,[('TAGame.upk',revision)])]))
    parts = []
    supported = dict(STOCK) if enabled else {}
    io_workers = min(8, os.cpu_count() or 1)
    core_future = None
    engine_future = None
    with ThreadPoolExecutor(max_workers=io_workers) as io_pool:
        if live_lobby:
            core_future = io_pool.submit(avatar.digest, cooked/'Core.upk')
            engine_future = io_pool.submit(avatar.digest, cooked/'Engine.upk')
            import lobby_menu
            menu_path=cooked/'MENU_Main_p.upk'
            menu_revision, menu_sig = _stat_digest(menu_path)
            if menu_sig is not None:
                verified_stats['MENU_Main_p.upk'] = menu_sig
            if menu_revision not in lobby_menu.SUPPORTED and not lobby_menu.is_supported_file(menu_path, args.keys):
                # Same as an unknown TAGame.upk above: leave the game files
                # alone and say so instead of failing the launch (issue 158).
                return ('Underglow and wheel camber were not prepared.'+
                        compatibility_notice([(file_skip_sentence('Live appearance changes were','MENU_Main_p.upk'),
                                               ['live_appearance'],[('MENU_Main_p.upk',menu_revision)])]))
            supported['TAGame.upk']=revision
            supported['MENU_Main_p.upk']=menu_revision
        skipped = []
        if body_camber:
            # Camber edits each car package at known positions, so only exact
            # verified versions are patched. A car the game updated since is
            # skipped (and reported) instead of blocking every appearance feature.
            body_targets = selected_bodies({'camberAllCars':True} if live_lobby else config,cooked,BODY_STOCK)
            def _check_body(item):
                name, expected = item
                observed, sig = _stat_digest(cooked / name)
                return name, expected, observed, sig
            for name, expected, observed, sig in io_pool.map(_check_body, body_targets.items()):
                if observed == expected:
                    supported[name] = expected
                    if sig is not None:
                        verified_stats[name] = sig
                else:
                    skipped.append((name, observed))
            if any(name in BODY_STOCK for name in supported):
                supported['TAGame.upk']=STOCK['TAGame.upk']
            elif skipped:
                camber=0.0
            elif not live_lobby:
                raise ValueError('No supported car animation packages were found for wheel camber.')
        if skipped:parts.append((car_skip_sentence(skipped),['wheel_camber'],skipped))
        notice=compatibility_notice(parts)
        if not enabled and camber == 0 and not live_lobby:return 'Underglow and wheel camber were not prepared.'+notice
        if 'TAGame.upk' in supported: supported['TAGame.upk'] = revision
        os.environ['ROCKETSWAP_GAME_ROOT']=str(args.game)
        import underglow_package
        state.mkdir(parents=True,exist_ok=True)
        records={'cooked':str(cooked.resolve()),'files':{},'token':uuid.uuid4().hex, 'brightness':brightness, 'camberDegrees':camber, 'liveLobby':1 if live_lobby else 0}
        with tempfile.TemporaryDirectory(prefix='prepare-',dir=state) as folder:
            work=Path(folder)
            module=Path(__file__).with_name('NativeUnderGlowStock.abc')
            keys_hash=avatar.digest(args.keys)
            module_hash=avatar.digest(module)
            # Recognize the exact old cache identity, but verify each migrated file.
            legacy_sources={name:expected for name,expected in supported.items() if name in STOCK}
            if camber:legacy_sources.update({name:expected for name,expected in BODY_STOCK.items() if (cooked/name).is_file()})
            legacy=LegacyAppearance(state/'prepared-cache',dict(sources=legacy_sources,
                keys=keys_hash,module=module_hash,brightness=brightness,
                camber=camber,enabled=enabled,appearanceRevision=4),legacy_sources)
            report={'files':{}}
            isolated_aliases={}
            ephemeral_links=[]
            if live_lobby:
                import live_lobby as lobby_config
                # Both New Year lobbies are prepared, so Day and Night can switch in the running game.
                day_session = lobby_config.day_temple_session(state.parent) if lobby_menu.day_temple_installed(cooked) else {}
                records.update(day_session)
                day_slot = day_session.get('dayTempleSlot', '')
                # Clean any leftover rs_lobby_*.upk hardlinks from an interrupted run.
                for stale in cooked.glob('rs_lobby_*.upk'):
                    try: stale.unlink(missing_ok=True)
                    except OSError: pass
                # If Match Map Override is enabled, isolate the 13 standard Soccar lobby arenas
                # behind zero-space NTFS hardlinks (rs_lobby_<arena>.upk) pointing to the untouched
                # stock .upk files BEFORE Match Map Override replaces the real *_P.upk files.
                # Map Merge replaces the same *_P.upk files, so it needs the same isolation.
                mm_enabled = False
                for mm_cfg_name in ('match-map.json', 'map-merge.json'):
                    mm_cfg_path = state.parent / 'Profiles' / mm_cfg_name
                    if mm_cfg_path.is_file():
                        try: mm_enabled = mm_enabled or bool(json.loads(mm_cfg_path.read_text(encoding='utf-8')).get('enabled', False))
                        except (OSError, ValueError): pass
                if mm_enabled:
                    import shutil as _shutil
                    import rl_upk_editor as _editor
                    _prov = _editor.DecryptionProvider(str(args.keys))
                    _default_key = _editor.DEFAULT_KEY
                    _alias_cache = state / 'lobby-alias-cache'
                    for lvl in lobby_menu.ISOLATED_LOBBY_MAPS + (lobby_menu.DAY_TEMPLE[:1] if day_slot else ()):
                        src_upk = cooked / (lvl + '.upk')
                        if not src_upk.is_file(): continue
                        alias_name = 'rs_lobby_' + lvl
                        dst_upk = cooked / (alias_name + '.upk')
                        _summary, _, _enc, _src_key = _editor.find_valid_key(src_upk, _prov)
                        if _src_key == _default_key:
                            try:
                                os.link(src_upk, dst_upk)
                            except OSError:
                                _shutil.copy2(src_upk, dst_upk)
                        else:
                            # Per-package keyed maps (e.g. CHN_Stadium_P, Music_P, Stadium_Race_Day_P)
                            # must be re-encrypted with DEFAULT_KEY because Rocket League looks up
                            # per-package AES keys by filename and falls back to DEFAULT_KEY for
                            # unknown filenames like rs_lobby_*.
                            _alias_cache.mkdir(parents=True, exist_ok=True)
                            _cached = _alias_cache / (avatar.digest(src_upk) + '.upk')
                            if not _cached.is_file():
                                _plain_hdr = _editor.DecryptionProvider.decrypt_ecb(_src_key, _enc)
                                _reenc_hdr = _editor.DecryptionProvider.encrypt_ecb(_default_key, _plain_hdr)
                                _raw = bytearray(src_upk.read_bytes())
                                _raw[_summary.name_offset:_summary.name_offset + len(_reenc_hdr)] = _reenc_hdr
                                avatar.atomic(_cached, bytes(_raw))
                            try:
                                os.link(_cached, dst_upk)
                            except OSError:
                                _shutil.copy2(_cached, dst_upk)
                        isolated_aliases[lvl] = alias_name
                        ephemeral_links.append(dst_upk.name)
                menu_cache = PreparedCache(state / 'lobby-menu-cache', dict(
                    source=menu_revision, keys=keys_hash,
                    isolatedAliases=isolated_aliases, daySlot=day_slot, lobbyMenuRevision=5))
                menu_hashes = menu_cache.load_hashes(work, ['MENU_Main_p.upk'])
                if menu_hashes:
                    report['files']['MENU_Main_p.upk'] = {'applied': menu_hashes['MENU_Main_p.upk']}
                else:
                    menu_record=lobby_menu.build(cooked/'MENU_Main_p.upk',work/'MENU_Main_p.upk',args.keys,work,isolated_aliases=isolated_aliases or None,day_slot=day_slot)
                    report['files']['MENU_Main_p.upk']=menu_record
                    menu_cache.save(work, ['MENU_Main_p.upk'])
            if ephemeral_links:
                records['ephemeral']=ephemeral_links
            cached_files=0;rebuilt_bodies=0;migrated_files=0
            preparation_started=time.monotonic()
            if enabled or camber or live_lobby:
                glow_sources={name:expected for name,expected in supported.items() if name in STOCK}
                glow_cache=PreparedCache(state/'underglow-cache',dict(sources=glow_sources,
                    keys=keys_hash,module=module_hash,brightness=brightness,camber=camber,enabled=enabled,appearanceRevision=48,liveLobby=live_lobby,appearanceConfig=appearance_config,coreHash=core_future.result() if core_future else '',engineHash=engine_future.result() if engine_future else ''))
                glow_hashes=glow_cache.load_hashes(work,glow_sources)
                if not live_lobby and not camber and not glow_hashes and legacy.load(work,glow_sources):
                    migrated_files+=len(glow_sources)
                    glow_cache.save(work,glow_sources)
                    glow_hashes={name:avatar.digest(work/name) for name in glow_sources}
                if glow_hashes:
                    cached_files+=len(glow_sources)
                    report['files'].update({name:{'applied':glow_hashes[name]} for name in glow_sources})
                else:
                    glow_report=underglow_package.build(cooked/'TAGame.upk',work,args.keys,module,quiet=True,brightness=brightness,camber=camber,enabled=enabled,live_lobby=live_lobby,appearance_config=appearance_config)
                    report['files'].update(glow_report['files'])
                    glow_cache.save(work,glow_sources)
            jobs=[]
            body_items=[(name,expected) for name,expected in supported.items() if name in BODY_STOCK]
            if body_items:
                def _load_body(item):
                    name, expected = item
                    cache = body_cache(state, name, expected, keys_hash, body_camber)
                    hashes = cache.load_hashes(work, [name])
                    return name, expected, hashes
                for name, expected, hashes in io_pool.map(_load_body, body_items):
                    if hashes:
                        cached_files += 1
                        report['files'][name] = {'applied': hashes[name]}
                    else:
                        jobs.append((str(state),str(cooked),str(work),str(args.keys),name,expected,keys_hash,body_camber))
            workers=min(8,os.cpu_count() or 1,len(jobs))
            if len(jobs)==1:
                name,record=prepare_body_job(jobs[0]);report['files'][name]=record
            elif jobs:
                with ProcessPoolExecutor(max_workers=workers) as pool:
                    futures=[pool.submit(prepare_body_job,job) for job in jobs]
                    for future in as_completed(futures):
                        name,record=future.result();report['files'][name]=record
            rebuilt_bodies=len(jobs)
            build_seconds=round(time.monotonic()-preparation_started,3)
            (state / 'backups').mkdir(parents=True, exist_ok=True)
            def _ensure_backup(item):
                name, record = item
                expected = supported[name]
                backup = state / 'backups' / (expected + '.upk')
                if not backup.exists():
                    avatar.atomic(backup, (cooked / name).read_bytes())
                if avatar.digest(backup) != expected:
                    raise ValueError('The underglow backup failed verification')
                return name, {'before': expected, 'original': expected, 'applied': record['applied']}
            for name, rec in io_pool.map(_ensure_backup, sorted(report['files'].items())):
                records['files'][name] = rec
            ready=state/('ready-'+uuid.uuid4().hex)
            command=([sys.executable] if getattr(sys,'frozen',False) else
                     [sys.executable,str(Path(avatar.__file__).resolve())])
            command+=['--underglow','--watch','--state',str(state),'--parent',str(args.parent),
                      '--ready',str(ready),'--token',records['token']]
            process=subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            for _ in range(200):
                if ready.exists():break
                if process.poll() is not None:raise ValueError('Underglow recovery could not start')
                time.sleep(.05)
            else:
                process.terminate();raise ValueError('Underglow recovery did not become ready')
            records['watcher']=process.pid
            avatar.atomic(state/'session.json',json.dumps(records).encode())
            try:
                avatar.closed()
                def _install_one(item):
                    name, record = item
                    target_path = cooked / name
                    expected_sig = verified_stats.get(name)
                    st = target_path.stat()
                    if expected_sig is None or (st.st_size, st.st_mtime_ns) != expected_sig:
                        if avatar.digest(target_path) != record['before']:
                            raise ValueError('A game file changed during preparation')
                    avatar.atomic(target_path, (work / name).read_bytes(), sync=False)
                    if avatar.digest(target_path) != record['applied']:
                        raise ValueError('Installed underglow failed verification')
                for _ in io_pool.map(_install_one, records['files'].items()):
                    pass
            except Exception:
                avatar.restore_coordinated(state)
                raise
    avatar.atomic(state/'preparation-timing.json',json.dumps(dict(seconds=round(time.monotonic()-began,3),
        cachedFiles=cached_files,totalFiles=len(supported),brightness=brightness,
        camberDegrees=camber,camberAllCars=config.get('camberAllCars',False),
        camberBody=config.get('camberBody','Body_Octane_SF.upk'),rebuiltBodies=rebuilt_bodies,migratedFiles=migrated_files,
        preparationSeconds=build_seconds,workers=workers)).encode())
    return ('Wheel appearance prepared.' if not enabled else 'Underglow and wheel appearance prepared.')+notice
