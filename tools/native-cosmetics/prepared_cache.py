"""Content-verified preparation cache; recovery always uses original backups.

An entry is published only after the normal builder has verified its output.
Missing, truncated or corrupt entries are a cache miss, never an installation.
"""
import hashlib
import json
from pathlib import Path
import shutil
import sys
import uuid


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


def implementation():
    # Frozen Python modules live inside this executable. Include external ABCs
    # explicitly at the call site. Source builds include every local patcher.
    if getattr(sys, 'frozen', False):
        return digest(sys.executable)
    root = Path(__file__).resolve().parent
    value = hashlib.sha256()
    paths = list(root.glob('*.py'))
    for folder in ('CarColorsRuntime', 'live-preset-ui', 'menu-ticker-runtime'):
        paths.extend((root.parent / folder).glob('*.py'))
    for path in sorted(paths):
        value.update(path.name.encode()); value.update(bytes.fromhex(digest(path)))
    return value.hexdigest()


class PreparedCache:
    def __init__(self, root, inputs, *, implementation_id=None):
        # An explicit identity is for versioned, output-stable patchers only.
        # Their callers must bump it whenever their output algorithm changes.
        identity = dict(schema=1, implementation=implementation() if implementation_id is None else implementation_id, inputs=inputs)
        self.key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()
        self.path = Path(root) / self.key

    def load(self, output, names):
        """Copy a fully verified entry into the existing private staging area."""
        try:
            manifest = json.loads((self.path / 'manifest.json').read_text(encoding='utf-8'))
            files = manifest['files']
            if manifest['key'] != self.key or set(files) != set(names):
                return False
            if any(Path(name).name != name for name in names):
                return False
            for name in names:
                if digest(self.path / name) != files[name]:
                    return False
            for name in names:
                target = Path(output) / name
                shutil.copyfile(self.path / name, target)
                if digest(target) != files[name]:
                    return False
            return True
        except (OSError, ValueError, KeyError, TypeError):
            return False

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
