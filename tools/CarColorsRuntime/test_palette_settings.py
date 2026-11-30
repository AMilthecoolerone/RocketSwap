import json
from pathlib import Path
import tempfile
import unittest
import car_color_session as session


class SettingsTests(unittest.TestCase):
    def read(self, value):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / 'colors.txt'
            path.write_text(value if isinstance(value, str) else json.dumps(value), encoding='utf-8')
            return session.read_palette_settings(path)

    def saved(self):
        return dict(version=2, primaryRows=[], secondaryRows=[],
                    primaryOverrides={'0': '112233', '69': '445566'},
                    secondaryOverrides={'104': 'ABCDEF'})

    def test_stock_edits_need_no_added_row(self):
        primary, secondary, edits = self.read(self.saved())
        self.assertEqual(primary, [])
        self.assertEqual(secondary, [])
        self.assertEqual(set(edits[0]), {0, 69})
        self.assertEqual(set(edits[1]), {104})
        self.assertAlmostEqual(edits[0][0][0], 17 / 255)

    def test_custom_primary_and_secondary_are_independent(self):
        saved = self.saved()
        saved.update(primaryRows=[['FF0000']*10], secondaryRows=[['0000FF']*15])
        primary, secondary, _ = self.read(saved)
        self.assertEqual(primary, [(1., 0., 0.)]*10)
        self.assertEqual(secondary, [(0., 0., 1.)]*15)

    def test_legacy_rows_are_backward_compatible(self):
        primary, secondary, edits = self.read(','.join(['00FFFF']*15)+'\n')
        self.assertEqual(primary, [(0., 1., 1.)]*10)
        self.assertEqual(secondary, [(0., 1., 1.)]*15)
        self.assertEqual(edits, [{}, {}])

    def test_invalid_indices_colors_row_sizes_and_versions_are_refused(self):
        variants=[]
        for index in ('70', '-1', '01', 'x'):
            saved=self.saved();saved['primaryOverrides']={index:'112233'};variants.append(saved)
        for color in ('nothex', '112233,445566', '', '11223344'):
            saved=self.saved();saved['secondaryOverrides']={'0':color};variants.append(saved)
        for rows in ([['112233']*9], [['112233']*10]*33, [['112233,445566']*10]):
            saved=self.saved();saved['primaryRows']=rows;variants.append(saved)
        for version in (True, 2.0, 1, 3):
            saved=self.saved();saved['version']=version;variants.append(saved)
        for saved in variants:
            with self.subTest(saved=saved), self.assertRaises(ValueError):self.read(saved)


if __name__=='__main__':unittest.main()
