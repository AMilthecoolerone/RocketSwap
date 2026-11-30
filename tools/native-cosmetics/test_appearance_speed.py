from pathlib import Path
import os,time,tempfile,unittest
from unittest.mock import Mock
import fast_tint,appearance_results as cache
import rocketswap_custom_texture_injector as tex

class SpeedTests(unittest.TestCase):
 def test_native_matches_reference_and_preserves_alpha(self):
  self.assertIsNotNone(fast_tint.library())
  for fmt,stride in (("PF_DXT1",8),("PF_DXT3",16),("PF_DXT5",16),("PF_A8R8G8B8",4)):
   raw=os.urandom(stride*4096)
   for color in ("FF00D1","FF001F","101010","FFFFFF","000000"):
    self.assertEqual(fast_tint.tint(raw,fmt,color),tex.tint_texture_mip(raw,fmt,color),(fmt,color))
 def test_warm_cache_never_rebuilds(self):
  with tempfile.TemporaryDirectory() as folder:
   root=Path(folder);cooked=root/"game";cooked.mkdir();(cooked/"Map_P.upk").write_bytes(b"original")
   builder=Mock(return_value={("Map_P.upk",0,8):(b"original",b"patched")})
   expected=cache.resolve(root/"cache",cooked,{"color":"FF00D1"},builder)
   self.assertEqual(cache.resolve(root/"cache",cooked,{"color":"FF00D1"},builder),expected)
   self.assertEqual(builder.call_count,1)
 def test_cold_launch_does_not_run_sky_builder(self):
  with tempfile.TemporaryDirectory() as folder:
   builder=Mock(side_effect=AssertionError("Launch must not build all maps"))
   self.assertIsNone(cache.resolve(Path(folder)/"cache",Path(folder),{},builder,build_on_miss=False))
   builder.assert_not_called()
 def test_stale_source_or_corrupt_cache_rebuilds(self):
  with tempfile.TemporaryDirectory() as folder:
   root=Path(folder);cooked=root/"game";cooked.mkdir();source=cooked/"Map_P.upk";source.write_bytes(b"old")
   def build():return {("Map_P.upk",0,source.stat().st_size):(source.read_bytes(),b"patched")}
   builder=Mock(side_effect=build)
   cache.resolve(root/"cache",cooked,{},builder)
   source.write_bytes(b"new");cache.resolve(root/"cache",cooked,{},builder)
   self.assertEqual(builder.call_count,2)
   (root/"cache"/cache.digest(b"patched")).write_bytes(b"corrupt")
   cache.resolve(root/"cache",cooked,{},builder);self.assertEqual(builder.call_count,3)
if __name__=="__main__":unittest.main()
