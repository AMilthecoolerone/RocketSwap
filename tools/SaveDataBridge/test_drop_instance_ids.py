"""Tests for RocketSwap fake drop instance ID tagging and legacy migration."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'SaveDataBridge'))

import spawn_item


class DropInstanceIdTests(unittest.TestCase):
    def test_fake_drops_receive_dedicated_prefix_and_regular_items_do_not(self):
        for pid in range(5298, 5304):
            self.assertTrue(spawn_item.is_fake_drop_product(pid))
            ident = spawn_item.new_instance_id_int(pid)
            hx = f'{ident:032x}'
            self.assertTrue(hx.startswith(spawn_item.LOCAL_DROP_INSTANCE_PREFIX))
            self.assertEqual((ident >> 64) & 0xFFFFFFFFFFFFFFFF, spawn_item.LOCAL_DROP_UPPER_BITS)
            self.assertTrue(spawn_item.has_local_drop_prefix(hx))

        for pid in (23, 32, 3036, 5297, 5304):
            self.assertFalse(spawn_item.is_fake_drop_product(pid))
            ident = spawn_item.new_instance_id_int(pid)
            hx = f'{ident:032x}'
            self.assertFalse(hx.startswith(spawn_item.LOCAL_DROP_INSTANCE_PREFIX))

    def test_register_local_variants_tags_fake_drops(self):
        with tempfile.TemporaryDirectory() as td:
            with patch.dict(os.environ, {'LOCALAPPDATA': td}):
                added, skipped = spawn_item.register_local_variants([
                    (5301, 0, None),
                    (5301, 0, None),
                    (23, 0, None),
                ])
                self.assertEqual(added, 3)
                self.assertEqual(skipped, 0)
                registry = Path(td) / 'RocketSwapRS' / 'spawned-local-products.json'
                records = json.loads(registry.read_text('utf-8'))
                drops = [r for r in records if r['ProductID'] == 5301]
                bodies = [r for r in records if r['ProductID'] == 23]
                self.assertEqual(len(drops), 2)
                self.assertEqual(len(bodies), 1)
                self.assertNotEqual(drops[0]['InstanceID'], drops[1]['InstanceID'])
                for drop in drops:
                    self.assertTrue(spawn_item.has_local_drop_prefix(drop['InstanceID']))
                    self.assertEqual(drop['SeriesID'], 0)
                self.assertFalse(spawn_item.has_local_drop_prefix(bodies[0]['InstanceID']))

    def test_migrate_legacy_drop_records_upgrades_only_unprefixed_drops(self):
        legacy_a = 'a1b2c3d4e5f607081122334455667788'
        legacy_b = 'ffeeddccbbaa99881122334455667788'  # same low 64 bits as legacy_a
        already_tagged = spawn_item.LOCAL_DROP_INSTANCE_PREFIX + '9988776655443322'
        regular_id = 'deadbeefcafebabe1234567890abcdef'
        records = [
            {'ProductID': 5298, 'InstanceID': legacy_a, 'SeriesID': 0},
            {'ProductID': 5303, 'InstanceID': legacy_b, 'SeriesID': 0},
            {'ProductID': 5300, 'InstanceID': already_tagged, 'SeriesID': 0},
            {'ProductID': 23, 'InstanceID': regular_id, 'SeriesID': 1},
        ]

        migrated, changed = spawn_item.migrate_legacy_drop_records(records)
        self.assertTrue(changed)
        self.assertEqual(migrated[0]['InstanceID'], spawn_item.LOCAL_DROP_INSTANCE_PREFIX + '1122334455667788')
        self.assertTrue(spawn_item.has_local_drop_prefix(migrated[1]['InstanceID']))
        self.assertNotEqual(migrated[0]['InstanceID'], migrated[1]['InstanceID'])
        self.assertEqual(migrated[2]['InstanceID'], already_tagged)
        self.assertEqual(migrated[3]['InstanceID'], regular_id)

        # Idempotent on second pass.
        migrated_again, changed_again = spawn_item.migrate_legacy_drop_records(migrated)
        self.assertFalse(changed_again)
        self.assertEqual(migrated_again, migrated)


if __name__ == '__main__':
    unittest.main()
