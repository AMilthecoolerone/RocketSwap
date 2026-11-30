"""Install a reversible UI connection probe and accept only game-owned requests.

No equip command exists in this server or the probe. The original game package
is backed up and restored after the diagnostic game session closes.
"""
import argparse
import ctypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import sys
import threading
import time
from urllib.parse import parse_qs, urlparse

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/SaveDataBridge'))
import session_recovery as recovery

PORT=49371
TOKEN='RSUI-20261012-readonly'


def game_client_pid(client_port):
    """Resolve the loopback TCP peer's real PID; never trust a request PID."""
    api=ctypes.WinDLL('iphlpapi').GetExtendedTcpTable
    api.argtypes=[ctypes.c_void_p,ctypes.POINTER(ctypes.c_uint32),ctypes.c_bool,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_uint32]
    size=ctypes.c_uint32(0)
    if api(None,ctypes.byref(size),False,2,5,0)!=122:return None
    data=ctypes.create_string_buffer(size.value)
    if api(data,ctypes.byref(size),False,2,5,0)!=0:return None
    count=struct.unpack_from('<I',data.raw,0)[0]
    for i in range(count):
        state,local_addr,local_port,remote_addr,remote_port,pid=struct.unpack_from('<IIIIII',data.raw,4+i*24)
        if socket.ntohs(local_port&65535)==client_port and socket.ntohs(remote_port&65535)==PORT:
            kernel=ctypes.WinDLL('kernel32',use_last_error=True)
            kernel.OpenProcess.argtypes=[ctypes.c_uint32,ctypes.c_bool,ctypes.c_uint32];kernel.OpenProcess.restype=ctypes.c_void_p
            kernel.QueryFullProcessImageNameW.argtypes=[ctypes.c_void_p,ctypes.c_uint32,ctypes.c_wchar_p,ctypes.POINTER(ctypes.c_uint32)]
            kernel.CloseHandle.argtypes=[ctypes.c_void_p]
            handle=kernel.OpenProcess(0x1000,False,pid)
            if not handle:return None
            try:
                capacity=ctypes.c_uint32(32768);buffer=ctypes.create_unicode_buffer(capacity.value)
                if kernel.QueryFullProcessImageNameW(handle,0,buffer,ctypes.byref(capacity)) and Path(buffer.value).name.lower()=='rocketleague.exe':return pid
            finally:kernel.CloseHandle(handle)
    return None


def save_json(path,value):
    staged=path.with_suffix('.stage');staged.write_text(json.dumps(value,indent=2),encoding='utf-8');os.replace(staged,path)


# SHA-256 of the unmodified GFxShell_SF.upk the probe was built against.
EXPECTED_ORIGINAL='10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c'


def install(live,probe,folder,read_only=True):
    recovery.require_closed()
    if live.name.lower()!='gfxshell_sf.upk' or live.parent.name.lower()!='cookedpcconsole':raise ValueError('Expected the installed GFxShell_SF.upk game package.')
    folder.mkdir(parents=True,exist_ok=True);backup=folder/'GFxShell.original.upk';manifest=folder/'probe-recovery.json'
    if manifest.exists():raise ValueError('An earlier UI probe needs restoring first.')
    original=recovery.digest(live);applied=recovery.digest(probe)
    if original!=EXPECTED_ORIGINAL:raise ValueError('The game UI package changed. Rebuild the probe from its current revision.')
    if live.stat().st_size!=probe.stat().st_size:raise ValueError('The probe changed the package allocation.')
    shutil.copy2(live,backup)
    if recovery.digest(backup)!=original:raise ValueError('Original package backup verification failed.')
    value={'live':str(live.resolve()),'backup':str(backup.resolve()),'original':original,'applied':applied,'restored':False,'readOnly':read_only}
    save_json(manifest,value)
    staged=live.with_name(live.name+'.rocketswap-ui-probe-stage')
    try:
        shutil.copy2(probe,staged)
        recovery.require_closed()
        if recovery.digest(live)!=original or recovery.digest(staged)!=applied:raise ValueError('The game package changed while preparing the probe.')
        os.replace(staged,live)
        if recovery.digest(live)!=applied:raise ValueError('Probe installation verification failed.')
    finally:staged.unlink(missing_ok=True)
    return manifest


def restore(manifest):
    recovery.require_closed();value=json.loads(manifest.read_text());live=Path(value['live']);backup=Path(value['backup'])
    if live.name.lower()!='gfxshell_sf.upk':raise ValueError('Unexpected recovery target.')
    current=recovery.digest(live)
    if current==value['original']:value['restored']=True;save_json(manifest,value);return
    if current!=value['applied'] or recovery.digest(backup)!=value['original']:raise ValueError('The UI package changed outside the probe; recovery backup retained.')
    staged=live.with_name(live.name+'.rocketswap-ui-probe-restore')
    try:
        shutil.copy2(backup,staged);recovery.require_closed()
        if recovery.digest(live)!=current or recovery.digest(staged)!=value['original']:raise ValueError('The package changed during restoration.')
        os.replace(staged,live)
        if recovery.digest(live)!=value['original']:raise ValueError('UI restoration verification failed.')
    finally:staged.unlink(missing_ok=True)
    value['restored']=True;save_json(manifest,value)


def serve(manifest,seconds):
    folder=manifest.parent;status={'readOnly':json.loads(manifest.read_text()).get('readOnly',True),'gameOwnedRequest':False,'hooks':False,'garage':False,'connected':False,'requests':0}
    lock=threading.Lock()
    class Handler(BaseHTTPRequestHandler):
        def log_message(self,*args):pass
        def do_GET(self):
            parsed=urlparse(self.path)
            if parsed.path=='/crossdomain.xml':
                body=b'<cross-domain-policy><allow-access-from domain="*" to-ports="49371"/></cross-domain-policy>';code=200
            elif parsed.path=='/probe' and len(self.path)<1024:
                query=parse_qs(parsed.query)
                if query.get('token')!=[TOKEN] or query.get('protocol')!=['1']:
                    body=b'not-accepted';code=403
                else:
                    pid=game_client_pid(self.client_address[1])
                    if pid is None:body=b'not-game-owned';code=403
                    else:
                        with lock:
                            status.update(gameOwnedRequest=True,hooks=query.get('hooks')==['1'],garage=query.get('garage')==['1'],gamePid=pid)
                            status['requests']+=1;status['connected']=status['hooks'] and status['garage'];save_json(folder/'probe-status.json',status)
                        body=b'probe-confirmed' if status['connected'] else b'probe-waiting';code=200
                        if status['connected']:print('Game-owned UI connection confirmed; native hooks and garage definitions are available.',flush=True)
            else:body=b'not-found';code=404
            self.send_response(code);self.send_header('Content-Type','text/plain');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body)
    server=ThreadingHTTPServer(('127.0.0.1',PORT),Handler);server.timeout=.25;server.daemon_threads=True
    label='Read-only UI probe' if status['readOnly'] else 'Native UI control check'
    print(label+' ready. Original game package backup verified. Launch normally and leave the main menu open.',flush=True)
    started=False;deadline=time.monotonic()+seconds;last_check=0;last_running=None
    try:
        while time.monotonic()<deadline:
            server.handle_request()
            if time.monotonic()-last_check>=2:
                last_check=time.monotonic();running=recovery.game_running();started=started or running
                if running:last_running=last_check
                # Epic can replace its startup process with the real game.
                # Only a sustained absence is an exit, never that short gap.
                if started and not running and last_check-last_running>=10:break
    finally:
        server.server_close()
        if not recovery.game_running():
            restore(manifest);print('Original game UI package restored and hash verified.',flush=True)
        else:print('Game still running; verified original backup retained. Restore after closing with --restore.',flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--game-package',type=Path);parser.add_argument('--probe',type=Path);parser.add_argument('--folder',type=Path,required=True);parser.add_argument('--restore',action='store_true');parser.add_argument('--seconds',type=int,default=900);parser.add_argument('--ui-action-check',action='store_true')
    args=parser.parse_args()
    if args.restore:restore(args.folder/'probe-recovery.json');print('Original UI restored and hash verified.')
    else:
        if not args.game_package or not args.probe:parser.error('Provide --game-package and --probe.')
        manifest=install(args.game_package,args.probe,args.folder,read_only=not args.ui_action_check)
        try:serve(manifest,args.seconds)
        except BaseException:
            if not recovery.game_running():restore(manifest)
            raise
