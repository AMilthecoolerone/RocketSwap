"""Test-only: hide Epic launcher discovery to simulate a Steam-only PC.

Used by test_steam_only_import.py, both in source child processes and as a
PyInstaller runtime hook for a test build of the native helper. Never ship.
"""
import pathlib

_glob, _is_file = pathlib.Path.glob, pathlib.Path.is_file


def _epic(path):
    text = str(path).lower()
    return 'epicgameslauncher' in text or 'epic games' in text


pathlib.Path.glob = lambda self, *a, **k: iter(()) if _epic(self) else _glob(self, *a, **k)
pathlib.Path.is_file = lambda self, *a, **k: False if _epic(self) else _is_file(self, *a, **k)
