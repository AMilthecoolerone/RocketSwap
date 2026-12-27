from pathlib import Path
import struct,unittest
import cosmetic_credits,rl_upk_editor as u
from test_local_wheel_camber import VM
class CreditTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):cls.p=u.parse_decrypted_package(Path(__file__).resolve().parents[2]/"build/custom-cars-probe/TAGame.plain")
 def test_only_display_callbacks_are_patched(self):
  p=self.p;changes=cosmetic_credits.build_changes(p,123)
  self.assertEqual({p.resolve_object_path(i) for i in changes},{"GFxData_WalletCurrency_TA.Init","GFxData_WalletCurrency_TA.Update"})
  for i,raw in changes.items():
   old=p.object_data(p.exports[i-1]);memory,size=struct.unpack_from("<II",old,40);newmem,newsize=struct.unpack_from("<II",raw,40)
   self.assertEqual(raw[48:48+size-3],old[48:48+size-3])
   self.assertEqual(VM(p,raw[48+size-3:48+newsize],memory-3).decode().mem,newmem)
 def test_shop_ownership_helper_patches_bundle_predicate(self):
  p=self.p;changes=cosmetic_credits.build_shop_ownership_changes(p,True)
  self.assertEqual({p.resolve_object_path(i) for i in changes},{"GFxData_ShopCatalogue_TA.__GFxData_ShopCatalogue_TA__SetOwnedDeliverableProducts_0x2"})
  self.assertEqual(cosmetic_credits.build_shop_ownership_changes(p,False),{})
 def test_disabled_credits_do_not_modify_package(self):self.assertEqual(cosmetic_credits.build_changes(self.p,0,False),{})
 def test_amount_validation(self):
  for amount in (-1,2000000001,True,"100"):
   with self.assertRaises(ValueError):cosmetic_credits.build_changes(self.p,amount)
if __name__=="__main__":unittest.main()
