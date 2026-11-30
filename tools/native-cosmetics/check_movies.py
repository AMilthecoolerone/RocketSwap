from pathlib import Path
import avatar_movie as a

root = Path('diagnostics/native-cosmetics')
module = Path('tools/native-cosmetics/NativeAvatar.abc').read_bytes()
jpeg = a.portrait(Path('assets/catalog-icons/antennas/(Beta Reward) Gold Nugget.png'))
for path in root.glob('*.gfx'):
    if '.avatar.' in path.name:
        continue
    movie = a.plain(path.read_bytes())
    for kind, _, payload, end in a.tags(movie):
        if kind != 82:
            continue
        abc = movie[movie.index(0, payload + 4, end) + 1:end]
        info = a.abclib.locate(abc, '', '')
        for cls, traits in info['instances']:
            if cls != 'PlayerAvatar':
                continue
            for name, kind, method in traits:
                if name != 'updateAvatar' or kind != 1:
                    continue
                _, size, at = info['bodies'][method]
                print(path.name, size, abc[at:at+size].hex(), flush=True)
    try:
        result = a.patch_movie(path.read_bytes(), jpeg, module)
        if result:
            output = path.with_suffix('.avatar.gfx')
            output.write_bytes(result)
            print('PASS', output.name, flush=True)
    except ValueError as error:
        print('FAIL', path.name, str(error), flush=True)
