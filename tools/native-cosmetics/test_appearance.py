from pathlib import Path
import unittest,tempfile,json,struct
from unittest.mock import patch
from types import SimpleNamespace
import appearance,headlights,rl_upk_editor as u
from test_local_wheel_camber import VM
ROOT=Path(__file__).resolve().parents[2]
class AppearanceTests(unittest.TestCase):
 def test_retired_rainbow_options_cannot_enable_effects_or_block_headlights(self):
  for old in ({"rainbowCarEnabled":True,"rainbowCarPeriod":2,"rainbowCarMode":"both"},
              {"rainbowCarEnabled":"bad","rainbowCarPeriod":None,"rainbowCarMode":[]}):
   result=appearance.config(old|{"headlightsEnabled":True,"headlightsColor":"12abcd","creditsEnabled":True,"creditsAmount":123})
   self.assertEqual(result,{"headlightsEnabled":True,"headlightsColor":"12ABCD","creditsEnabled":True,"creditsAmount":123,"tournamentCreditsEnabled":False,"tournamentCreditsAmount":0})
 def test_rainbow_only_saved_profile_does_not_prepare_any_files(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,'closed'),patch.object(appearance,'build_native_changes') as build:
   root=Path(folder);config=root/'settings.json';config.write_text(json.dumps({"rainbowCarEnabled":True,"rainbowCarPeriod":6,"rainbowCarMode":"both"}))
   args=SimpleNamespace(config=config,state=root/'state')
   self.assertEqual(appearance.prepare(args),'Appearance is off.');build.assert_not_called();self.assertFalse(args.state.exists())
 def test_old_rainbow_flag_cannot_redirect_headlight_preparation(self):
  with tempfile.TemporaryDirectory() as folder:
   work=Path(folder);source=work/'original.upk';target=work/'prepared.upk';source.write_bytes(b'original')
   settings=appearance.config({"headlightsEnabled":True,"headlightsColor":"0088FF","rainbowCarEnabled":True})
   with patch.object(appearance,'headlamp_package',side_effect=lambda *args:target.write_bytes(b'headlights')) as lamp:
    changes=appearance.build_native_changes(source,target,work/'keys',work,settings)
   lamp.assert_called_once_with(source,target,work/'keys',work,'0088FF');self.assertEqual(changes,{('TAGame.upk',0,8):(b'original',b'headlights')})
 def test_old_rainbow_package_can_still_be_restored(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,'closed'):
   root=Path(folder);cooked=root/'TAGame/CookedPCConsole';cooked.mkdir(parents=True);state=root/'state';(state/'backups').mkdir(parents=True)
   before=b'original-package';after=before+b'old-rainbow-data';(cooked/'TAGame.upk').write_bytes(after)
   (state/'backups'/appearance.sha(before)).write_bytes(before)
   record=dict(token='old-rainbow',cooked=str(cooked),changes=[dict(name='TAGame.upk',offset=0,size=len(after),before=appearance.sha(before),after=appearance.sha(after))])
   (state/'session.json').write_text(json.dumps(record));appearance.restore(state,'old-rainbow')
   self.assertEqual((cooked/'TAGame.upk').read_bytes(),before);self.assertFalse((state/'session.json').exists())
 def test_invalid_settings_rejected(self):
  for item in ({'headlightsEnabled':'yes'},{'headlightsColor':'nothex'},{'headlightsColor':'123'}):
   with self.assertRaises(ValueError):appearance.config(item)
 def test_recovery_restores_only_owned_ranges_and_package(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,'closed'):
   root=Path(folder);cooked=root/'TAGame/CookedPCConsole';cooked.mkdir(parents=True);state=root/'state';(state/'backups').mkdir(parents=True)
   original=b'unchanged-original-suffix';modified=b'unchanged-tint----suffix';offset=10;before=original[offset:18];after=modified[offset:18]
   cache=cooked/'Textures4.tfc';cache.write_bytes(original[:offset]+after+original[18:])
   (state/'backups'/appearance.sha(before)).write_bytes(before)
   record=dict(kind='appearance',token='test',cooked=str(cooked),changes=[dict(name=cache.name,offset=offset,size=len(after),before=appearance.sha(before),after=appearance.sha(after))])
   (state/'session.json').write_text(json.dumps(record));appearance.restore(state,'test');self.assertEqual(cache.read_bytes(),original)
   self.assertFalse((state/'session.json').exists())
 def test_recovery_preserves_unrelated_edits(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,'closed'):
   root=Path(folder);cooked=root/'TAGame/CookedPCConsole';cooked.mkdir(parents=True);state=root/'state';state.mkdir()
   (cooked/'TAGame.upk').write_bytes(b'unrelated')
   (state/'session.json').write_text(json.dumps(dict(token='test',cooked=str(cooked),changes=[dict(name='TAGame.upk',offset=0,size=9,before=appearance.sha(b'before'),after=appearance.sha(b'after'))])))
   with self.assertRaises(ValueError):appearance.restore(state)
   self.assertEqual((cooked/'TAGame.upk').read_bytes(),b'unrelated')
 def test_non_dfh_package_recovers_after_size_change(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,"closed"):
   root=Path(folder);cooked=root/"TAGame/CookedPCConsole";cooked.mkdir(parents=True)
   state=root/"state";(state/"backups").mkdir(parents=True)
   before=b"original-map";after=before+b"appended-tinted-mips"
   (cooked/"ARC_P.upk").write_bytes(after)
   (state/"backups"/appearance.sha(before)).write_bytes(before)
   record=dict(token="test",cooked=str(cooked),changes=[dict(name="ARC_P.upk",offset=0,size=len(after),before=appearance.sha(before),after=appearance.sha(after))])
   (state/"session.json").write_text(json.dumps(record))
   appearance.restore(state,"test")
   self.assertEqual((cooked/"ARC_P.upk").read_bytes(),before)
 def test_named_sky_cache_recovers(self):
  with tempfile.TemporaryDirectory() as folder,patch.object(appearance.avatar,"closed"):
   root=Path(folder);cooked=root/"TAGame/CookedPCConsole";cooked.mkdir(parents=True)
   state=root/"state";(state/"backups").mkdir(parents=True)
   before=b"original";after=b"tinted!!"
   (cooked/"ARC_Textures.tfc").write_bytes(after)
   (state/"backups"/appearance.sha(before)).write_bytes(before)
   record=dict(token="test",cooked=str(cooked),changes=[dict(name="ARC_Textures.tfc",offset=0,size=len(after),before=appearance.sha(before),after=appearance.sha(after))])
   (state/"session.json").write_text(json.dumps(record))
   appearance.restore(state,"test")
   self.assertEqual((cooked/"ARC_Textures.tfc").read_bytes(),before)
 def test_retired_sky_settings_are_ignored(self):
  result=appearance.config({"skyEnabled":True,"skyColor":"FF00D1"})
  self.assertNotIn("skyEnabled",result)
  self.assertNotIn("skyColor",result)
 def test_headlights_keep_stock_code_and_valid_vm_layout(self):
  fixture=ROOT/'build/custom-cars-probe/TAGame.plain'
  p=u.parse_decrypted_package(fixture if fixture.exists() else ROOT/'build/lobby-research/verified/TAGame.upk')
  class Decoder(VM):
   def expr(self):
    op=self.data[self.pos]
    if op==0x2b:self.take(1);return ('param',self.p.resolve_object_path(self.ref()))
    if op==0x2d:self.take(1);return self.expr()
    if op==0x1e:self.take(1);return ('literal',struct.unpack('<f',self.take(4))[0])
    return super().expr()
  for index,raw in headlights.build_changes(p,'0088FF').items():
   old=p.object_data(p.exports[index-1]);memory,size=struct.unpack_from('<II',old,40);new_memory,new_size=struct.unpack_from('<II',raw,40)
   self.assertEqual(raw[48:48+size-3],old[48:48+size-3]);self.assertEqual(raw[48+new_size:],old[48+size:])
   self.assertEqual(Decoder(p,raw[48+size-3:48+new_size],memory-3).decode().mem,new_memory)
   self.assertIn(b'HeadlightColor',raw);self.assertNotIn(b'TailLightColor',raw)
if __name__=='__main__':unittest.main()
