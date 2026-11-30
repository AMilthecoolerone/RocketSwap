"""Smoke the packaged parent-exit watcher without touching real saves or caches."""
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
import session_recovery


def main(helper):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateEventW.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_bool, ctypes.c_wchar_p]
    kernel.CreateEventW.restype = ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_bool, ctypes.c_uint32]
    kernel.OpenProcess.restype = ctypes.c_void_p
    kernel.QueryFullProcessImageNameW.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_uint32)]
    kernel.TerminateProcess.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    with tempfile.TemporaryDirectory() as directory:
        scratch = Path(directory)
        installed = scratch / 'install' / 'RocketSwap.SaveDataBridge.exe'
        installed.parent.mkdir()
        shutil.copyfile(helper, installed)
        name = 'Local\\RocketSwapRS.SaveSessionReady.Frozen.' + uuid.uuid4().hex
        ready = kernel.CreateEventW(None, True, False, name)
        parent = subprocess.Popen([sys.executable, '-c', 'import time;time.sleep(300)'], creationflags=subprocess.CREATE_NO_WINDOW)
        wrapper = subprocess.Popen([str(installed), '--watch-session', str(parent.pid), '--ready-event', name,
                                    '--documents-root', str(scratch / 'Documents')],
            env=dict(os.environ, LOCALAPPDATA=directory), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            creationflags=subprocess.CREATE_NO_WINDOW)
        child = None
        cached_image = None
        try:
            if kernel.WaitForSingleObject(ready, 15000) != 0: raise RuntimeError('Frozen watcher did not signal readiness.')
            owner = json.loads((Path(directory) / 'RocketSwapRS/session-owner.json').read_text())
            child = kernel.OpenProcess(0x101001, False, owner['watcher'])
            if not child: raise RuntimeError('Frozen watcher process is missing.')
            _, errors = wrapper.communicate(timeout=15)
            if wrapper.returncode != 0: raise RuntimeError(errors.decode())
            if kernel.WaitForSingleObject(child, 0) != 258: raise RuntimeError('Watcher exited with its launcher.')
            buffer = ctypes.create_unicode_buffer(32768)
            length = ctypes.c_uint32(len(buffer))
            assert kernel.QueryFullProcessImageNameW(child, 0, buffer, ctypes.byref(length))
            image = Path(buffer.value)
            assert image.is_relative_to(scratch / 'RocketSwapRS' / 'WatchdogRuntime'), image
            cached_image = image
            staged = installed.with_suffix('.replacement')
            staged.write_bytes(b'replacement fixture')
            os.replace(staged, installed)
            assert installed.read_bytes() == b'replacement fixture'
            assert kernel.WaitForSingleObject(child, 0) == 258
            if not session_recovery.game_running():
                parent.terminate()
                parent.wait()
                assert kernel.WaitForSingleObject(child, 10000) == 0, 'Watcher did not finish recovery after parent exit'
                assert not (scratch / 'RocketSwapRS' / 'session-owner.json').exists()
            print('PASS: installed helper can be replaced while the independent frozen watchdog remains alive and retains recovery ownership.')
        finally:
            # End the owned test watcher before its dummy parent exits. Its
            # temporary data folder contains no real inventory or branding.
            if child:
                kernel.TerminateProcess(child, 0); kernel.WaitForSingleObject(child, 3000); kernel.CloseHandle(child)
            if parent.poll() is None: parent.kill(); parent.wait()
            if wrapper.poll() is None: wrapper.kill(); wrapper.wait()
            kernel.CloseHandle(ready)
            # PyInstaller's outer process still maps the image for a moment
            # after the inner watcher has released its recovery ownership.
            if cached_image is not None:
                for attempt in range(40):
                    try:
                        cached_image.unlink(missing_ok=True)
                        break
                    except PermissionError:
                        if attempt == 39:
                            raise
                        time.sleep(.05)


if __name__ == '__main__': main(sys.argv[1])
