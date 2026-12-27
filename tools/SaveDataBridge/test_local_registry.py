import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from concurrent.futures import ThreadPoolExecutor

import local_product_registry as registry
import spawn_item


class LocalRegistryTests(unittest.TestCase):
    def test_offline_queue_requires_no_save_and_retains_ids(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, {'LOCALAPPDATA': tmp}):
            with patch.object(spawn_item, 'locate_latest_save', side_effect=FileNotFoundError()):
                added, skipped = spawn_item.register_local_variants([(23, 3, None), (4284, 14, None)])
                self.assertEqual((added, skipped), (2, 0))
                file = Path(tmp)/'RocketSwapRS/spawned-local-products.json'
                first = registry.update(file)
                self.assertTrue(all(item['DeliveryPending'] for item in first))
                self.assertEqual(spawn_item.register_local_variants([(23, 3, None)]), (0, 1))
                self.assertEqual(registry.update(file), first)
                self.assertEqual(spawn_item.remove_registered_instances([first[0]['InstanceID']])[0], 1)
                self.assertEqual(len(registry.update(file)), 1)
                file.write_text('[', encoding='utf-8')
                self.assertEqual(registry.update(file)[0]['ProductID'], 4284)

    def test_parallel_writes_merge_and_unrecoverable_data_is_preserved(self):
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp)/'registry.json'
            def append(i):
                return registry.update(file, lambda records: records + [{'ProductID': i}])
            with ThreadPoolExecutor(max_workers=8) as workers:
                list(workers.map(append, range(32)))
            self.assertEqual(len(registry.update(file)), 32)
            file.write_text('[', encoding='utf-8')
            self.assertEqual(len(registry.update(file)), 32)
            Path(str(file)+'.bak').write_text('[', encoding='utf-8')
            with self.assertRaises(OSError):
                registry.update(file, lambda records: [])
            self.assertEqual(file.read_text(), '[')

    def test_variant_key_matches_text_paint_and_extra_quality_attributes(self):
        import save_recovery_targets as targets

        ident = 0x11223344556677889900aabbccddeeff
        inst_hex = f'{ident:032x}'
        shop_record = {
            'ProductID': 23,
            'InstanceID': inst_hex,
            'FakeShopPurchase': True,
            'Attributes': [
                {'Key': 'Painted', 'Value': '12'},
                {'Key': 'Quality', 'Value': '4'},
            ],
        }
        save_doc = spawn_item.local_product_document(23, 12, ident, 1000)
        self.assertEqual(spawn_item.product_variant_key(shop_record), spawn_item.product_variant_key(save_doc))

        parsed = {
            'properties': {'OnlineProducts': [0]},
            'objects': [
                {
                    '__type': 'TAGame.OnlineProduct_TA',
                    'ProductID': 23,
                    'InstanceID': {
                        'UpperBits': ident >> 64,
                        'LowerBits': ident & 0xFFFFFFFFFFFFFFFF,
                    },
                    'Attributes': [1],
                },
                {
                    '__type': 'TAGame.ProductAttribute_Painted_TA',
                    'PaintID': 12,
                },
            ],
        }
        matched = targets.matching(parsed, [shop_record], required=True)
        self.assertIn(inst_hex, matched)


if __name__ == '__main__':
    unittest.main()
