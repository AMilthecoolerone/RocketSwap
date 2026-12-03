"""Standalone custom-body library and guarded game-thread model loader.

No BakkesMod or process injection. The shipped loader leaves the original body
asset untouched. build_body is retained only to investigate the retired static
import prototype; it must not be used to install car models.
"""
from pathlib import Path
import hashlib
import io
import json
import math
import re
import struct
import zipfile
import rl_upk_editor as u

BODY = 'Body_Octane_SF.upk'
STOCK_BODY = '3359efe77733d8aae7e21e227b841e4e25822b7758a072e7eef104ee06c48ba4'
MAX_PACK = 128 * 1024 * 1024


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def donor_package(path):
    data = Path(path).read_bytes()
    if len(data) > MAX_PACK:
        raise ValueError('Car model package is too large.')
    stream = io.BytesIO(data)
    summary = u.parse_file_summary(stream)
    if summary.licensee_version != 0:
        return u.parse_decrypted_package(Path(path))
    if summary.file_version not in (867,868) or summary.compression_flags != 0:
        raise ValueError('This car needs an uncompressed UDK 867/868 model package.')
    if not (0 < summary.name_count < 200000 and 0 < summary.export_count < 20000
            and 0 <= summary.import_count < 20000):
        raise ValueError('Invalid custom model tables.')
    reader = u.BinaryReader(stream)
    stream.seek(summary.name_offset)
    names = [u.read_name_entry(reader, i) for i in range(summary.name_count)]
    stream.seek(summary.import_offset)
    imports = [u.parse_import_entry(reader, i, summary) for i in range(summary.import_count)]
    stream.seek(summary.export_offset)
    exports = []
    for i in range(summary.export_count):
        cls, sup, outer = reader.read_i32(), reader.read_i32(), reader.read_i32()
        name = u.read_fname(reader, summary)
        archetype, flags = reader.read_i32(), reader.read_u64()
        size, offset = reader.read_i32(), reader.read_i32()
        export_flags = reader.read_i32()
        count = reader.read_i32()
        if count < 0 or count > 20000:
            raise ValueError('Invalid custom model export.')
        net = [reader.read_i32() for _ in range(count)]
        guid = u.read_guid(reader)
        package_flags = reader.read_i32()
        if size < 0 or offset < 0 or offset + size > len(data):
            raise ValueError('Custom model data is truncated.')
        exports.append(u.ExportEntry(i, cls, sup, outer, name, archetype, flags,
                                    size, offset, export_flags, net, guid, package_flags))
    return u.ParsedPackage(Path(path), summary, names, imports, exports, data)


def read_pack(folder):
    folder = Path(folder)
    packages = {p.stem.lower(): p for p in folder.glob('*.upk')}
    cars = []
    for manifest in sorted(folder.glob('*.json')):
        raw = json.loads(manifest.read_text('utf-8-sig'))
        if not isinstance(raw, dict):
            raise ValueError('Car JSON must contain named car entries.')
        for name, value in raw.items():
            if not isinstance(value, dict):
                continue
            spec = {k.lower(): v for k, v in value.items()}
            mesh = spec.get('meshpath', '')
            if not isinstance(name, str) or not name.strip() or len(name) > 120:
                raise ValueError('Invalid custom car name.')
            if not isinstance(mesh, str) or not re.fullmatch(r'[A-Za-z_][\w]*(?:\.[A-Za-z_][\w]*)+', mesh, flags=re.ASCII):
                raise ValueError('Car MeshPath must name a package and mesh.')
            if type(spec.get('bodyid')) is not int or not 0 < spec['bodyid'] <= 2000000000:
                raise ValueError('The pack must specify a valid positive BodyID.')
            package_name, object_path = mesh.split('.', 1)
            source = packages.get(package_name.lower())
            if source is None:
                raise ValueError('The pack is missing ' + package_name + '.upk.')
            package = donor_package(source)
            matches = [i for i in range(1, len(package.exports)+1)
                       if package.resolve_object_path(i).lower() == object_path.lower()
                       and package.export_class_name(package.exports[i-1]) == 'SkeletalMesh']
            if len(matches) != 1:
                raise ValueError('The custom SkeletalMesh was not found: ' + mesh)
            for key in ('skinmaterialindex', 'chassismaterialindex', 'brakelightmaterialindex'):
                if key in spec and (type(spec[key]) is not int or not 0 <= spec[key] <= 31):
                    raise ValueError('Invalid car material slot.')
            display_name = manifest.stem+' — '+name if name.lower() in ('red','blue','default','car') else name
            cars.append(dict(name=display_name, bodyId=23,sourceBodyId=spec['bodyid'], meshPath=mesh, package=source.name,
                             spec=spec, sha256=digest(source)))
    if not cars:
        raise ValueError('The ZIP has no supported car JSON and UPK pair.')
    return cars


def import_pack(archive, library):
    """Extract only data files, validate before publishing; never run ZIP content."""
    import tempfile
    import os
    import shutil
    library = Path(library)
    library.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='import-', dir=library) as temp:
        stage = Path(temp)
        with zipfile.ZipFile(archive) as z:
            entries = [e for e in z.infolist() if not e.is_dir()
                       and Path(e.filename).suffix.lower() in ('.json', '.upk')]
            if len(entries) > 64 or sum(e.file_size for e in entries) > MAX_PACK:
                raise ValueError('Car pack exceeds the import size limit.')
            seen = set()
            for entry in entries:
                name = entry.filename.replace('\\', '/').split('/')[-1]
                if not re.fullmatch(r'[A-Za-z0-9_ .-]+\.(json|upk)', name, re.I) or name.lower() in seen:
                    raise ValueError('Car pack has invalid or duplicate file names.')
                seen.add(name.lower())
                (stage / name).write_bytes(z.read(entry))
        cars = read_pack(stage)
        identity = hashlib.sha256(b''.join(p.name.encode()+p.read_bytes() for p in sorted(stage.iterdir()))).hexdigest()[:24]
        target = library / identity
        if not target.exists():
            os.replace(stage, target)
        return [dict(car, id=identity+':'+str(i), folder=str(target)) for i, car in enumerate(cars)]


def catalog(library):
    result = []
    for folder in sorted(Path(library).glob('*')):
        if not folder.is_dir() or not re.fullmatch('[a-f0-9]{24}', folder.name):
            continue
        for i, car in enumerate(read_pack(folder)):
            result.append(dict(car, id=folder.name+':'+str(i), folder=str(folder)))
    return result


def build_body(source, model, car, output, keys, work):
    """Redirect the asset with typed imports; keep all native mesh data external."""
    provider = u.DecryptionProvider(str(keys))
    plain = Path(work)/'body.plain'
    u.unpack_package(str(source), str(plain), provider)
    stock = u.parse_decrypted_package(plain)
    donor = donor_package(model)
    package_name, object_path = car['meshPath'].split('.', 1)
    merged = u.merge_donor_exports_as_imports(stock, donor, package_name)
    # Add material-property names using the editor's table-aware rewrite.
    names = list(merged.names)
    for name in ('ChassisMaterialIndex', 'BrakelightMaterialIndex', 'IntProperty'):
        u._ensure_name_entry(names, name)
    merged = u.parse_decrypted_package_bytes(merged.file_path,
                u._replace_header_tables(merged, names, merged.imports))
    mesh = u.resolve_object_index_by_text(merged, car['meshPath'])
    if mesh is None or mesh >= 0:
        raise ValueError('Custom mesh import could not be resolved.')
    data = bytearray(merged.file_bytes)
    changed = 0
    for index, item in enumerate(merged.exports):
        if merged.export_class_name(item) != 'ProductAsset_Body_TA':
            continue
        fields = {f.name: f for f in u.parse_serialized_properties(merged, item, None)}
        if 'Mesh' not in fields:
            continue
        raw = bytearray(merged.object_data(item))
        struct.pack_into('<i', raw, fields['Mesh'].value_offset, mesh)
        for key, name in [('skinmaterialindex','SkinMaterialIndex'),
                          ('chassismaterialindex','ChassisMaterialIndex'),
                          ('brakelightmaterialindex','BrakelightMaterialIndex')]:
            if key not in car['spec']:
                continue
            value = car['spec'][key]
            if name in fields:
                struct.pack_into('<i', raw, fields[name].value_offset, value)
            else:
                ni = {n.name:n.index for n in merged.names}
                end, _, valid = u._try_parse_property_stream(merged, raw, 4)
                if not valid:
                    raise ValueError('Unsupported car property layout.')
                tag = struct.pack('<iiiiiii', ni[name],0,ni['IntProperty'],0,4,0,value)
                raw[end-8:end-8] = tag
        item.serial_offset = len(data)
        item.serial_size = len(raw)
        data += raw
        changed += 1
    if not changed:
        raise ValueError('No Octane body asset was found.')
    table = b''.join(u.serialize_export_entry(e,merged.summary) for e in merged.exports)
    data[merged.summary.export_offset:merged.summary.export_offset+len(table)] = table
    u.build_reencrypted_package(Path(source), data, provider, Path(output))
    # Header tables have deliberately grown. The export-only alignment helper
    # must not be used here: it would restore the original table offsets.
    original_bytes = Path(source).read_bytes()
    rebuilt = bytearray(Path(output).read_bytes())
    offsets = u._find_file_compression_metadata_offsets(io.BytesIO(original_bytes))
    at = offsets['last_block_size_offset']
    rebuilt[at:at+4] = original_bytes[at:at+4]
    Path(output).write_bytes(rebuilt)
    check = Path(work)/'check.plain'
    u.unpack_package(str(output), str(check), provider)
    actual = check.read_bytes()
    if actual[merged.summary.name_offset:] != data[merged.summary.name_offset:]:
        raise ValueError('Custom car package failed its full roundtrip check.')
    parsed = u.parse_decrypted_package(check)
    # This validator expects a plain header extent, whereas the decoder keeps
    # the encrypted file's physical header length in total_header_size.
    parsed.summary.total_header_size = parsed.summary.depends_offset
    issues = [message for severity,message in u.verify_package(parsed) if severity == 'ERROR']
    if issues:
        raise ValueError('Custom car package validation failed: '+issues[0])
    return dict(changedAssets=changed, meshImport=mesh, source=digest(source), applied=digest(output))


def restore(state, token=None):
    import native_avatar as avatar
    avatar.closed()
    journal = Path(state)/'session.json'
    if not journal.exists():
        return
    record = json.loads(journal.read_text('utf-8'))
    if token is not None and record['token'] != token:
        return
    cooked = Path(record['cooked']).resolve()
    if cooked.name.lower() != 'cookedpcconsole' or cooked.parent.name.lower() != 'tagame':
        raise ValueError('Invalid custom car recovery directory.')
    runtime_file = record.get('runtimeFile', BODY)
    if runtime_file not in (BODY, 'TAGame.upk'):
        raise ValueError('Invalid car runtime recovery file.')
    original_hash = record.get('original', STOCK_BODY)
    if not re.fullmatch('[a-f0-9]{64}',original_hash):
        raise ValueError('Invalid car runtime recovery hash.')
    body = cooked/runtime_file
    if body.is_symlink():
        raise ValueError('The car package is redirected.')
    current = digest(body)
    if current != original_hash:
        if current == record['bodyHash']:
            backup = Path(state)/'backups'/(original_hash+'.upk')
            if digest(backup) != original_hash:
                raise ValueError('The original ' + ('game package' if runtime_file == 'TAGame.upk' else 'Octane') + ' backup failed verification.')
            avatar.atomic(body, backup.read_bytes())
        elif runtime_file == 'TAGame.upk' and current in avatar.verified_stock('TAGame.upk'):
            # TAGame.upk is already a verified stock revision (restored by
            # NativeUnderglow, launcher verify, or a game update). Retire the
            # stale journal without overwriting stock; backups stay intact.
            pass
        else:
            if runtime_file == 'TAGame.upk':
                feature = 'Wheel Trim' if Path(state).name == 'WheelTrim' else 'Custom Cars'
                raise ValueError(f'TAGame.upk changed outside {feature}; it was preserved.')
            raise ValueError('The Octane file changed outside Custom Cars; it was preserved.')
    for item in record['models']:
        name = item['name']
        if not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*\.upk', name):
            raise ValueError('Invalid custom model recovery file.')
        path = cooked/'mods/RocketSwapCustomCars'/name
        if path.is_symlink() or path.parent.is_symlink():
            raise ValueError('Custom model recovery path is redirected.')
        if path.exists():
            if digest(path) != item['hash']:
                raise ValueError('The custom model changed; it was preserved.')
            if item['created']:
                path.unlink()
    journal.unlink()


def prepare(args):
    import native_avatar as avatar
    import os
    import subprocess
    import sys
    import tempfile
    import time
    import uuid
    avatar.closed()
    state = Path(args.state)
    if (state/'session.json').exists():
        avatar.restore_coordinated(state)
    config = json.loads(args.config.read_text('utf-8')) if args.config.exists() else {}
    if not config.get('enabled', False):
        return 'Custom Cars is off.'
    cars = catalog(state/'library')
    car = next((c for c in cars if c['id'] == config.get('selected')), None)
    if car is None:
        raise ValueError('Select an imported model in Miscellaneous > Custom Cars.')
    model = Path(car['folder'])/car['package']
    cooked = (args.game/'TAGame/CookedPCConsole').resolve()
    # Leave the stock Octane asset and mesh completely unchanged. A guarded
    # game-thread callback attempts the model and keeps stock on load failure.
    body = cooked/'TAGame.upk'
    if body.is_symlink() or cooked.is_symlink():
        raise ValueError('The car runtime package is redirected.')
    original_hash = digest(body)
    donor = cooked/'mods/RocketSwapCustomCars'/model.name
    if donor.parent.is_symlink() or (cooked/'mods').is_symlink() or donor.is_symlink():
        raise ValueError('The custom model directory is redirected.')
    # UE package names are global: refuse competing files with the same stem.
    for other in cooked.rglob('*'):
        if other.is_file() and other.name.lower() == model.name.lower() and other.resolve() != donor.resolve():
            raise ValueError('Another package named '+model.name+' already exists in the game folder.')
    if donor.exists() and digest(donor) != car['sha256']:
        raise ValueError('A different custom model already uses this package name.')
    state.mkdir(parents=True,exist_ok=True)
    backup = state/'backups'/(original_hash+'.upk')
    if not backup.exists():
        avatar.atomic(backup, body.read_bytes())
    if digest(backup) != original_hash:
        raise ValueError('The original Octane backup failed verification.')
    with tempfile.TemporaryDirectory(prefix='prepare-',dir=state) as directory:
        work = Path(directory)
        output = work/'TAGame.upk'
        from custom_car_runtime import build
        report = build(body,output,args.keys,car['meshPath'],work,car['spec'])
        token = uuid.uuid4().hex
        record = dict(kind='customCars',token=token,cooked=str(cooked),bodyHash=report['applied'],
                      runtimeFile='TAGame.upk',original=original_hash,
                      models=[dict(name=model.name,hash=car['sha256'],created=not donor.exists())])
        ready = state/('ready-'+token)
        command = [sys.executable] if getattr(sys,'frozen',False) else [sys.executable,str(Path(avatar.__file__).resolve())]
        command += ['--watch','--state',str(state),'--parent',str(args.parent),'--ready',str(ready),'--token',token]
        watcher = subprocess.Popen(command,creationflags=0x08000000,stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists():
                break
            if watcher.poll() is not None:
                raise ValueError('Custom car recovery could not start.')
            time.sleep(.05)
        else:
            watcher.terminate()
            raise ValueError('Custom car recovery did not become ready.')
        record['watcher'] = watcher.pid
        avatar.atomic(state/'session.json', json.dumps(record).encode())
        try:
            avatar.closed()
            if digest(body) != original_hash or digest(model) != car['sha256']:
                raise ValueError('A model file changed during preparation.')
            avatar.atomic(donor,model.read_bytes())
            avatar.atomic(body,output.read_bytes())
            if digest(body) != report['applied'] or digest(donor) != car['sha256']:
                raise ValueError('The installed car failed verification.')
        except Exception:
            restore(state,token)
            raise
    return car['name']+' prepared for Body ID '+str(car['bodyId'])+'. Original files restore after game exit.'
