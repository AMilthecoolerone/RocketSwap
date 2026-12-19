"""Verified palette sessions with exact, hash-checked stock restoration."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import ctypes
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import tempfile
import uuid

import rocketswap_car_colors_patcher as patcher

# Exact unmodified TAGame revisions already supported by the appearance helper.
# If another recovery owner put one back, never reinstall the lower patched
# layer captured in our backup. Unknown revisions remain a hard conflict.
STOCK_HASHES = frozenset((
    'ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972',
    '6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9',
    '599bbd96ae751d7700484c287a94906b090ecd4c1e4c77493e5c9628cce34215',
    'b233261704826de92b5b58332152e3ec986da1febbac712629681a9a7adea0a1',
    'a2ddd009f8d6266ae39199375f8646466714d8bb9127187d90e306b52ec04eea',
))


@contextmanager
def session_lock():
    if os.name != 'nt':
        yield
        return
    from ctypes import wintypes as w
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateMutexW.argtypes = [ctypes.c_void_p, w.BOOL, w.LPCWSTR]
    kernel.CreateMutexW.restype = w.HANDLE
    kernel.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
    kernel.ReleaseMutex.argtypes = [w.HANDLE]
    kernel.CloseHandle.argtypes = [w.HANDLE]
    handle = kernel.CreateMutexW(None, False, r'Local\RocketSwapRS.Rank.Owner')
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    acquired = False
    try:
        acquired = kernel.WaitForSingleObject(handle, 120000) in (0, 128)
        if not acquired:
            raise OSError('Other game changes are still restoring; retry shortly')
        yield
    finally:
        if acquired:
            kernel.ReleaseMutex(handle)
        kernel.CloseHandle(handle)


def game_running():
    if os.name != "nt":
        return False
    from ctypes import wintypes
    class Entry(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD),
                    ("pid", wintypes.DWORD), ("heap", ctypes.c_size_t),
                    ("module", wintypes.DWORD), ("threads", wintypes.DWORD),
                    ("parent", wintypes.DWORD), ("priority", wintypes.LONG),
                    ("flags", wintypes.DWORD), ("exe", wintypes.WCHAR * 260)]
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
    kernel.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.CreateToolhelp32Snapshot(2, 0)
    if handle == ctypes.c_void_p(-1).value:
        raise RuntimeError("Could not check whether Rocket League is running")
    try:
        entry = Entry()
        entry.size = ctypes.sizeof(entry)
        found = kernel.Process32FirstW(handle, ctypes.byref(entry))
        while found:
            if entry.exe.lower() == "rocketleague.exe":
                return True
            found = kernel.Process32NextW(handle, ctypes.byref(entry))
        return False
    finally:
        kernel.CloseHandle(handle)


def recovery_paths(source, state_dir):
    install = hashlib.sha256(str(source.resolve()).lower().encode()).hexdigest()[:16]
    folder = state_dir / install
    return folder, folder / "session.json", folder / "original.upk"


def read_palette_settings(path):
    if path.stat().st_size > 131072:
        raise ValueError("The saved car-color palette is too large")
    text = path.read_text(encoding="utf-8")
    if text.lstrip().startswith('{'):
        saved = json.loads(text)
        if type(saved.get('version')) is not int or saved['version'] != 2:
            raise ValueError("Unsupported saved car-color palette version")
        result, overrides = [], []
        for name, width in (('primary', 10), ('secondary', 15)):
            rows = saved.get(name + 'Rows')
            edits = saved.get(name + 'Overrides')
            if not isinstance(rows, list) or len(rows) > 32 or not isinstance(edits, dict) or len(edits) > width * 7:
                raise ValueError("Invalid saved car-color palette layout")
            values = []
            for row in rows:
                if not isinstance(row, list) or len(row) != width or any(not isinstance(c, str) or not re.fullmatch(r'#?[0-9a-fA-F]{6}', c) for c in row):
                    raise ValueError(f"Every {name} row needs {width} colors")
                values.extend(patcher.parse_colors(','.join(row), width))
            converted = {}
            for index, color in edits.items():
                if not re.fullmatch(r'0|[1-9][0-9]*', index) or int(index) >= width * 7 or not isinstance(color, str) or not re.fullmatch(r'#?[0-9a-fA-F]{6}', color):
                    raise ValueError("Invalid saved car-color box")
                converted[int(index)] = patcher.parse_color(color)
            result.append(values)
            overrides.append(converted)
        if len(result[0]) // 10 != len(result[1]) // 15:
            raise ValueError("Primary and secondary need the same number of custom rows")
        return result[0], result[1], overrides
    rows = path.read_text(encoding="utf-8").splitlines()
    if not rows or len(rows) > 32:
        raise ValueError("Save between 1 and 32 complete car-color rows")
    accent, primary = [], []
    for row in rows:
        colors = patcher.parse_colors(row, 15)
        if len(colors) != 15:
            raise ValueError("Each saved car-color row must contain 15 colors")
        accent.extend(colors)
        primary.extend(colors[int(i * 14 / 9 + 0.5)] for i in range(10))
    return primary, accent, [{}, {}]


def read_palette(path):
    primary, accent, _ = read_palette_settings(path)
    return primary, accent


@session_lock()
def restore(source, state_dir):
    folder, manifest, backup = recovery_paths(source, state_dir)
    if not manifest.exists():
        return
    state = json.loads(manifest.read_text(encoding="utf-8"))
    if state.get("source") != str(source.resolve()):
        raise ValueError("Car-color recovery belongs to another game installation")
    current = patcher.sha256(source)
    if current != state["original"]:
        if current != state["applied"]:
            if current in STOCK_HASHES:
                if not backup.is_file() or patcher.sha256(backup) != state['original']:
                    raise ValueError('The car-color recovery backup failed verification; verify Rocket League')
                if game_running() or patcher.sha256(source) != current:
                    raise ValueError('Rocket League or its package changed during restoration')
                # Archive all evidence before permitting a new session. The
                # verified stock file is already restored and is left untouched.
                folder.rename(folder.with_name(folder.name + '.restored-' + uuid.uuid4().hex))
                return
            raise ValueError("The game package changed outside the color session; the saved backup was retained. "
                             f"Current SHA256: {current}; original SHA256: {state['original']}; applied SHA256: {state['applied']}")
        if not backup.is_file() or patcher.sha256(backup) != state["original"]:
            raise ValueError("The car-color recovery backup failed verification; verify Rocket League")
        stage = source.with_name(source.name + ".rocketswap-colors-restore")
        try:
            shutil.copyfile(backup, stage)
            if patcher.sha256(stage) != state["original"]:
                raise ValueError("The staged car-color restore failed verification")
            if game_running() or patcher.sha256(source) != current:
                raise ValueError("Rocket League or its package changed during restoration")
            os.replace(stage, source)
        finally:
            stage.unlink(missing_ok=True)
    # Only discard recovery after the original bytes are installed.
    manifest.unlink()
    backup.unlink(missing_ok=True)
    try:
        folder.rmdir()
    except OSError:
        pass


@session_lock()
def install(source, palette_file, state_dir, keys_dir):
    primary, accent, overrides = read_palette_settings(palette_file)
    restore(source, state_dir)
    folder, manifest, backup = recovery_paths(source, state_dir)
    folder.mkdir(parents=True, exist_ok=True)
    stage = source.with_name(source.name + ".rocketswap-colors-stage")
    try:
        before = patcher.sha256(source)
        shutil.copyfile(source, backup)
        if patcher.sha256(backup) != before:
            raise ValueError("The original package changed while being backed up")
        # Build exclusively from the captured original, then compare the live
        # package again before replacing it.
        patcher.apply_palette(backup, stage, primary, accent, keys_dir, stock_overrides=overrides)
        if game_running() or patcher.sha256(source) != before:
            raise ValueError("Rocket League or its package changed during color preparation")
        state = {"source": str(source.resolve()), "original": before,
                 "applied": patcher.sha256(stage)}
        temporary = manifest.with_suffix(".tmp")
        temporary.write_text(json.dumps(state), encoding="utf-8")
        os.replace(temporary, manifest)
        os.replace(stage, source)
    except Exception:
        # If committed, restore using the journal. Otherwise the live original
        # has never been replaced. Preserve evidence on any restore failure.
        if manifest.exists():
            restore(source, state_dir)
        else:
            backup.unlink(missing_ok=True)
        raise
    finally:
        stage.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser()
    actions = parser.add_mutually_exclusive_group(required=True)
    actions.add_argument("--session-apply", action="store_true")
    actions.add_argument("--session-restore", action="store_true")
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--palette-file", type=Path)
    parser.add_argument("--state-dir", type=Path, required=True)
    parser.add_argument("--keys-dir", type=Path)
    args = parser.parse_args()
    try:
        if game_running():
            raise ValueError("Close Rocket League before preparing car colors")
        if args.session_apply:
            if args.palette_file is None or args.keys_dir is None:
                raise ValueError("The palette and package keys are required")
            install(args.input, args.palette_file, args.state_dir, args.keys_dir)
        else:
            restore(args.input, args.state_dir)
        print(json.dumps({"success": True}))
        return 0
    except Exception as error:
        print(json.dumps({"success": False, "error": str(error)}))
        return 1
