"""Reader format/ownership checks, independent of a live game installation."""
import struct
import unittest
from types import SimpleNamespace
from unittest.mock import patch
import car_color_reader as reader


class ReaderTests(unittest.TestCase):
    def package(self, width=10, rows=7, first=(0.0, 0.5, 1.0, 1.0)):
        count = width * rows
        raw = struct.pack('<ii', rows, count) + struct.pack('<ffff', *first) * count
        props = [SimpleNamespace(name='ValueCount', value_offset=0),
                 SimpleNamespace(name='Colors', value_offset=4, size=4 + count * 16)]
        return SimpleNamespace(object_data=lambda _: raw), props

    def test_reads_primary_and_accent_boxes(self):
        for width in (10, 15):
            package, props = self.package(width)
            with patch.object(reader.patcher.editor, 'parse_serialized_properties', return_value=props):
                result = reader.read_export(package, None, width)
            self.assertEqual(result, [['0080FF'] * width for _ in range(7)])

    def test_includes_existing_custom_rows(self):
        package, props = self.package(15, 39)
        with patch.object(reader.patcher.editor, 'parse_serialized_properties', return_value=props):
            self.assertEqual(len(reader.read_export(package, None, 15)), 39)

    def test_rejects_unsupported_row_counts_and_wrong_width(self):
        for width, rows in ((10, 6), (10, 40), (15, 7)):
            package, props = self.package(width, rows)
            with patch.object(reader.patcher.editor, 'parse_serialized_properties', return_value=props):
                with self.assertRaises(ValueError): reader.read_export(package, None, 10)

    def test_rejects_nonfinite_and_invalid_color_components(self):
        for first in ((float('nan'), 0, 0, 1), (0, float('inf'), 0, 1), (-1, 0, 0, 1), (0, 0, 2, 1)):
            package, props = self.package(first=first)
            with patch.object(reader.patcher.editor, 'parse_serialized_properties', return_value=props):
                with self.assertRaises(ValueError): reader.read_export(package, None, 10)

    def test_changed_source_is_refused(self):
        with patch.object(reader.patcher, 'sha256', side_effect=['before', 'after']), \
             patch.object(reader.patcher.editor, 'resolve_input_package', return_value=(None, object(), None, None, True)), \
             patch.object(reader.patcher, 'find_export', return_value=None), \
             patch.object(reader, 'read_export', return_value=[['000000']]):
            with self.assertRaisesRegex(ValueError, 'changed'): reader.inspect('unused', 'unused')


if __name__ == '__main__':
    unittest.main()
