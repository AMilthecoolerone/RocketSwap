import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import car_preset as p
import spawn_item as s
import session_recovery as recovery
REAL_GAME_RUNNING=recovery.game_running

HERE=Path(__file__).resolve().parent
CATALOG=HERE.parent.parent/'assets/catalog/items.tsv'
PALETTES=[[[f'{i:06X}' for _ in range(width)] for i in range(7)] for width in (10,10,15)]

class CarPresetTests(unittest.TestCase):
    def setUp(self):
        fixture=HERE/'preview-natural.save'
        if not fixture.exists(): self.skipTest('Optional preview-natural.save fixture is not present')
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.save=self.root/'player.save';shutil.copy2(fixture,self.save)
        self.env=patch.dict(os.environ,{'LOCALAPPDATA':str(self.root)});self.env.start();self.addCleanup(self.env.stop)
        self.game=patch.object(recovery,'game_running',return_value=False);self.game.start();self.addCleanup(self.game.stop)
        self.request={'palettes':PALETTES,'catalog':str(CATALOG)}
    def design(self):
        preset=p.capture(self.request,self.save)['preset']
        for i,team in enumerate(preset['teams']):
            team['primary']=('102030','F08010')[i];team['secondary']=('FFFFFF','111111')[i]
            for entry in team['items']:
                if entry[0]==0:entry[1:]=[4284,12 if i==0 else 1]
                if entry[0]==14:entry[1:]=[3224,12]
        return preset
    def test_full_equipped_roundtrip_duplicate_import_and_session_recovery(self):
        before=s.parse_savedata(self.save);mtime=self.save.stat().st_mtime_ns;preset=self.design()
        request={**self.request,'preset':preset};result=p.apply(request,self.save)
        self.assertEqual(result['spawned'],3);self.assertEqual(self.save.stat().st_mtime_ns,mtime)
        self.assertEqual(p.capture(self.request,self.save)['preset'],preset)
        after=s.parse_savedata(self.save)
        _,target=p.equipped_set(before);changed=set(target['Loadouts'])
        for i,(a,b) in enumerate(zip(before['objects'],after['objects'])):
            if i not in changed and a.get('__type')!='TAGame.ProductsSave_TA':self.assertEqual(a,b)
        self.assertEqual(before['properties']['Credits'],after['properties']['Credits']) if 'Credits' in before['properties'] else None
        records=json.loads((p.state_root()/'spawned-local-products.json').read_text());rows=json.loads((p.state_root()/'car-colors.txt').read_text())
        self.assertEqual(p.apply(request,self.save)['spawned'],0)
        self.assertEqual(records,json.loads((p.state_root()/'spawned-local-products.json').read_text()))
        self.assertEqual(rows,json.loads((p.state_root()/'car-colors.txt').read_text()))
        recovery.restore_session(self.save);recovery.prepare_session(self.save)
        self.assertEqual(p.capture(self.request,self.save)['preset'],preset)
        recovery.restore_session(self.save);recovery.prepare_session(self.save)
        self.assertEqual(p.capture(self.request,self.save)['preset'],preset)
        self.assertEqual(self.save.stat().st_mtime_ns,mtime)
    def test_rejects_running_game_and_invalid_category_without_changes(self):
        preset=self.design();original=self.save.read_bytes()
        with patch.object(recovery,'game_running',return_value=True):
            with self.assertRaises(OSError):p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(self.save.read_bytes(),original)
        preset['teams'][0]['items'][0][1]=3224
        with self.assertRaises(ValueError):p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(self.save.read_bytes(),original)
        self.assertFalse((p.state_root()/'car-preset-active.json').exists())
    def test_palette_edits_preserved_and_full_palette_rejected(self):
        root=p.state_root();root.mkdir();settings={'version':2,'primaryRows':[['ABCDEF']*10],'secondaryRows':[['123456']*15],'primaryOverrides':{'4':'FEDCBA'},'secondaryOverrides':{'5':'112233'}}
        (root/'car-colors.txt').write_text(json.dumps(settings));preset=self.design();p.apply({**self.request,'preset':preset},self.save)
        saved=json.loads((root/'car-colors.txt').read_text());self.assertEqual(saved['primaryRows'][0],settings['primaryRows'][0]);self.assertEqual(saved['primaryOverrides'],settings['primaryOverrides'])
        settings['primaryRows']*=32;settings['secondaryRows']*=32;(root/'car-colors.txt').write_text(json.dumps(settings));original=self.save.read_bytes()
        with self.assertRaises(ValueError):p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(original,self.save.read_bytes())
    def test_existing_owned_items_not_registered_for_cleanup(self):
        preset=p.capture(self.request,self.save)['preset'];p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(json.loads((p.state_root()/'spawned-local-products.json').read_text()),[])
    def test_export_while_running_reads_loaded_colors_without_writing(self):
        before=self.save.read_bytes();settings=p.state_root();settings.mkdir()
        palette={'version':2,'primaryRows':[],'secondaryRows':[],'primaryOverrides':{'23':'FFFFFF'},'secondaryOverrides':{}}
        (settings/'car-colors.txt').write_text(json.dumps(palette))
        files={path.name:path.read_bytes() for path in settings.iterdir()}
        with patch.object(recovery,'game_running',return_value=True),patch.object(recovery,'require_closed',side_effect=AssertionError('Export must not require closing')):
            preset=p.capture(self.request,self.save)['preset']
        self.assertEqual(preset['teams'][0]['primary'],'000002')
        self.assertEqual(before,self.save.read_bytes())
        self.assertEqual(files,{path.name:path.read_bytes() for path in settings.iterdir()})
    def test_export_retries_a_save_modified_during_read(self):
        read=s.parse_savedata;calls=[]
        def change_once(path):
            result=read(path);calls.append(path)
            if len(calls)==1:
                stat=self.save.stat();os.utime(self.save,ns=(stat.st_atime_ns,stat.st_mtime_ns+1000000000))
            return result
        with patch.object(s,'parse_savedata',side_effect=change_once):
            preset=p.capture(self.request,self.save)['preset']
        self.assertEqual(len(calls),2);self.assertEqual(preset['version'],1)
    def test_export_rejects_a_constantly_changing_save(self):
        original=s.parse_savedata
        def keep_changing(path):
            result=original(path);stat=self.save.stat();os.utime(self.save,ns=(stat.st_atime_ns,stat.st_mtime_ns+1000000000));return result
        with patch.object(s,'parse_savedata',side_effect=keep_changing),self.assertRaises(OSError):p.capture(self.request,self.save)
    def test_finishes_and_optional_slots_are_equipped(self):
        preset=self.design()
        for team in preset['teams']:
            for entry in team['items']:
                if entry[0]==7:entry[1:]=[273,0]
                if entry[0]==12:entry[1:]=[266,0]
        p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(p.capture(self.request,self.save)['preset'],preset)
        checked=s.parse_savedata(self.save);_,target=p.equipped_set(checked)
        for index in target['Loadouts']:
            self.assertEqual(checked['objects'][index]['TeamPaint']['TeamFinishID'],273)
            self.assertEqual(checked['objects'][index]['TeamPaint']['CustomFinishID'],266)
    def test_export_reads_equipped_finish_products_despite_stale_legacy_paint(self):
        parsed=s.parse_savedata(self.save);_,equipped=p.equipped_set(parsed)
        for index in equipped['Loadouts']:
            loadout=parsed['objects'][index]
            loadout['Products'][7]=1702;loadout['Products'][12]=266
            loadout['TeamPaint']['TeamFinishID']=270;loadout['TeamPaint']['CustomFinishID']=270
        before=self.save.read_bytes()
        with patch.object(p,'read_stable_save',return_value=parsed):
            preset=p.capture(self.request,self.save)['preset']
        for team in preset['teams']:
            items={entry[0]:entry[1] for entry in team['items']}
            self.assertEqual(items[7],1702);self.assertEqual(items[12],266)
        self.assertEqual(before,self.save.read_bytes())
    @unittest.skipUnless(os.environ.get('ROCKETSWAP_TEST_HELPER'),'Frozen helper not requested')
    def test_shipped_helper_exports_while_game_is_open(self):
        helper=Path(os.environ['ROCKETSWAP_TEST_HELPER']).resolve();request=self.root/'export-request.json';request.write_text(json.dumps(self.request))
        original=self.save.read_bytes()
        result=subprocess.run([str(helper),'--capture-car-preset',str(request),'--save',str(self.save)],capture_output=True,text=True,timeout=90)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        with patch.object(recovery,'game_running',return_value=REAL_GAME_RUNNING()):
            expected=p.capture(self.request,self.save)['preset']
        self.assertEqual(json.loads(result.stdout)['preset'],expected)
        self.assertEqual(original,self.save.read_bytes())
        self.assertFalse((p.state_root()/'car-preset-active.json').exists())
    @unittest.skipUnless(os.environ.get('ROCKETSWAP_TEST_HELPER'),'Frozen helper not requested')
    def test_shipped_helper_capture_apply_prepare_and_recapture(self):
        if REAL_GAME_RUNNING():self.skipTest('Frozen write-cycle check needs a closed game; read-only export is checked separately.')
        helper=Path(os.environ['ROCKETSWAP_TEST_HELPER']).resolve();request=self.root/'request.json'
        def run(operation,document=None):
            if document is not None:request.write_text(json.dumps(document))
            arguments=[str(helper),operation]
            if document is not None:arguments.append(str(request))
            result=subprocess.run(arguments+['--save',str(self.save)],capture_output=True,text=True,timeout=90)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            return json.loads(result.stdout)
        self.assertEqual(run('--capture-car-preset',self.request)['preset'],p.capture(self.request,self.save)['preset'])
        preset=self.design();preset['teams'][0]['primary']='CAFE01'
        run('--apply-car-preset',{**self.request,'preset':preset})
        run('--restore-session');run('--prepare-session')
        self.assertEqual(run('--capture-car-preset',self.request)['preset'],preset)
    def test_rollback_preserves_save_on_failed_commit(self):
        preset=self.design();original=self.save.read_bytes();real_replace=os.replace
        def fail_save(stage,destination):
            if Path(destination)==self.save:raise OSError('Injected commit failure')
            return real_replace(stage,destination)
        with patch.object(p.os,'replace',side_effect=fail_save):
            with self.assertRaises(OSError):p.apply({**self.request,'preset':preset},self.save)
        self.assertEqual(self.save.read_bytes(),original)
        self.assertFalse((p.state_root()/'car-preset-active.json').exists())
        self.assertEqual(json.loads((p.state_root()/'spawned-local-products.json').read_text()),[])

if __name__=='__main__':unittest.main()
