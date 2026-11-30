"""The direct diagnostic CLI uses the same transaction guarantees as sessions."""
import os
import shutil
import uuid
from pathlib import Path

import local_product_registry as registry
import session_recovery as recovery
import save_recovery_targets as targets
from nixwrap.save_file._validation import read_save


def apply(source, builder, register):
    root=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS'
    source=Path(source)
    with registry.locked(root/'session-cleanup.lock'):
        recovery.require_closed()
        snapshot=read_save(source);stat=source.stat()
        stage=source.with_name(source.name+'.direct-'+uuid.uuid4().hex)
        backup=source.parent/'RocketSwap Backups'/(source.stem+'-direct-'+uuid.uuid4().hex+'.save')
        try:
            result=builder(stage)
            read_save(stage)
            snapshot.revalidate()
            backup.parent.mkdir(exist_ok=True);shutil.copyfile(source,backup)
            # This callback persists ownership BEFORE the staged references.
            register(result)
            owned=registry.update(root/'spawned-local-products.json')+registry.update(root/'local-product-session.json')
            os.utime(stage,ns=(stat.st_atime_ns,stat.st_mtime_ns))
            nonce=targets.record_mutation(root,source,owned,snapshot,stage,backup,'direct-cli')
            recovery.require_closed();snapshot.revalidate()
            os.replace(stage,source)
            targets.mark(root,source,nonce)
            return result,backup
        finally:stage.unlink(missing_ok=True)
