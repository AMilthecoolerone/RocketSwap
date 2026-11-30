"""Independent verified appearance caches and migration from the live-tested v4 helper."""
import json
from pathlib import Path
import shutil
from prepared_cache import PreparedCache, digest

# Only the static-car implementation confirmed working in Freeplay is eligible.
# Neither of the failed mesh/VM implementations is accepted for migration.
LEGACY_STATIC_HELPER = '0f06d3000a6a579311f6863930f6768e776b2d052702bc6cf816a865bc3a32d1'
CAMBER_IMPLEMENTATION = 'wheel-camber-local-v4-copy-stable'  # no global-angle/name-marker migration


class LegacyAppearance:
    def __init__(self, root, inputs, names):
        cache=PreparedCache(root, inputs, implementation_id=LEGACY_STATIC_HELPER)
        self.path=cache.path;self.files={}
        try:
            manifest=json.loads((self.path/'manifest.json').read_text('utf-8'))
            if manifest['key']==cache.key and set(manifest['files'])==set(names):
                self.files=manifest['files']
        except (OSError,ValueError,KeyError,TypeError):pass

    def load(self, work, names):
        try:
            if any(Path(name).name!=name or name not in self.files for name in names):return False
            if any(digest(self.path/name)!=self.files[name] for name in names):return False
            for name in names:
                shutil.copyfile(self.path/name,Path(work)/name)
                if digest(Path(work)/name)!=self.files[name]:return False
            return True
        except (OSError,ValueError,KeyError,TypeError):return False


def body_cache(state, name, source_hash, keys_hash, degrees):
    return PreparedCache(Path(state)/'camber-cache',dict(file=name,source=source_hash,
        keys=keys_hash,degrees=degrees),implementation_id=CAMBER_IMPLEMENTATION)


def prepare_body_job(job):
    # A top-level function keeps Windows frozen multiprocessing safe.
    from wheel_camber import build_body
    state,cooked,work,keys,name,source_hash,keys_hash,degrees=job
    record=build_body(Path(cooked)/name,Path(work)/name,keys,degrees,work)
    body_cache(state,name,source_hash,keys_hash,degrees).save(work,[name])
    return name,record
