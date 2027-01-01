"""Shared immutable, bounded compatibility checks for every save consumer."""
from __future__ import annotations
from collections import OrderedDict
from contextvars import ContextVar
import copy
from dataclasses import dataclass
from functools import wraps
import hashlib
import os
from pathlib import Path
import stat
import struct
import time

from ._crypto import OBJHEADER,aes_decrypt,crc32

MAX_SAVE_BYTES=128*1024*1024
MAX_STRING_BYTES=1024*1024
MAX_OBJECTS=250000
PUBLIC={
    'unsupported_format':"This game save uses a format RocketSwap does not support yet. Keep the save unchanged and contact support. [RS-S01]",
    'invalid_data':"The selected game save could not be verified. Let Rocket League finish saving and retry; keep your backups. [RS-S02]",
    'ambiguous_profile':"RocketSwap could not identify the game save. Open Rocket League through your launcher once, close it, then retry. [RS-S03]",
    'temporarily_unavailable':"The game save is temporarily unavailable or changing. Wait for saving and cloud sync to finish, then retry. [RS-S04]",
    'recovery_pending':"A managed game save still needs recovery. Close Rocket League and retry; keep the recovery backups. [RS-S05]",
    'launcher_save_mismatch':"RocketSwap found saves for a different launcher. Check the launcher selected in Launch. Open Rocket League through the launcher you use, reach the main menu, then close it. [RS-S06]",
    'write_blocked':"Windows did not let RocketSwap create a file in your Rocket League save folder. In Windows Security, open Ransomware protection, choose Allow an app through Controlled folder access and add RocketSwap.SaveDataBridge.exe, then retry. If you use another antivirus, allow it there. [RS-S09]",
}

class SaveProblem(ValueError):
    def __init__(self,outcome,stage,detail='',**evidence):
        self.outcome=outcome;self.stage=stage;self.detail=detail;self.evidence=evidence
        super().__init__(PUBLIC[outcome])
    def diagnostic(self):return dict(outcome=self.outcome,stage=self.stage,detail=self.detail,**self.evidence)

def invalid(stage,detail='',**evidence):raise SaveProblem('invalid_data',stage,detail,**evidence)

def span(data,offset,size,stage='bounds'):
    if type(offset) is not int or type(size) is not int or offset<0 or size<0 or offset>len(data) or size>len(data)-offset:
        invalid(stage,'Requested range is outside the immutable snapshot',offset=offset,length=size,actual=len(data))

_depth=ContextVar('save_parse_depth',default=0)
_budget=ContextVar('save_parse_budget',default=None)
object_limit=ContextVar('save_object_limit',default=None)

def bounded(function):
    @wraps(function)
    def call(*args,**kwargs):
        depth=_depth.get()
        if depth>=64:invalid('parser_depth','Nested property limit exceeded')
        remaining=_budget.get()
        if remaining is not None:
            if remaining<=0:invalid('parser_work','Property work limit exceeded')
            _budget.set(remaining-1)
        token=_depth.set(depth+1)
        try:return function(*args,**kwargs)
        except SaveProblem:raise
        except (struct.error,UnicodeError,IndexError,OverflowError) as error:
            invalid('property_decode',type(error).__name__,operation=function.__name__)
        finally:_depth.reset(token)
    return call

# Windows fstat/stat expose different ctime semantics after an overwrite.
# Compare file identity/size/write time, then revalidate the content hash at commit.
def identity(value):return (value.st_dev,value.st_ino,value.st_size,value.st_mtime_ns)

@dataclass(frozen=True)
class SaveSnapshot:
    path:Path
    raw:bytes
    stat:tuple
    sha256:str
    header:bytes
    data:bytes
    table:tuple
    parsed:dict
    def revalidate(self):
        try:
            if identity(self.path.stat())!=self.stat or hashlib.sha256(self.path.read_bytes()).hexdigest()!=self.sha256:
                raise SaveProblem('temporarily_unavailable','commit_revalidation','Source identity/content changed',filename=self.path.name)
        except SaveProblem:raise
        except OSError as error:raise SaveProblem('temporarily_unavailable','commit_revalidation',type(error).__name__,filename=self.path.name) from error

_cache=OrderedDict()

def main_profile(properties,objects):
    """Object index of the main player's profile, or None without a player list.

    Split-screen adds a profile with another LocalId for each extra player.
    """
    profiles=properties.get('Profiles')
    if not isinstance(profiles,list):return None
    valid=[i for i in profiles if type(i) is int and 0<=i<len(objects) and objects[i].get('__type')=='TAGame.Profile_TA']
    return next((i for i in valid if objects[i].get('LocalId',0)==0),valid[0] if valid else None)


def main_garage(parsed):
    """Object index and value of the main player's garage."""
    objects=parsed['objects'];chosen=main_profile(parsed.get('properties',{}),objects)
    refs=range(len(objects)) if chosen is None else objects[chosen].get('SaveObjects',[])
    matches=[i for i in refs if type(i) is int and 0<=i<len(objects) and objects[i].get('__type')=='TAGame.ProfileLoadoutSave_TA']
    if len(matches)!=1:raise ValueError('This save has an unsupported garage profile.')
    return matches[0],objects[matches[0]]


def decode(raw):
    span(raw,0,8,'envelope_header')
    length,expected=struct.unpack_from('<II',raw)
    if not length or length%16 or length!=len(raw)-8:invalid('encrypted_length','Invalid payload availability or AES alignment',declared=length,actual=len(raw)-8)
    if len(raw)>MAX_SAVE_BYTES:raise SaveProblem('unsupported_format','resource_limit','Save exceeds supported size limit')
    encrypted=raw[8:]
    if crc32(encrypted)!=expected:invalid('checksum','Rocket League checksum mismatch')
    dec=aes_decrypt(encrypted);span(dec,0,24,'decrypted_header')
    signature,layout=struct.unpack_from('<II',dec)
    if signature!=0xF005BA11 or layout!=0x7FFFFFFF:
        raise SaveProblem('unsupported_format','layout','Unrecognized decrypted header layout',signature=signature,layout=layout)
    engine,licensee,type_version,save_length=struct.unpack_from('<iiii',dec,8)
    if min(engine,licensee,type_version)<0:raise SaveProblem('unsupported_format','versions','Unsupported version field layout')
    if save_length<8:invalid('save_length','Invalid property data length',declared=save_length)
    span(dec,24,save_length-4,'save_length');end=24+save_length-4
    span(dec,end,4,'object_count');count=struct.unpack_from('<i',dec,end)[0];cursor=end+4
    if count<0 or count>MAX_OBJECTS or count>(len(dec)-cursor)//17:invalid('object_count','Impossible object table count',declared=count,available=len(dec)-cursor)
    from ._binary_parser import read_ue3,parse_property_stream
    data=dec[24:end]
    span(data,0,4,'root_header')
    if struct.unpack_from('<I',data)[0]!=OBJHEADER:invalid('root_header','Missing property stream marker')
    table=[];last=4
    for index in range(count):
        kind,cursor=read_ue3(dec,cursor);span(dec,cursor,8,'object_table')
        position,reference=struct.unpack_from('<II',dec,cursor);cursor+=8
        if not kind or len(kind)>512:invalid('object_type','Invalid object type name')
        if reference!=index:raise SaveProblem('unsupported_format','object_order','Noncontiguous object index layout')
        start=position-4
        if start<last or start<4 or start+4>len(data):invalid('object_position','Object range is outside property data',position=position,actual=len(data))
        if struct.unpack_from('<I',data,start)[0]!=OBJHEADER:invalid('object_header','Missing object property stream marker',index=index)
        table.append((kind,position,reference));last=start+4
    if len(dec)-cursor>15 or any(dec[cursor:]):invalid('trailing_data','Unexpected data after object table')
    budget=_budget.set(2000000);refs=object_limit.set(count)
    try:
        root_end=table[0][1]-4 if table else len(data)
        properties,used=parse_property_stream(data[:root_end],4)
        if used!=root_end:invalid('root_span','Root property stream does not end at the first object')
        objects=[]
        for index,(kind,position,_) in enumerate(table):
            start=position;stop=table[index+1][1]-4 if index+1<count else len(data)
            value,used=parse_property_stream(data[start:stop],0)
            if used!=stop-start:invalid('object_span','Object property stream length mismatch',index=index)
            value['__type']=kind;objects.append(value)
    finally:object_limit.reset(refs);_budget.reset(budget)
    inventory=properties.get('OnlineProducts')
    if not isinstance(inventory,list) or not any(o.get('__type')=='TAGame.ProductsSave_TA' for o in objects):
        raise SaveProblem('unsupported_format','required_inventory','Required inventory layout is unavailable')
    if any(type(i) is not int or not 0<=i<count or objects[i]['__type']!='TAGame.OnlineProduct_TA' for i in inventory) or len(set(inventory))!=len(inventory):
        invalid('inventory_references','Invalid online inventory object reference')
    def instance(value):
        if not isinstance(value,dict) or any(not isinstance(value.get(k,0),int) or isinstance(value.get(k,0),bool) or not 0<=value.get(k,0)<2**64 for k in ('UpperBits','LowerBits')):
            invalid('instance_structure','Invalid product instance structure')
        if value.get('__type','ProductInstanceID')!='ProductInstanceID':
            raise SaveProblem('unsupported_format','instance_layout','Unknown product instance structure')
    for index in inventory:
        obj=objects[index]
        if type(obj.get('ProductID')) is not int or obj['ProductID']<=0:invalid('product_structure','Invalid active inventory product')
        instance(obj.get('InstanceID'))
        attributes=obj.get('Attributes',[])
        if not isinstance(attributes,list) or any(type(i) is not int or not 0<=i<count for i in attributes):
            invalid('attribute_references','Invalid product attribute reference')
    player=main_profile(properties,objects)
    main_refs=None if player is None else objects[player].get('SaveObjects')
    for index,obj in enumerate(objects):
        if obj['__type']=='TAGame.Loadout_TA':
            products,instances=obj.get('Products'),obj.get('OnlineProducts128')
            if not isinstance(products,list) or not isinstance(instances,list) or len(products)!=len(instances) or any(type(p) is not int or p<0 for p in products):
                raise SaveProblem('unsupported_format','required_loadout','Unsupported loadout array layout')
            for value in instances:instance(value)
        if obj['__type']=='TAGame.ProductsSave_TA':
            for name in ('OnlineProductInstanceIDs128','NewProductIDs128'):
                values=obj.get(name,[])
                if not isinstance(values,list):invalid('notification_structure','Invalid product notification array')
                for value in values:instance(value)
        if obj['__type']=='TAGame.ProfileLoadoutSave_TA':
            sets,equipped=obj.get('LoadoutSets'),obj.get('EquippedLoadoutSet')
            # A split-screen player may have no presets or none equipped. RocketSwap
            # only uses the main player's garage, so only that one must be complete.
            extra_player=isinstance(main_refs,list) and index not in main_refs
            if extra_player and sets is None:sets=[]
            if not isinstance(sets,list) or any(type(i) is not int or not 0<=i<count or objects[i]['__type']!='TAGame.LoadoutSet_TA' for i in sets) or (
                    equipped not in sets and not (extra_player and equipped in (None,-1))):
                invalid('garage_references','Invalid garage preset reference')
        if obj['__type']=='TAGame.LoadoutSet_TA':
            teams=obj.get('Loadouts')
            if not isinstance(teams,list) or len(teams)!=2 or any(type(i) is not int or not 0<=i<count or objects[i]['__type']!='TAGame.Loadout_TA' for i in teams):
                invalid('team_references','Invalid team loadout reference')
    parsed=dict(file_info=dict(encrypted_size=length,crc_expected=f'0x{expected:08X}',crc_calculated=f'0x{expected:08X}',crc_match=True),
                header=dict(foosball=f'0x{signature:08X}',magic=f'0x{layout:08X}',version_info=dict(engine_version=engine,licensee_version=licensee,type_version=type_version)),
                object_types=[dict(type=k,file_position=p,object_index=i) for k,p,i in table],properties=properties,objects=objects)
    return dec[:24],data,tuple(table),parsed

def file_error_evidence(error):
    return dict(errno=error.errno, winerror=getattr(error, 'winerror', None))


def check_missing_save_path(source):
    """Inspect the path after a missing-file error without exposing its name."""
    missing_errors = (None, 2, 3)
    missing = source
    # lstat stops at a link rather than treating its unreachable target as an
    # absent folder. A missing drive or share root cannot establish absence.
    for path in (source, *source.parents):
        step = 'lstat'
        try:
            path.lstat()
        except FileNotFoundError as error:
            if getattr(error, 'winerror', None) in missing_errors:
                missing = path
                continue
            return dict(state='path_check_failed', step=step, **file_error_evidence(error))
        except OSError as error:
            return dict(state='path_check_failed', step=step, **file_error_evidence(error))
        if path == source:
            return dict(state='entry_present')
        try:
            step = 'confirm_absence'
            missing.lstat()
        except FileNotFoundError as error:
            if getattr(error, 'winerror', None) not in missing_errors:
                return dict(state='path_check_failed', step=step, **file_error_evidence(error))
            try:
                if stat.S_ISDIR(path.stat().st_mode):
                    return dict(state='file_missing' if missing == source else 'folder_missing')
                return dict(state='ancestor_not_directory')
            except OSError as error:
                return dict(state='path_check_failed', step='stat_ancestor', **file_error_evidence(error))
        except OSError as error:
            return dict(state='path_check_failed', step=step, **file_error_evidence(error))
        return dict(state='entry_returned')
    return dict(state='root_unavailable')


def read_save(path,retries=3):
    path=Path(path);last=None
    for attempt in range(retries):
        step = 'open'
        try:
            with path.open('rb') as stream:
                step = 'stat_before_read'
                before=os.fstat(stream.fileno())
                if before.st_size>MAX_SAVE_BYTES:raise SaveProblem('unsupported_format','resource_limit','Save exceeds supported size limit',filename=path.name)
                step = 'read'
                raw=stream.read(MAX_SAVE_BYTES+1)
                step = 'stat_after_read'
                after=os.fstat(stream.fileno())
                step = 'close'
            step = 'stat_path'
            named=path.stat()
            if identity(before)!=identity(after) or identity(after)!=identity(named) or len(raw)!=before.st_size:
                raise SaveProblem('temporarily_unavailable','snapshot','Save changed during read',filename=path.name,
                                  ioStep='verify_snapshot',attempts=attempt+1,readBytes=len(raw))
            sha=hashlib.sha256(raw).hexdigest()
            cached=_cache.get(sha)
            if cached is None:
                cached=decode(raw)
                if len(raw)<=8*1024*1024:
                    _cache[sha]=cached
                    while len(_cache)>4:_cache.popitem(last=False)
            header,data,table,parsed=cached
            return SaveSnapshot(path,raw,identity(after),sha,header,data,table,copy.deepcopy(parsed))
        except SaveProblem as error:
            error.evidence.setdefault('filename',path.name)
            if error.outcome!='temporarily_unavailable':raise
            last=error
        except OSError as error:
            last=SaveProblem('temporarily_unavailable','snapshot',type(error).__name__,filename=path.name,
                             ioStep=step,attempts=attempt+1,**file_error_evidence(error))
        if attempt+1<retries:time.sleep(.05)
    if last and last.detail == 'FileNotFoundError' and last.evidence.get('winerror') in (None, 2, 3):
        last.evidence['pathCheck'] = check_missing_save_path(path)
    raise last

def parsed_save(path):
    snapshot=read_save(path);result=copy.deepcopy(snapshot.parsed)
    result['file_info']['source_file']=snapshot.path.name
    return result

def probe_save(path):
    try:return dict(outcome='supported',snapshot=read_save(path))
    except SaveProblem as error:return dict(outcome=error.outcome,error=error)
