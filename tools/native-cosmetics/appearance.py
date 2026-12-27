"""Local headlights and cosmetic credits; retains recovery for retired sky edits."""
from pathlib import Path
import json,struct,hashlib,os,re,subprocess,sys,tempfile,time,uuid,shutil,io,zlib
import rl_upk_editor as u
import native_avatar as avatar
import headlights
import cosmetic_credits
import appearance_results

def sha(data):return hashlib.sha256(data).hexdigest()
def config(raw):
    result={}
    for key,default in (('headlights','5599FF'),):
        enabled=raw.get(key+'Enabled',False);color=raw.get(key+'Color',default)
        if type(enabled) is not bool or not isinstance(color,str) or not re.fullmatch('[0-9a-fA-F]{6}',color):raise ValueError('Invalid appearance color.')
        result[key+'Enabled']=enabled;result[key+'Color']=color.upper()
    enabled=raw.get('creditsEnabled',False);amount=raw.get('creditsAmount',0)
    if type(enabled) is not bool or type(amount) is not int or not 0<=amount<=2000000000:raise ValueError('Invalid cosmetic credits amount.')
    result.update(creditsEnabled=enabled,creditsAmount=amount)
    tour_enabled=raw.get('tournamentCreditsEnabled',False);tour_amount=raw.get('tournamentCreditsAmount',0)
    if type(tour_enabled) is not bool or type(tour_amount) is not int or not 0<=tour_amount<=2000000000:raise ValueError('Invalid cosmetic tournament credits amount.')
    result.update(tournamentCreditsEnabled=tour_enabled,tournamentCreditsAmount=tour_amount)
    # Retired rainbow-car keys are deliberately ignored, including stale values.
    return result

def headlamp_package(source,target,keys,work,color):
    headlights.build(source,target,keys,work,color)


def restore(state,token=None):
    state=Path(state);journal=state/'session.json'
    if not journal.exists():return
    record=json.loads(journal.read_text('utf-8'))
    if token is not None and record['token']!=token:return
    avatar.closed();cooked=Path(record['cooked']).resolve()
    if cooked.name.lower()!='cookedpcconsole' or cooked.parent.name.lower()!='tagame':raise ValueError('Invalid appearance recovery directory.')
    for item in reversed(record['changes']):
        name=item['name'];offset=item['offset'];size=item['size']
        if type(offset) is not int or type(size) is not int or offset<0 or size<=0 or any(not re.fullmatch('[a-f0-9]{64}',item[k]) for k in ('before','after')):raise ValueError('Invalid appearance recovery record.')
        if not re.fullmatch(r'[A-Za-z0-9_]+\.(tfc|upk)',name):raise ValueError('Invalid appearance recovery file.')
        path=cooked/name
        if path.is_symlink():raise ValueError('Appearance recovery file is redirected.')
        with path.open('rb') as f:f.seek(offset);current=f.read(size) if not name.endswith('.upk') else f.read()
        current_hash=sha(current)
        if current_hash==item['before']:continue
        if current_hash!=item['after']:
            if name=='TAGame.upk' and current_hash in avatar.verified_stock('TAGame.upk'):continue
            raise ValueError('Appearance file changed elsewhere; recovery backup preserved.')
        original=(state/'backups'/item['before']).read_bytes()
        if sha(original)!=item['before']:raise ValueError('Appearance recovery backup failed verification.')
        if name.endswith('.upk'):avatar.atomic(path,original)
        else:
            with path.open('r+b') as f:f.seek(offset);f.write(original);f.flush();os.fsync(f.fileno())
    journal.unlink()

def build_native_changes(source,target,keys,work,settings):
    if settings["headlightsEnabled"]:headlamp_package(source,target,keys,work,settings["headlightsColor"])
    if settings["creditsEnabled"]:
        provider=u.DecryptionProvider(str(keys));plain=work/"credits.plain"
        credit_source=work/'credits-source.upk'
        shutil.copyfile(target if target.exists() else source,credit_source)
        u.unpack_package(str(credit_source),str(plain),provider)
        p=u.parse_decrypted_package(plain);data=bytearray(p.file_bytes)
        for index,raw in cosmetic_credits.build_shop_ownership_changes(p,settings["creditsEnabled"]).items():
            e=p.exports[index-1];e.serial_offset=len(data);e.serial_size=len(raw);data+=raw
        data[p.summary.export_offset:p.summary.depends_offset]=b"".join(u.serialize_export_entry(e,p.summary) for e in p.exports)
        avatar.write_package(credit_source,target,data,provider)
        check=work/"credits.check";u.unpack_package(str(target),str(check),provider)
        if check.read_bytes()!=data:raise ValueError("Shop ownership helper failed roundtrip verification.")
    return {('TAGame.upk',0,source.stat().st_size):(source.read_bytes(),target.read_bytes())}

# What reading or editing a damaged or unsupported package raises. Disk errors
# are not included: they need other advice and still stop the launch.
UNREADABLE=(ValueError,LookupError,EOFError,OverflowError,struct.error,zlib.error)

def skip_message(settings,source,error):
    """Leave the feature out and say why, like Underglow does (issue 128)."""
    from native_underglow import compatibility_notice,file_skip_sentence
    features=[]
    if settings['headlightsEnabled']:features.append('headlights')
    if settings['creditsEnabled'] or settings['tournamentCreditsEnabled']:features.append('credits')
    notice=compatibility_notice([(file_skip_sentence(' and '.join(features).capitalize()+' were',source.name),
                                  features,[(source.name,avatar.digest(source))])])
    return ('Appearance was not prepared.'+notice+' reason='+type(error).__name__+
            ' detail='+' '.join(str(error).split())[:400])

def prepare(args):
    avatar.closed();state=Path(args.state)
    if (state/'session.json').exists():avatar.restore_coordinated(state)
    settings=config(json.loads(args.config.read_text('utf-8')) if args.config.exists() else {})
    if getattr(args,'live_lobby',False):settings['headlightsEnabled']=False
    if not settings["headlightsEnabled"] and not settings["creditsEnabled"]:return "Appearance is off."
    cooked=(args.game/'TAGame/CookedPCConsole').resolve();state.mkdir(parents=True,exist_ok=True)
    changes={}
    with tempfile.TemporaryDirectory(prefix='appearance-',dir=state) as folder:
        work=Path(folder)
        if True:
            source=cooked/'TAGame.upk';target=work/'TAGame.upk'
            if source.is_symlink():raise ValueError('Headlight package is redirected.')
            native_settings={k:v for k,v in settings.items() if k in ("headlightsEnabled","headlightsColor","creditsEnabled")}
            native_identity=appearance_results.inputs(cooked,args.keys,native_settings,False)
            def build_native():
                return build_native_changes(source,target,args.keys,work,settings)
            # This step has not changed a game file yet, so leaving the feature out is safe.
            try:changes.update(appearance_results.resolve(state/"prepared",cooked,native_identity,build_native))
            except UNREADABLE as error:return skip_message(settings,source,error)

        token=uuid.uuid4().hex;ready=state/('ready-'+token)
        command=[sys.executable] if getattr(sys,'frozen',False) else [sys.executable,str(Path(avatar.__file__).resolve())]
        command+=['--watch','--state',str(state),'--parent',str(args.parent),'--ready',str(ready),'--token',token]
        watcher=subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists():break
            if watcher.poll() is not None:raise ValueError('Appearance recovery could not start.')
            time.sleep(.05)
        else:watcher.terminate();raise ValueError('Appearance recovery did not become ready.')
        records=[]
        for (name,offset,size),(before,after) in changes.items():
            backup=state/'backups'/sha(before)
            if not backup.exists():avatar.atomic(backup,before)
            if sha(backup.read_bytes())!=sha(before):raise ValueError('Appearance backup verification failed.')
            records.append(dict(name=name,offset=offset,size=len(after),before=sha(before),after=sha(after)))
        avatar.atomic(state/'session.json',json.dumps(dict(kind='appearance',cooked=str(cooked),token=token,watcher=watcher.pid,changes=records)).encode())
        try:
            for (name,offset,size),(before,after) in changes.items():
                avatar.closed();path=cooked/name
                with path.open('rb') as f:f.seek(offset);actual=f.read(size)
                if actual!=before:raise ValueError('Appearance source changed during preparation.')
                if name.endswith('.upk'):avatar.atomic(path,after)
                else:
                    with path.open('r+b') as f:f.seek(offset);f.write(after);f.flush();os.fsync(f.fileno())
                with path.open('rb') as f:f.seek(offset);verified=f.read(len(after))
                if verified!=after:raise ValueError('Installed appearance failed verification.')
        except Exception:restore(state,token);raise
    return 'Headlights and cosmetic credits prepared. Originals restore after game exit.'
