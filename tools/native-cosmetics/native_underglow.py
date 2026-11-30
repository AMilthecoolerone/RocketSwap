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
from concurrent.futures import ProcessPoolExecutor, as_completed
from underglow_brightness import normalize_brightness
from wheel_camber import normalize_camber, supported_bodies, selected_bodies

BODY_STOCK = supported_bodies()

STOCK={
    'TAGame.upk':'ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972',
    'GFx_GarageMenu_SF.upk':'bac838c520986b538978f46c724f123faf3d874965c022cdbbcfcc80dba377d1',
}
# Later verified stock TAGame revisions (same set as probe_underglow_tab.SUPPORTED_HASHES).
UPDATED_TAGAME = frozenset({'6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
                            '599bbd96ae751d7700484c287a94906b090ecd4c1e4c77493e5c9628cce34215'})
VERIFIED_STOCK = {'TAGame.upk': UPDATED_TAGAME}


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


def prepare(args):
    began=time.monotonic()
    avatar.STOCK.update(STOCK)
    avatar.STOCK.update(BODY_STOCK)
    avatar.closed()
    state=args.state
    if (state/'session.json').exists():avatar.restore_coordinated(state)
    config=json.loads(args.config.read_text(encoding='utf-8')) if args.config.exists() else {}
    enabled = bool(config.get('enabled',False))
    camber = normalize_camber(config.get('camberDegrees', 0.0)) if config.get('camberEnabled',True) else 0.0
    if not enabled and camber == 0:return 'Underglow and wheel camber are disabled.'
    brightness = normalize_brightness(config.get('brightness', 100.0))
    cooked=args.game/'TAGame/CookedPCConsole'
    # Underglow and camber both patch TAGame.upk at verified positions. A copy
    # that is none of the verified versions (changed by another tool, damaged,
    # or a newer game) is left alone and reported (report 23) instead of
    # failing the whole launch.
    revision=avatar.digest(cooked/'TAGame.upk')
    if revision!=STOCK['TAGame.upk'] and revision not in UPDATED_TAGAME:
        features=[name for name,on in (('underglow',enabled),('wheel_camber',bool(camber))) if on]
        label=('Underglow and wheel camber were' if len(features)==2 else
               'Underglow was' if enabled else 'Wheel camber was')
        return ('Underglow and wheel camber were not prepared.'+
                compatibility_notice([(file_skip_sentence(label,'TAGame.upk'),features,[('TAGame.upk',revision)])]))
    parts = []
    if enabled:
        garage=avatar.digest(cooked/'GFx_GarageMenu_SF.upk')
        if garage!=STOCK['GFx_GarageMenu_SF.upk']:
            enabled=False
            parts.append((file_skip_sentence('Underglow was','GFx_GarageMenu_SF.upk'),['underglow'],
                          [('GFx_GarageMenu_SF.upk',garage)]))
    supported = dict(STOCK) if enabled else {}
    skipped = []
    if camber:
        # Camber edits each car package at known positions, so only exact
        # verified versions are patched. A car the game updated since is
        # skipped (and reported) instead of blocking every appearance feature.
        for name,expected in selected_bodies(config,cooked,BODY_STOCK).items():
            observed=avatar.digest(cooked/name)
            if observed==expected:supported[name]=expected
            else:skipped.append((name,observed))
        if any(name in BODY_STOCK for name in supported):
            supported['TAGame.upk']=STOCK['TAGame.upk']
        elif skipped:
            camber=0.0
        else:
            raise ValueError('No supported car animation packages were found for wheel camber.')
    if skipped:parts.append((car_skip_sentence(skipped),['wheel_camber'],skipped))
    notice=compatibility_notice(parts)
    if not enabled and camber == 0:return 'Underglow and wheel camber were not prepared.'+notice
    if 'TAGame.upk' in supported: supported['TAGame.upk'] = revision
    for name,expected in supported.items():
        if avatar.digest(cooked/name)!=expected:
            raise ValueError('A game file changed while underglow and wheel camber were being prepared. '
                             'Retry the launch: '+name)
    os.environ['ROCKETSWAP_GAME_ROOT']=str(args.game)
    import underglow_package
    state.mkdir(parents=True,exist_ok=True)
    records={'cooked':str(cooked.resolve()),'files':{},'token':uuid.uuid4().hex, 'brightness':brightness, 'camberDegrees':camber}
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
        cached_files=0;rebuilt_bodies=0;migrated_files=0
        preparation_started=time.monotonic()
        if enabled or camber:
            glow_sources={name:expected for name,expected in supported.items() if name in STOCK}
            glow_cache=PreparedCache(state/'underglow-cache',dict(sources=glow_sources,
                keys=keys_hash,module=module_hash,brightness=brightness,camber=camber,enabled=enabled,appearanceRevision=5))
            glow_cached=glow_cache.load(work,glow_sources)
            if not camber and not glow_cached and legacy.load(work,glow_sources):
                glow_cached=True;migrated_files+=len(glow_sources)
                glow_cache.save(work,glow_sources)
            if glow_cached:
                cached_files+=len(glow_sources)
                report['files'].update({name:{'applied':avatar.digest(work/name)} for name in glow_sources})
            else:
                report=underglow_package.build(cooked/'TAGame.upk',work,args.keys,module,quiet=True,brightness=brightness,camber=camber,enabled=enabled)
                glow_cache.save(work,glow_sources)
        jobs=[]
        for name,expected in supported.items():
            if name not in BODY_STOCK:continue
            cache=body_cache(state,name,expected,keys_hash,camber)
            hit=cache.load(work,[name])
            if hit:
                cached_files+=1
                report['files'][name]={'applied':avatar.digest(work/name)}
            else:
                jobs.append((str(state),str(cooked),str(work),str(args.keys),name,expected,keys_hash,camber))
        workers=min(4,os.cpu_count() or 1,len(jobs))
        if len(jobs)==1:
            name,record=prepare_body_job(jobs[0]);report['files'][name]=record
        elif jobs:
            with ProcessPoolExecutor(max_workers=workers) as pool:
                futures=[pool.submit(prepare_body_job,job) for job in jobs]
                for future in as_completed(futures):
                    name,record=future.result();report['files'][name]=record
        rebuilt_bodies=len(jobs)
        build_seconds=round(time.monotonic()-preparation_started,3)
        for name,record in sorted(report['files'].items()):
            expected=supported[name];backup=state/'backups'/(expected+'.upk')
            if not backup.exists():avatar.atomic(backup,(cooked/name).read_bytes())
            if avatar.digest(backup)!=expected:raise ValueError('The underglow backup failed verification')
            records['files'][name]={'before':expected,'original':expected,'applied':record['applied']}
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
            for name,record in records['files'].items():
                avatar.closed()
                if avatar.digest(cooked/name)!=record['before']:raise ValueError('A game file changed during preparation')
                avatar.atomic(cooked/name,(work/name).read_bytes())
                if avatar.digest(cooked/name)!=record['applied']:raise ValueError('Installed underglow failed verification')
        except Exception:
            avatar.restore_coordinated(state)
            raise
    avatar.atomic(state/'preparation-timing.json',json.dumps(dict(seconds=round(time.monotonic()-began,3),
        cachedFiles=cached_files,totalFiles=len(supported),brightness=brightness,
        camberDegrees=camber,camberAllCars=config.get('camberAllCars',False),
        camberBody=config.get('camberBody','Body_Octane_SF.upk'),rebuiltBodies=rebuilt_bodies,migratedFiles=migrated_files,
        preparationSeconds=build_seconds,workers=workers)).encode())
    return ('Wheel appearance prepared.' if not enabled else 'Underglow and wheel appearance prepared.')+notice
