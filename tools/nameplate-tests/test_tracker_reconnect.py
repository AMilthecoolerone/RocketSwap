"""Bounded offline/idle/disconnect/reconnect regression using a fake exporter."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='rs-transport-') as temp:
    env = dict(os.environ, LOCALAPPDATA=temp)
    (Path(temp)/'RocketSwapRS').mkdir()
    server = socket.socket()
    server.bind(('127.0.0.1',49123))  # Fail rather than interfere with a running game.
    process = subprocess.Popen([str(root/'build/menu_avatar_live.exe'),'transport'],env=env)
    state = Path(temp)/'RocketSwapRS/tracker.tsv'
    def wait_for(predicate):
        until = time.monotonic()+4
        while time.monotonic()<until:
            try:
                rows = [s.split('\t') for s in state.read_text().splitlines()]
                if predicate(rows): return
            except (OSError, IndexError): pass
            time.sleep(.05)
        raise AssertionError('Tracker state did not converge')
    try:
        time.sleep(.4) # First connection fails: no listening socket yet.
        server.listen(); server.settimeout(4)
        client,_=server.accept()
        wait_for(lambda rows:any(r[0]=='S' and r[-1]=='1' for r in rows))
        client.sendall(b'{"Event":"MatchCreated","Data":{}}')
        wait_for(lambda rows:any(r[0]=='L' and r[1]=='1' for r in rows))
        time.sleep(.3) # Quiet exporter must remain connected.
        client.close()
        wait_for(lambda rows:any(r[0]=='S' and r[-1]=='0' for r in rows))
        client,_=server.accept()
        wait_for(lambda rows:any(r[0]=='S' and r[-1]=='1' for r in rows))
        client.sendall(b'{"Event":"MatchDestroyed","Data":{}}')
        wait_for(lambda rows:any(r[0]=='L' and r[1]=='0' for r in rows))
        client.close()
        print('Offline, idle, match event, disconnect and reconnect checks passed')
    finally:
        server.close()
        process.terminate(); process.wait(timeout=5)
