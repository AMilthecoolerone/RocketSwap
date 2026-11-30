"""Prepare a private portable ZIP; upload the resulting filename unchanged to private-tests/ in R2."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile

def prepare(folder: Path, output: Path) -> Path:
    info = json.loads((folder / 'private-build.json').read_text(encoding='utf-8-sig'))
    build_id = info.get('id', '')
    if not re.fullmatch(r'\d{1,5}\.\d{1,5}\.\d{1,5}-[a-z0-9][a-z0-9.-]{0,47}', build_id):
        raise ValueError('Build a private executable with -DROCKETSWAP_PRIVATE_BUILD_ID=<version>-<test-name> first.')
    if info.get('channel') != 'private' or info.get('version') != build_id.split('-', 1)[0]:
        raise ValueError('Invalid private build descriptor.')
    exe = folder / 'RocketSwap.exe'
    executable = exe.read_bytes()
    if executable[:2] != b'MZ' or build_id.encode() not in executable:
        raise ValueError('RocketSwap.exe does not contain this compiled private build ID. Rebuild it; do not rename a public build.')
    if not (folder / 'assets').is_dir():
        raise ValueError('Use the complete portable build folder, including assets.')
    output = output.resolve()
    # Never include the output archive in itself, and never collect local account/session data.
    if output == folder.resolve() or folder.resolve() in output.parents:
        raise ValueError('Choose an output folder outside the portable build folder.')
    output.mkdir(parents=True, exist_ok=True)
    temporary = output / (build_id + '.partial')
    files = [exe, folder / 'private-build.json']
    for name in ['RocketSwap.ControllerHost.exe', 'RocketSwap.UpdateBootstrap.exe', 'updater.exe', 'Rocket Swap.exe']:
        if (folder / name).is_file(): files.append(folder / name)
    files += sorted(path for path in (folder / 'assets').rglob('*') if path.is_file())
    created = False
    try:
        with zipfile.ZipFile(temporary, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as archive:
            created = True
            for file in files:
                # Windows junctions are also rejected, not followed into private local files.
                if any(path.is_symlink() or getattr(path, 'is_junction', lambda: False)()
                       for path in [file, *file.parents] if path == folder or folder in path.parents):
                    raise ValueError(f'Link or junction in package: {file}')
                archive.write(file, file.relative_to(folder).as_posix())
        if temporary.stat().st_size > 4 * 1024**3: raise ValueError('Private ZIP exceeds the 4 GiB limit.')
        with temporary.open('rb') as source: digest = hashlib.file_digest(source, 'sha256').hexdigest()
        target = output / f'{build_id}--{digest}.zip'
        if target.exists(): raise FileExistsError(target)
        temporary.rename(target)
        return target
    finally:
        if created: temporary.unlink(missing_ok=True)

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--folder', type=Path, required=True, help='Complete private portable build folder')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = prepare(args.folder.resolve(), args.output)
    print(result)
    print('Upload under private-tests/ in rocketswap-private-tests. Keep the filename unchanged.')
