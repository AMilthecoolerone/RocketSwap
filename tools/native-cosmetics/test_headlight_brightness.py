import unittest

import headlights
import wheel_trim


class HeadlightBrightnessTests(unittest.TestCase):
    def test_lamp_tint_does_not_amplify_colors_or_set_shared_brightness(self):
        bright = wheel_trim.curve(headlights.material_config('FF8000'))
        normal = wheel_trim.curve(dict(mode='solid', color='FF8000', period=6.))
        self.assertEqual(bright[0][1][0], 1.)
        self.assertEqual(headlights.material_config('FF8000')['brightnessMaterialParent'], 'MasterChassis_MAT')
        self.assertEqual(bright[0][1], bright[-1][1])
        self.assertEqual(normal[0][1][0], 1.)
        for actual, original in zip(bright[0][1], normal[0][1]):
            self.assertAlmostEqual(actual, original)

    def test_chassis_brightness_guards_preserve_vm_layout(self):
        from pathlib import Path
        import rl_upk_editor as u
        from test_wheel_trim import PackageTests
        root = Path(__file__).resolve().parents[2]
        source = root / 'build/custom-cars-probe/TAGame.plain'
        engine = root / 'build/wheel-trim-probe/Engine.plain'
        if not source.exists() or not engine.exists():
            self.skipTest('Game fixtures unavailable')
        self.original = u.parse_decrypted_package(source)
        engine = u.parse_decrypted_package(engine)
        config = dict(headlights.material_config('FF8000'), channels=['HeadlightColor'],
                      copyTemplate=True, assetType='ProductAsset_Body_TA',
                      extraAssetType='ProductAsset_Skin_TA', marker='RSHeadlightCurve')
        _, data = wheel_trim.build_changes(self.original, engine, config)
        self.final = u.parse_decrypted_package_bytes(source, data)
        paths = {self.final.resolve_object_path(-i) for i in range(1, len(self.final.imports)+1)}
        self.assertIn('Engine.MaterialInstanceTimeVarying.SetScalarParameterValue', paths)
        import struct
        names = {name.name:name.index for name in self.final.names}
        index = next(i for i in range(1, len(self.final.exports)+1)
                     if self.final.resolve_object_path(i) == 'CarMeshComponentBase_TA.ApplyAttributes')
        callback = self.final.object_data(self.final.exports[index-1])
        shader_guard = b'\x21' + struct.pack('<ii', names['MasterChassis_MAT'], 0)
        self.assertEqual(callback.count(shader_guard), 32)
        PackageTests.test_injected_instruction_sizes_and_jump_targets(self)


if __name__ == '__main__':
    unittest.main()
