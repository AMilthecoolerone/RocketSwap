"""Shared, durable inventory transactions for the save bridge and native relay."""
import contextlib
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import uuid


@contextlib.contextmanager
def locked(path: Path):
    identity = ''.join(chr(ord(c)-32) if 'a' <= c <= 'z' else c for c in os.path.abspath(path).replace('/', '\\'))
    name = 'Local\\RocketSwapInventory-' + hashlib.sha256(identity.encode()).hexdigest().upper()
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_wchar_p]
    kernel.CreateMutexW.restype = ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel.CreateMutexW(None, False, name)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    acquired = False
    try:
        acquired = kernel.WaitForSingleObject(handle, 30000) in (0, 128)
        if not acquired:
            raise OSError('Local inventory is busy. Please retry.')
        yield
    finally:
        if acquired:
            kernel.ReleaseMutex(handle)
        kernel.CloseHandle(handle)


def _read(path: Path):
    invalid = None
    for candidate in (path, Path(str(path) + '.bak')):
        if not candidate.is_file():
            continue
        try:
            value = json.loads(candidate.read_text(encoding='utf-8-sig'))
            if not isinstance(value, list):
                raise ValueError('Inventory must contain a list.')
            return value
        except (OSError, ValueError) as error:
            invalid = error
    if invalid:
        raise OSError('Local inventory could not be read. Its files were preserved for recovery.') from invalid
    return []


def update(path: Path, edit=None):
    with locked(path):
        value = _read(path)
        if edit is None:
            backup = Path(str(path) + '.bak')
            if path.is_file() and not backup.is_file():
                shutil.copyfile(path, backup)
            return value
        value = edit(value)
        if not isinstance(value, list):
            raise ValueError('Inventory update must return a list.')
        path.parent.mkdir(parents=True, exist_ok=True)
        stage = Path(str(path) + '.write-' + uuid.uuid4().hex)
        backup = Path(str(path) + '.bak')
        backup_stage = Path(str(stage) + '.bak')
        try:
            with stage.open('w', encoding='utf-8') as out:
                json.dump(value, out, separators=(',', ':'))
                out.flush()
                os.fsync(out.fileno())
            stage.replace(path)
            shutil.copyfile(path, backup_stage)
            backup_stage.replace(backup)
        finally:
            stage.unlink(missing_ok=True)
            backup_stage.unlink(missing_ok=True)
        return value
