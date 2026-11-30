"""Content-verified preparation cache; recovery always uses original backups.

An entry is published only after the normal builder has verified its output.
Missing, truncated or corrupt entries are a cache miss, never an installation.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import uuid

_IMPL_HASH: str | None = None


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


def implementation():
    global _IMPL_HASH
    if _IMPL_HASH is not None:
        return _IMPL_HASH
    # Frozen Python modules live inside this executable. Include external ABCs
    # explicitly at the call site. Source builds include every local patcher.
    if getattr(sys, 'frozen', False):
        _IMPL_HASH = digest(sys.executable)
        return _IMPL_HASH
    root = Path(__file__).resolve().parent
    value = hashlib.sha256()
    paths = list(root.glob('*.py'))
    for folder in ('CarColorsRuntime', 'live-preset-ui', 'menu-ticker-runtime'):
        paths.extend((root.parent / folder).glob('*.py'))
    for path in sorted(paths):
        value.update(path.name.encode()); value.update(bytes.fromhex(digest(path)))
    _IMPL_HASH = value.hexdigest()
    return _IMPL_HASH


class PreparedCache:
    def __init__(self, root, inputs, *, implementation_id=None):
        # An explicit identity is for versioned, output-stable patchers only.
        # Their callers must bump it whenever their output algorithm changes.
        identity = dict(schema=1, implementation=implementation() if implementation_id is None else implementation_id, inputs=inputs)
        self.key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()
        self.path = Path(root) / self.key

    def load_hashes(self, output, names):
        """Stage a verified entry into output (hardlink when same volume) and return {name: sha256} or None."""
        try:
            manifest = json.loads((self.path / 'manifest.json').read_text(encoding='utf-8'))
            files = manifest['files']
            if manifest['key'] != self.key or set(files) != set(names):
                return None
            if any(Path(name).name != name for name in names):
                return None
            for name in names:
                if digest(self.path / name) != files[name]:
                    return None
            for name in names:
                src = self.path / name
                target = Path(output) / name
                try:
                    if target.exists():
                        target.unlink()
                    os.link(src, target)
                except OSError:
                    shutil.copyfile(src, target)
                    if digest(target) != files[name]:
                        return None
            return dict(files)
        except (OSError, ValueError, KeyError, TypeError):
            return None

    def load(self, output, names):
        """Copy a fully verified entry into the existing private staging area."""
        return self.load_hashes(output, names) is not None

    def save(self, output, names):
        """Caching is optional; a disk/cache failure must not break launch."""
        try:
            self.path.mkdir(parents=True, exist_ok=True)
            files = {}
            for name in names:
                if Path(name).name != name:
                    return
                source = Path(output) / name
                expected = digest(source)
                stage = self.path / (name + '.' + uuid.uuid4().hex + '.tmp')
                try:
                    shutil.copyfile(source, stage)
                    if digest(stage) != expected:
                        return
                    stage.replace(self.path / name)
                finally:
                    stage.unlink(missing_ok=True)
                files[name] = expected
            manifest = self.path / ('manifest.' + uuid.uuid4().hex + '.tmp')
            try:
                manifest.write_text(json.dumps(dict(key=self.key, files=files)), encoding='utf-8')
                manifest.replace(self.path / 'manifest.json')
            finally:
                manifest.unlink(missing_ok=True)
        except OSError:
            pass
