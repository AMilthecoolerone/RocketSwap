"""Exercise the shipped reader/apply/restore helper on temporary game copies."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import rocketswap_car_colors_patcher as palette


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('helper', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('--keys-dir', type=Path, required=True)
    args = parser.parse_args()
    helper, keys = args.helper.resolve(), args.keys_dir.resolve()
    before = palette.sha256(args.source)
    def call(*arguments):
        result = subprocess.run([str(helper), *map(str, arguments)], capture_output=True, text=True, timeout=180)
        data = json.loads(result.stdout)
        if result.returncode or not data.get('success'): raise AssertionError(data.get('error', result.stderr))
        return data
    stock = call('--read-palette', '--input', args.source, '--keys-dir', keys)
    with tempfile.TemporaryDirectory(prefix='RS-frozen-colors-') as work:
        root = Path(work)
        live, settings, recovery = root/'TAGame.upk', root/'colors.txt', root/'recovery'
        shutil.copyfile(args.source, live)
        settings.write_text(','.join(['FF00FF']*15)+'\n', encoding='utf-8')
        call('--session-apply', '--input', live, '--palette-file', settings, '--state-dir', recovery, '--keys-dir', keys)
        custom = call('--read-palette', '--input', live, '--keys-dir', keys)
        for index, rows in enumerate(custom['palettes']):
            assert rows[:7] == stock['palettes'][index][:7], 'Original palette boxes changed'
            assert rows[7] == ['FF00FF']*(15 if index==2 else 10), 'Shared custom row missing'
        call('--session-restore', '--input', live, '--state-dir', recovery)
        assert palette.sha256(live) == before, 'Frozen helper did not restore original bytes'
        for add_rows in (True, False):
            saved=dict(version=2, primaryRows=[['FF00FF']*10] if add_rows else [],
                       secondaryRows=[['00FFFF']*15] if add_rows else [],
                       primaryOverrides={'0':'112233','69':'345678'},
                       secondaryOverrides={'0':'FEDCBA','104':'123456'})
            settings.write_text(json.dumps(saved),encoding='utf-8')
            call('--session-apply','--input',live,'--palette-file',settings,'--state-dir',recovery,'--keys-dir',keys)
            edited=call('--read-palette','--input',live,'--keys-dir',keys)
            for index,rows in enumerate(edited['palettes']):
                expected=json.loads(json.dumps(stock['palettes'][index][:7]))
                expected[0][0]='FEDCBA' if index==2 else '112233'
                expected[6][-1]='123456' if index==2 else '345678'
                assert rows[:7]==expected,'A box other than the selected boxes changed'
                assert len(rows)==(8 if add_rows else 7),'Editing a box unexpectedly added a row'
                if add_rows:assert rows[7]==(['00FFFF']*15 if index==2 else ['FF00FF']*10),'Primary/secondary rows are coupled'
            call('--session-restore','--input',live,'--state-dir',recovery)
            assert palette.sha256(live)==before,'Box edits did not restore exactly'
    assert palette.sha256(args.source) == before, 'Installed game package changed'
    print('PASS: legacy rows, independent primary/secondary boxes and rows, both primary teams, untouched boxes retained, stock-only edits add no rows, exact restores; installed game unchanged.')


if __name__ == '__main__':
    main()
