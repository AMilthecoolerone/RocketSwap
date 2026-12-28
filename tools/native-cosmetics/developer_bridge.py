"""Read-only game-owned loopback UI bridge. No credentials or Discord IDs served."""
import ctypes
import json
import os
from pathlib import Path
import re
import socket
import struct
import threading
import time
import uuid
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from urllib.parse import urlparse,parse_qs

# Below 49152 on purpose: Windows (Hyper-V, WSL, Docker, WinNAT) reserves
# random blocks of the dynamic range 49152-65535, often after each reboot, and
# a reserved port refuses the bind with WinError 10013. 49372 hit this.
PORT=48372


def write_failure(root,error,port=PORT):
    """Record why the listener could not start so the app can explain it."""
    root.mkdir(parents=True,exist_ok=True)
    status=dict(listenerReady=False,transportProtocol=2,port=port,observedAtMs=int(time.time()*1000),
        winerror=getattr(error,'winerror',None) or 0,errno=getattr(error,'errno',None) or 0,
        error=type(error).__name__)
    stage=root/('status.'+uuid.uuid4().hex+'.stage');stage.write_text(json.dumps(status),encoding='utf-8')
    os.replace(stage,root/'bridge-status.json')

def normalize(value):
    if not isinstance(value,str) or len(value)>96:return ''
    match=re.fullmatch(r'(?:Epic\|)?([a-f0-9]{32})(?:[/|]0)?',value,re.I)
    if match:return 'Epic|'+match[1].lower()
    match=re.fullmatch(r'Steam\|(7656119[0-9]{10})(?:[/|]0)?',value,re.I)
    return 'Steam|'+match[1] if match else ''

def game_peer(client_port):
    api=ctypes.WinDLL('iphlpapi').GetExtendedTcpTable
    api.argtypes=[ctypes.c_void_p,ctypes.POINTER(ctypes.c_uint32),ctypes.c_bool,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_uint32]
    size=ctypes.c_uint32()
    if api(None,ctypes.byref(size),False,2,5,0)!=122:return 0
    data=ctypes.create_string_buffer(size.value)
    if api(data,ctypes.byref(size),False,2,5,0):return 0
    for i in range(struct.unpack_from('<I',data.raw)[0]):
        state,addr,port,remote,remoteport,pid=struct.unpack_from('<IIIIII',data.raw,4+i*24)
        if state!=5 or addr!=0x0100007f or remote!=0x0100007f or socket.ntohs(port&65535)!=client_port or socket.ntohs(remoteport&65535)!=PORT:continue
        kernel=ctypes.WinDLL('kernel32',use_last_error=True)
        kernel.OpenProcess.argtypes=[ctypes.c_uint32,ctypes.c_bool,ctypes.c_uint32];kernel.OpenProcess.restype=ctypes.c_void_p
        kernel.QueryFullProcessImageNameW.argtypes=[ctypes.c_void_p,ctypes.c_uint32,ctypes.c_wchar_p,ctypes.POINTER(ctypes.c_uint32)]
        kernel.CloseHandle.argtypes=[ctypes.c_void_p]
        handle=kernel.OpenProcess(0x1000,False,pid)
        if not handle:return 0
        try:
            count=ctypes.c_uint32(32768);buffer=ctypes.create_unicode_buffer(count.value)
            if kernel.QueryFullProcessImageNameW(handle,0,buffer,ctypes.byref(count)) and Path(buffer.value).name.lower()=='rocketleague.exe':return pid
        finally:kernel.CloseHandle(handle)
    return 0

TITLE_KEYS={
    'developer','admin','community_manager','core_contributor','qa','senior_support','tier2_support','tier1_support',
    'vip_supporter','elite_supporter','supporter',
    'holiday26_holiday_hero','holiday26_head_toymaker','holiday26_santas_helper',
    'holiday26_rudolph','holiday26_blitzen','holiday26_comet','holiday26_cupid',
    'holiday26_donner','holiday26_vixen','holiday26_prancer','holiday26_dancer',
    'holiday26_dasher',
}

# The game reads this list again every few seconds, so it stays this short no
# matter how many players show a title. The players in the match come first.
GAME_LIST_PLAYERS=256
# Protocol 4: RocketSwap reads the list every 3 minutes and uses it for 8, and a
# title is listed for 10, so one missed read changes nothing. The game takes 90 seconds at most.
TITLE_LIST_MS=480000
TITLE_LEASE_MS=600000
GAME_LEASE_SECONDS=90

def title_text_lines(entries,fetched,now,players=()):
    """Protocol 4 lines, with each title's own text. A bad entry leaves out only that player."""
    if players and len(entries)>GAME_LIST_PLAYERS:
        entries=sorted(entries,key=lambda entry:not isinstance(entry,dict) or str(entry.get('primaryId')) not in players)
    result=[];seen=set()
    for entry in entries:
        if len(result)>=GAME_LIST_PLAYERS:break
        try:
            primary=normalize(entry['primaryId']);expires=entry['expiresAtMs'];title=entry['title']
            colors=(entry['color'],entry['glowColor'])
            ttl=min((expires-now)/1000,(fetched+TITLE_LIST_MS-now)/1000,GAME_LEASE_SECONDS)
            if not primary or primary in seen or expires>fetched+TITLE_LEASE_MS or ttl<=0:continue
            if not all(re.fullmatch(r'#[0-9a-fA-F]{6}',c) for c in colors):continue
            if not re.fullmatch(r'[\x20-\x7e]{1,32}',title) or not title.strip():continue
        except (KeyError,TypeError):continue
        seen.add(primary)
        result.append('\t'.join((str(round(ttl,3)),primary,colors[0][1:],colors[1][1:],title)))
    return result

def roster(root,now=None,players=()):
    now=time.time()*1000 if now is None else now
    # Continue serving the old format for old native-service files.
    header='RSDEV1'
    try:
        path=root/'roster.json'
        if path.stat().st_size>2097152:return header+'\n'
        document=json.loads(path.read_text('utf-8'));fetched=document['fetchedAtMs']
        protocol=document['protocol'];header={2:'RSDEV2',4:'RSDEV3'}.get(protocol,'RSDEV1')
        if protocol not in (1,2,4) or fetched>now+1000 or now-fetched>(TITLE_LIST_MS if protocol==4 else 45000):return header+'\n'
        entries=document['roster']
        if protocol==4:return '\n'.join([header,*title_text_lines(entries if isinstance(entries,list) else [],fetched,now,players)])+'\n'
        if not isinstance(entries,list) or len(entries)>(256 if protocol==2 else 64):return header+'\n'
        result=[header];seen=set()
        for entry in entries:
            # Added in a newer version: leave out this player, not everyone.
            if protocol==2 and entry['titleKey'] not in TITLE_KEYS:continue
            primary=normalize(entry['primaryId']);expires=entry['expiresAtMs']
            ttl=min((expires-now)/1000,(fetched+45000-now)/1000)
            if not primary or primary in seen or expires>fetched+90000:return header+'\n'
            seen.add(primary)
            if protocol==2:
                key=entry['titleKey'];color=entry['color'];glow=entry['glowColor']
                if not all(isinstance(c,str) and re.fullmatch(r'#[0-9a-fA-F]{6}',c) for c in (color,glow)):return header+'\n'
                suffix='\t'+key+'\t'+color[1:]+'\t'+glow[1:]
            else:suffix=''
            if ttl>0:result.append(str(round(ttl,3))+'\t'+primary+suffix)
    except (OSError,ValueError,KeyError,TypeError,OverflowError):return header+'\n'
    return '\n'.join(result)+'\n'

INVITE_ID_RE=re.compile(r'^(?:Epic\|[a-f0-9]{32}\|0|Steam\|7656119[0-9]{10}\|0|(?:PS4|Xbox|Switch)\|[A-Za-z0-9_-]{1,64}\|0)$')


def invite_wire(data_root,delivered):
    try:
        path=data_root/'Profiles/party-invite-request.json'
        if not path.is_file() or path.stat().st_size>4096:return ''
        doc=json.loads(path.read_text('utf-8'))
        nonce=str(doc.get('nonce','')).strip()
        action=str(doc.get('action','')).strip()
        target=str(doc.get('target','')).strip()
        requested=int(doc.get('requestedAtMs',0))
        now=int(time.time()*1000)
        if not re.fullmatch(r'[0-9]{1,24}',nonce) or nonce in delivered:return ''
        if abs(now-requested)>20000:
            path.unlink(missing_ok=True);return ''
        if action in ('party','friend_id'):
            if not INVITE_ID_RE.fullmatch(target):return ''
        elif action=='friend_name':
            if not (1<=len(target)<=64) or any(ord(ch)<32 or ch in '\t\r\n' for ch in target):return ''
        else:
            return ''
        if len(delivered)>64:delivered.clear()
        delivered.add(nonce)
        path.unlink(missing_ok=True)
        try:
            status=dict(nonce=nonce,action=action,target=target,deliveredAtMs=now)
            stage=data_root/('Profiles/party-invite-status.'+uuid.uuid4().hex+'.stage')
            stage.write_text(json.dumps(status),encoding='utf-8')
            os.replace(stage,data_root/'Profiles/party-invite-status.json')
        except OSError:
            pass
        return nonce+'\t'+action+'\t'+target
    except (OSError,ValueError,TypeError):
        return ''


FREEPLAY_ARENAS = frozenset({
    'Labs_Underpass_P',
    'Labs_Utopia_P',
    'Labs_Cosmic_V4_P',
    'Labs_DoubleGoal_V2_P',
    'Labs_CirclePillars_P',
    'Labs_Octagon_02_P',
    'Labs_Corridor_P',
    'Labs_Basin_P',
    'Labs_Galleon_P',
    'Labs_Galleon_Mast_P',
    'Labs_Holyfield_P',
    'Labs_PillarGlass_P',
    'Labs_PillarHeat_P',
    'Labs_PillarWings_P',
    'Labs_Octagon_B2B_02_P',
    'Labs_4v4_Arena15_Blackout_P',
    'Labs_4v4_Arena15_EuroStadium_Night_P',
    'Labs_4v4_Arena15_Retro_P',
})


def live_name_wire(data_root,delivered):
    try:
        path=data_root/'Profiles/live-name-request.json'
        if not path.is_file() or path.stat().st_size>4096:return ''
        doc=json.loads(path.read_text('utf-8'))
        nonce=str(doc.get('nonce','')).strip()
        name=str(doc.get('name','')).strip()
        requested=int(doc.get('requestedAtMs',0))
        now=int(time.time()*1000)
        if not re.fullmatch(r'[0-9]{1,24}',nonce) or nonce in delivered:return ''
        if abs(now-requested)>20000:
            path.unlink(missing_ok=True);return ''
        if not (1<=len(name)<=64) or any(ord(ch)<32 or ch in '\t\r\n' for ch in name):return ''
        if len(delivered)>64:delivered.clear()
        delivered.add(nonce)
        path.unlink(missing_ok=True)
        return nonce+'\t'+name
    except (OSError,ValueError,TypeError):
        return ''


def workshop_launch_wire(data_root,delivered):
    try:
        path=data_root/'Profiles/workshop-launch-request.json'
        if not path.is_file() or path.stat().st_size>4096:return ''
        doc=json.loads(path.read_text('utf-8'))
        nonce=str(doc.get('nonce','')).strip()
        map_name=str(doc.get('map','')).strip()
        requested=int(doc.get('requestedAtMs',0))
        now=int(time.time()*1000)
        if not re.fullmatch(r'[0-9]{1,24}',nonce) or nonce in delivered:return ''
        if abs(now-requested)>20000:
            path.unlink(missing_ok=True);return ''
        if map_name not in FREEPLAY_ARENAS:return ''
        if len(delivered)>64:delivered.clear()
        delivered.add(nonce)
        path.unlink(missing_ok=True)
        status_path=data_root/'Profiles/workshop-launch-status.json'
        stage=data_root/('Profiles/workshop-status.'+uuid.uuid4().hex+'.stage')
        stage.parent.mkdir(parents=True,exist_ok=True)
        stage.write_text(json.dumps({'nonce':nonce,'map':map_name,'deliveredAtMs':now}),encoding='utf-8')
        os.replace(stage,status_path)
        return nonce+'\t'+map_name
    except (OSError,ValueError,TypeError):
        return ''


class Bridge:
    def __init__(self,root,peer=game_peer,port=PORT):
        self.root=root;self.peer=peer;self.port=port;self.server=None;self.thread=None;self.polls=0
        self.lock=threading.Lock();self.observed=0;self.rejected=0;self.last_request=0;self.last_poll=0;self.identity=False;self.served_count=0;self.delivered_invites=set();self.delivered_names=set();self.delivered_freeplay=set();self.players={}
    def remember_players(self,ids):
        """Notes who the game's scoreboard shows. True when someone is new.

        Several game menus share one request, so a reply must suit all of them:
        a player counts until no menu has asked for 30 seconds."""
        now=time.monotonic();ids=[i for i in map(normalize,ids) if i]
        with self.lock:
            known={i:at for i,at in self.players.items() if now-at<30}
            new=any(i not in known for i in ids)
            for i in ids:known.pop(i,None);known[i]=now
            self.players=dict(list(known.items())[-128:])
        return new
    def write_status(self):
        with self.lock:
            status=dict(listenerReady=True,transportProtocol=2,port=self.server.server_address[1] if self.server else self.port,observedAtMs=int(time.time()*1000),observedRequests=self.observed,
                rejectedPeerRequests=self.rejected,gameOwnedPolls=self.polls,lastRequestAtMs=self.last_request,
                lastPollAtMs=self.last_poll,hasConnectedEpicAccount=self.identity,servedRosterCount=self.served_count)
        stage=self.root/('status.'+uuid.uuid4().hex+'.stage');stage.write_text(json.dumps(status),encoding='utf-8')
        os.replace(stage,self.root/'bridge-status.json')
    def start(self):
        owner=self
        event_api=ctypes.WinDLL('kernel32',use_last_error=True)
        event_api.CreateEventW.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_int,ctypes.c_wchar_p]
        event_api.CreateEventW.restype=ctypes.c_void_p
        event_api.WaitForSingleObject.argtypes=[ctypes.c_void_p,ctypes.c_uint32]
        event_api.CloseHandle.argtypes=[ctypes.c_void_p]
        owner.edit_event=event_api.CreateEventW(None,False,False,r'Local\RocketSwapLobbyAppearanceV4')
        owner.event_api=event_api
        class Handler(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_GET(self):
                route=urlparse(self.path);body=b'';code=403
                # No permissive crossdomain policy. Browsers, arbitrary clients
                # and external addresses are refused. In-game transport still
                # requires verification with this Rocket League revision.
                pid=owner.peer(self.client_address[1])
                with owner.lock:
                    owner.observed+=1;owner.last_request=int(time.time()*1000)
                    if not pid:owner.rejected+=1
                    write_status=owner.observed==1 or (not pid and owner.rejected%10==0)
                if pid and route.path=='/rs-developers-v1' and len(self.path)<512:
                    query=parse_qs(route.query)
                    account=self.headers.get('X-RSDeveloper-Account','')
                    prefix='RocketSwap.DeveloperTitles.v2:send:'
                    if account.startswith(prefix):account=account[len(prefix):]
                    # The players on the game's scoreboard follow the account. They
                    # only sort the list below and never leave this computer.
                    account,_,players=account.partition(';')
                    watching=account.endswith(':watch')
                    if watching:account=account[:-6]
                    new_player=owner.remember_players([account,*players.split(',')])
                    if watching and not new_player and owner.edit_event:
                        event_api.WaitForSingleObject(owner.edit_event,4000)
                    identity=normalize(account or query.get('account',[''])[0])
                    if identity:
                        value=dict(primaryId=identity,gameProcessId=pid,observedAtMs=int(time.time()*1000))
                        owner.root.mkdir(parents=True,exist_ok=True)
                        stage=owner.root/('connected-game.'+uuid.uuid4().hex+'.stage');stage.write_text(json.dumps(value),encoding='utf-8')
                        os.replace(stage,owner.root/'connected-game.json')
                    if account=='RSINSTANT':
                        from instant_suite import wire
                        try:
                            settings=json.loads((owner.root.parent/'Profiles/instant-suite.json').read_text('utf-8'))
                            body=('RSINS1\n'+wire(settings)+'\n'+str(time.time_ns())).encode('ascii')
                        except (OSError,ValueError,TypeError):
                            body=b'RSINS1\n0|0|stay|0|current|0|0|0'
                    else:
                        from live_lobby import wire as lobby_wire
                        arena=lobby_wire(owner.root.parent)
                        from live_appearance import wire as appearance_wire
                        look=appearance_wire(owner.root.parent)
                        from instant_suite import wire as instant_wire
                        try:
                            inst_cfg=json.loads((owner.root.parent/'Profiles/instant-suite.json').read_text('utf-8'))
                            inst=instant_wire(inst_cfg)
                        except (OSError,ValueError,TypeError):
                            inst='0|0|stay|0|current|0|0|0'
                        with owner.lock:
                            inv=invite_wire(owner.root.parent,owner.delivered_invites)
                            lname=live_name_wire(owner.root.parent,owner.delivered_names)
                            lfreeplay=workshop_launch_wire(owner.root.parent,owner.delivered_freeplay)
                        body=((('RSINS1\t'+inst+'\n') if inst else '')+(('RSLOBBY1\t'+arena+'\n') if arena else '')+(('RSLOOK3\t'+look+'\n') if look else '')+(('RSINV1\t'+inv+'\n') if inv else '')+(('RSNAME1\t'+lname+'\n') if lname else '')+(('RSFREEPLAY1\t'+lfreeplay+'\n') if lfreeplay else '')+roster(owner.root,players=owner.players)).encode('utf-8')
                    code=200
                    with owner.lock:
                        owner.polls+=1;owner.last_poll=int(time.time()*1000);owner.identity=bool(identity)
                        owner.served_count=sum(1 for line in body.splitlines() if line[:1].isdigit())
                        write_status=write_status or owner.polls==1 or owner.polls%10==0
                if write_status:
                    try:owner.write_status()
                    except OSError:pass
                self.send_response(code);self.send_header('Content-Type','text/plain');self.send_header('Cache-Control','no-store')
                self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body)
        class Server(ThreadingHTTPServer):
            allow_reuse_address=False
            daemon_threads=True
            def server_bind(self):
                if hasattr(socket,'SO_EXCLUSIVEADDRUSE'):
                    self.socket.setsockopt(socket.SOL_SOCKET,socket.SO_EXCLUSIVEADDRUSE,1)
                super().server_bind()
            def get_request(self):
                client,address=super().get_request();client.settimeout(2);return client,address
        self.server=Server(('127.0.0.1',self.port),Handler)
        self.root.mkdir(parents=True,exist_ok=True)
        try:self.write_status()
        except OSError:pass
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
    def close(self):
        if self.server:self.server.shutdown();self.server.server_close();self.thread.join()
        # In-flight daemon handlers may still be waiting on the event. The
        # helper owns one handle for its lifetime; Windows closes it at exit.
