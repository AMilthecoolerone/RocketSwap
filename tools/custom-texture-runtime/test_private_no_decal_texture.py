"""Disposable-package checks for the private No Decal texture candidate.

These tests cannot establish how Rocket League renders the cooked material.
"""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).parent / 'Backend'))
import rocketswap_custom_texture_injector as runtime
import private_no_decal_texture as candidate


class PrivateNoDecalTexture(unittest.TestCase):
    def test_dark_mask_preserves_source_and_inverts_paint_regions(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / 'source.png'
            output = Path(temporary) / 'derived.png'
            Image.new('RGBA', (2, 1)).save(source)
            with Image.open(source) as image:
                image.putpixel((0, 0), (102, 0, 0, 0))
                image.putpixel((1, 0), (255, 0, 0, 255))
                image.save(source)
            original = source.read_bytes()
            candidate.make_dark_mask(source, output)
            self.assertEqual(source.read_bytes(), original)
            with Image.open(output) as image:
                self.assertEqual(image.getpixel((0, 0)), (255, 0, 0, 255))
                self.assertEqual(image.getpixel((1, 0)), (0, 0, 0, 255))

    def test_private_texture_apply_and_restore(self):
        configs = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS/CustomTextures/Configs'
        jobs = (json.loads(path.read_text(encoding='utf-8-sig'))
                for path in configs.glob('*Shinjuku_apply.json') if '(2)' in path.name)
        job = next(jobs, None)
        if job is None:
            self.skipTest('Fennec Shinjuku fixture unavailable')
        vanilla_backup = (Path(job['backupDir']) /
                          'body_grain_SF.none-material.vanilla.upk')
        stock = vanilla_backup if vanilla_backup.is_file() else Path(job['cookedDir']) / candidate.BODY
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            cooked = root / 'cooked'
            cooked.mkdir()
            live = cooked / candidate.BODY
            shutil.copy2(stock, live)
            before = live.read_bytes()
            job.update(cookedDir=str(cooked), backupDir=str(root / 'backup'),
                       workDir=str(root / 'work'))
            with contextlib.redirect_stdout(io.StringIO()) as output:
                code = candidate.apply(runtime, job)
            self.assertEqual(code, 0, output.getvalue())
            self.assertTrue(json.loads(output.getvalue())['success'])
            self.assertNotEqual(live.read_bytes(), before)
            cache = cooked / (candidate.PRIVATE_CACHE + '.tfc')
            self.assertTrue(cache.is_file())
            keys = Path(job['keysPath']).parent
            with tempfile.TemporaryDirectory() as decoded:
                _, original, _, _, _ = runtime.upk.resolve_input_package(
                    stock, Path(decoded) / 'old', keys)
                _, patched, _, _, _ = runtime.upk.resolve_input_package(
                    live, Path(decoded) / 'new', keys)
                original_blank = runtime.upk.resolve_object_index_by_text(
                    original, 'body_grain.' + candidate.ORIGINAL)
                private = runtime.upk.resolve_object_index_by_text(
                    patched, 'body_grain.' + candidate.PRIVATE_TEXTURE)
                self.assertGreater(private, 0)
                self.assertEqual(original.object_data(original.exports[original_blank - 1]),
                                 patched.object_data(patched.exports[original_blank - 1]))
                material = runtime.upk.resolve_object_index_by_text(patched,
                                                                      'body_grain.MIC_Body_Grain')
                raw = patched.object_data(patched.exports[material - 1])
                self.assertEqual([struct.unpack_from('<i', raw, offset)[0]
                                  for offset in (552, 1266, 2170)], [private] * 3)
            with contextlib.redirect_stdout(io.StringIO()) as output:
                code = runtime.restore_fennec_none_decal_material(job)
            self.assertEqual(code, 0, output.getvalue())
            self.assertEqual(live.read_bytes(), before)
            self.assertFalse(cache.exists())
