"""Durable per-file mutation ownership; conservative migration of old ledgers."""
from pathlib import Path
import hashlib
import uuid

import local_product_registry as registry
import save_profiles as profiles
from nixwrap.save_file._validation import SaveProblem,read_save

NAME='save-recovery-targets.json'

def records(root):
    values=registry.update(root/NAME)
    for value in values:
        if not isinstance(value,dict) or value.get('version')!=1 or not isinstance(value.get('source'),str) or not isinstance(value.get('owned'),list):
            raise SaveProblem('recovery_pending','recovery_manifest','The per-file ownership ledger is invalid')
        source=Path(value['source'])
        if source.suffix.casefold()!='.save' or profiles.canonical(source)!=value['source']:
            raise SaveProblem('recovery_pending','recovery_path','The managed save path is invalid')
        if value.get('state') not in ('pending','applied','cleaned') or len(normalized(value['owned']))!=len(value['owned']):
            raise SaveProblem('recovery_pending','recovery_ownership','The per-file ownership evidence is incomplete or conflicting')
    return values

def normalized(values):
    result={}
    for value in values:
        if not isinstance(value,dict):continue
        try:
            key=uuid.UUID(str(value.get('InstanceID',''))).hex
            if not int(key,16) or type(value.get('ProductID')) is not int or value['ProductID']<=0:continue
            if key in result and (result[key]['ProductID'],result[key].get('Attributes',[]))!=(value['ProductID'],value.get('Attributes',[])):
                raise SaveProblem('recovery_pending','ownership_conflict','A local instance has conflicting ownership metadata')
            result[key]=value
        except (ValueError,TypeError,AttributeError) as error:
            if isinstance(error,SaveProblem):raise
    return result

def referenced(parsed):
    import spawn_item as s
    found={s.numeric_instance_id(parsed['objects'][i].get('InstanceID')) for i in parsed['properties'].get('OnlineProducts',[])}
    for obj in parsed['objects']:
        for name in ('OnlineProducts128','OnlineProductInstanceIDs128','NewProductIDs128'):
            found.update(s.numeric_instance_id(value) for value in obj.get(name,[]))
    found.discard(0)
    return found

def matching(parsed,owned,required=False):
    import spawn_item as s
    actual={}
    for obj in parsed['objects']:
        if obj.get('__type')=='TAGame.OnlineProduct_TA':actual.setdefault(s.numeric_instance_id(obj.get('InstanceID')),[]).append(obj)
    references=referenced(parsed);result={}
    for key,record in normalized(owned).items():
        ident=int(key,16)
        if ident not in references:continue
        candidates=actual.get(ident,[])
        expected=s.product_variant_key(record)
        matches=[]
        for candidate in candidates:
            document={'ProductID':candidate.get('ProductID'),'Attributes':[]}
            paint=s.product_paint_id(parsed,candidate);title=s.product_title_id(parsed,candidate)
            if paint:document['Attributes'].append({'Key':'Painted','Value':paint})
            if title:document['Attributes'].append({'Key':'TitleId','Value':title})
            matches.append(s.product_variant_key(document)==expected)
        if matches and all(matches):result[key]=record
        elif required:
            raise SaveProblem('recovery_pending','ownership_verification','A managed instance does not match its recorded product/paint/title')
        else:profiles.diagnostic('legacy_ownership_unverified',reason='Instance metadata did not establish ownership')
    return result

def record_mutation(root,source,owned,snapshot,stage,backup,operation):
    import spawn_item as s
    records(root)
    snapshot.revalidate();staged=read_save(stage)
    if Path(backup).parent.name!='RocketSwap Backups' or Path(backup).parent.parent.resolve()!=Path(source).parent.resolve() or hashlib.sha256(Path(backup).read_bytes()).hexdigest()!=snapshot.sha256:
        raise SaveProblem('recovery_pending','mutation_backup','The managed mutation backup failed verification')
    info=profiles.descriptor(source);available=normalized(owned)
    # Only actual stage references establish new per-file ownership. Keep prior
    # owned IDs too, because an older cloud/cache generation may reintroduce one.
    present=referenced(staged.parsed)|referenced(snapshot.parsed)
    available={k:v for k,v in available.items() if int(k,16) in present}
    nonce=uuid.uuid4().hex
    def edit(values):
        previous=next((v for v in values if v.get('source')==info['source']),None)
        combined=normalized(previous['owned'] if previous else []);combined.update(available)
        value=dict(version=1,source=info['source'],profile=info['key'],platform=info['platform'],
                   owned=list(combined.values()),before=snapshot.sha256,applied=staged.sha256,
                   backup=profiles.canonical(backup),backupSHA256=snapshot.sha256,
                   operation=operation,state='pending',nonce=nonce)
        return [v for v in values if v.get('source')!=info['source']]+[value]
    registry.update(root/NAME,edit)
    return nonce

def mark(root,source,nonce,state='applied'):
    key=profiles.canonical(source)
    def edit(values):
        value=next((v for v in values if v.get('source')==key and v.get('nonce')==nonce),None)
        if value is None:raise SaveProblem('recovery_pending','mutation_owner','Managed mutation ownership changed before commit')
        value['state']=state
        return values
    registry.update(root/NAME,edit)

def cleanup_targets(root,global_owned,selected_save=None):
    """Return validated sources and proven IDs, never parse-and-ignore required failures."""
    import spawn_item as s
    known=records(root);owned_global=normalized(global_owned)
    if selected_save:
        # Explicit diagnostics never fall back to another file/profile.
        read_save(selected_save)
        wanted_path=profiles.canonical(selected_save)
        known=[v for v in known if v['source']==wanted_path]
    required={v['source']:v for v in known}
    replay=registry.update(root/'car-preset-session-slots.json')
    for record in replay:
        if not isinstance(record,dict) or not isinstance(record.get('save'),str):
            raise SaveProblem('recovery_pending','legacy_replay','The legacy per-file replay ledger is invalid')
        path=profiles.canonical(record['save'])
        if selected_save and path!=profiles.canonical(selected_save):continue
        ids={str(slot[2]).replace('-','').lower() for entry in record.get('loadouts',[]) for slot in entry.get('slots',[]) if isinstance(slot,list) and len(slot)>=3}
        evidence=[owned_global[i] for i in ids if i in owned_global]
        if evidence:required.setdefault(path,dict(source=path,owned=evidence,legacy=True))
    if not owned_global and not required:return []
    paths=[Path(selected_save)] if selected_save else []
    if not selected_save:
        try:paths=s.locate_all_saves()
        except FileNotFoundError:pass
        except SaveProblem as error:
            if required:
                raise SaveProblem('recovery_pending','target_discovery',error.detail,
                                  underlying=error.diagnostic()) from error
            raise
    paths.extend(Path(path) for path in required)
    result=[];seen=set()
    for source in paths:
        key=profiles.canonical(source)
        if key in seen:continue
        seen.add(key);record=required.get(key)
        try:snapshot=read_save(source)
        except SaveProblem as error:
            path_state = error.evidence.get('pathCheck', {}).get('state')
            if record and not selected_save and path_state in ('file_missing', 'folder_missing'):
                profiles.diagnostic('managed_save_absent',filename=source.name,state=record.get('state','legacy'),
                                    missing='file' if path_state == 'file_missing' else 'directory',
                                    decision='ownership-and-backups-retained')
                continue
            if record or selected_save:
                raise SaveProblem('recovery_pending' if record else error.outcome,'required_recovery_target' if record else error.stage,
                                  error.detail,filename=source.name,underlyingOutcome=error.outcome,underlying=error.diagnostic()) from error
            profiles.diagnostic('legacy_save_skipped',**error.diagnostic())
            continue
        owned=normalized(record['owned'] if record else [])
        matches=matching(snapshot.parsed,list(owned.values()),required=True) if record else {}
        # Preserve strong per-file history even after all references disappear.
        # Supported untracked saves migrate only with actual matching local IDs.
        extras=matching(snapshot.parsed,list(owned_global.values()),required=False)
        matches.update(extras)
        if record or matches:result.append(dict(source=source,snapshot=snapshot,owned=list({**owned,**matches}.values()),record=record))
    return result
