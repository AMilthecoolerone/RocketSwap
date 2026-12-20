"""Offline isolation/recovery tests; not an in-game rendering test."""
import contextlib
import io
import json
import os
import shutil
import subprocess
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent / 'Backend'))
import rocketswap_custom_texture_injector as runtime
import no_decal_isolation as isolated
import no_decal_slot as slot


class NoDecalMaterialTests(unittest.TestCase):
    def test_production_apply_is_disabled_without_file_changes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sentinel = root / 'body_grain_SF.upk'
            sentinel.write_bytes(b'untouched')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                result = isolated.apply(runtime, dict(cookedDir=str(root)))
            self.assertNotEqual(result, 0)
            self.assertFalse(json.loads(output.getvalue())['success'])
            self.assertEqual(sentinel.read_bytes(), b'untouched')

    def test_preload_preserves_unicode_config(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'TAEngine.ini'
            before = '[User.Settings]\r\nValue=unchanged\r\n'.encode('utf-16')
            path.write_bytes(before)
            _, original, block = isolated.preload_edit(dict(engineConfigPath=str(path)))
            self.assertEqual(original, before)
            path.write_bytes(original + block)
            with self.assertRaisesRegex(ValueError, 'earlier decal preload'):
                isolated.preload_edit(dict(engineConfigPath=str(path)))
            isolated.restore_preload(dict(preload=dict(path=str(path), blockHex=block.hex())))
            self.assertEqual(path.read_bytes(), before)

    def test_unsupported_mask_rejected_before_io(self):
        with self.assertRaisesRegex(ValueError, 'Shinjuku'):
            isolated.prepare(runtime, dict(bodyId=4284, skinId=0), None, None, None, None)

    def test_experimental_package_offline_only(self):
        if os.environ.get('RS_TEST_HELPER'):
            self.skipTest('The shipped helper intentionally disables the experimental path')
        configs = Path(os.environ['LOCALAPPDATA']) / 'RocketSwapRS/CustomTextures/Configs'
        jobs = sorted(configs.glob('*apply.json'), key=lambda p: p.stat().st_mtime, reverse=True)
        job = next((json.loads(p.read_text(encoding='utf-8-sig')) for p in jobs if 'Shinjuku' in p.name), None)
        if job is None:
            self.skipTest('Fennec Shinjuku fixture not available')
        stock = Path(job['cookedDir'])
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            cooked = folder / 'cooked'
            cooked.mkdir()
            body = 'body_grain_SF.upk'
            vanilla = Path(job['backupDir']) / 'body_grain_SF.none-material.vanilla.upk'
            shutil.copy2(vanilla if vanilla.exists() else stock / body, cooked / body)
            keys = Path(job['keysPath']).parent
            u = runtime.upk
            _, donor, provider, _, _ = u.resolve_input_package(stock / isolated.DONOR, folder / 'fixture', keys)
            data = bytearray(donor.file_bytes)
            caches = {}
            for export in donor.exports:
                if not donor.resolve_object_path(export.class_index).endswith('.Texture2D'):
                    continue
                info = runtime.parse_texture(donor, donor.resolve_name(export.object_name))
                for mip in info.mips:
                    if mip.offset64 is None:
                        continue
                    cache = caches.setdefault(info.tfc_name, bytearray())
                    struct.pack_into('<Q', data, export.serial_offset + mip.offset64_offset, len(cache))
                    cache.extend(runtime.read_file_range(stock / (info.tfc_name + '.tfc'), mip.offset64, mip.disk_size))
            u.build_reencrypted_package(stock / isolated.DONOR, bytes(data), provider, cooked / isolated.DONOR)
            for name, data in caches.items():
                (cooked / (name + '.tfc')).write_bytes(data)
            before = {name: (cooked / name).read_bytes() for name in (body, isolated.DONOR)}
            cache_stats = {name: (stock / name).stat().st_mtime_ns for name in ('Textures7.tfc', 'Textures2.tfc')}
            engine = folder / 'TAEngine.ini'
            engine_before = b'[Core.System]\r\nExistingSetting=Keep\r\n'
            engine.write_bytes(engine_before)
            job.update(cookedDir=str(cooked), backupDir=str(folder / 'backup'), workDir=str(folder / 'work'),
                       engineConfigPath=str(engine))
            output = io.StringIO()
            helper = os.environ.get('RS_TEST_HELPER')
            def run(action):
                if helper:
                    job['action'] = ({'apply_isolated_no_decal': 'apply',
                                      'restore_fennec_none_decal_material': 'restore'}[action]
                                     if os.environ.get('RS_TEST_BRIDGE') else action)
                    path = folder / 'job.json'
                    path.write_text(json.dumps(job), encoding='utf-8')
                    result = subprocess.run([helper, '--config', str(path)], capture_output=True, text=True, timeout=120)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                else:
                    with contextlib.redirect_stdout(output):
                        result = isolated._apply_unsafe_embedded_material(runtime, job) if action == 'apply_isolated_no_decal' else runtime.restore_fennec_none_decal_material(job)
                    self.assertEqual(result, 0, output.getvalue())
            run('apply_isolated_no_decal')
            self.assertNotEqual(before[body], (cooked / body).read_bytes())
            self.assertEqual(before[isolated.DONOR], (cooked / isolated.DONOR).read_bytes())
            self.assertFalse((cooked / isolated.PRIVATE).exists())
            self.assertEqual(engine.read_bytes(), engine_before)
            with engine.open('ab') as stream:
                stream.write(b'\r\n[User.Section]\r\nKeep=1\r\n')
            _, loaded_body, _, _, _ = u.resolve_input_package(cooked / body, folder / 'check-body', keys)
            mesh_index = u.resolve_object_index_by_text(loaded_body, 'body_grain.Body_Grain_SK')
            reference_index = struct.unpack_from('<i', loaded_body.object_data(loaded_body.exports[mesh_index - 1]), 0x35c)[0]
            self.assertGreater(reference_index, 0, 'Default material must be an embedded export, never an external import')
            reference = loaded_body.resolve_object_path(reference_index)
            self.assertEqual(reference, 'skin_grain_rs00_A.MIC_Grain_Mono_A')
            self.assertIn(reference, [loaded_body.resolve_object_path(i) for i in range(1, len(loaded_body.exports) + 1)])
            self.assertFalse(any('skin_grain_rs00' in loaded_body.resolve_object_path(-i)
                                 for i in range(1, len(loaded_body.imports) + 1)))
            self.assertLess((cooked / 'RSDecal07.tfc').stat().st_size, 50 * 1024 * 1024)
            run('restore_fennec_none_decal_material')
            self.assertEqual(engine.read_bytes(), engine_before + b'\r\n[User.Section]\r\nKeep=1\r\n')
            for name, contents in before.items():
                self.assertEqual(contents, (cooked / name).read_bytes())
            self.assertFalse((cooked / isolated.PRIVATE).exists())
            self.assertFalse((cooked / 'RSDecal07.tfc').exists())
            for name, mtime in cache_stats.items():
                self.assertEqual(mtime, (stock / name).stat().st_mtime_ns)

    def test_clone_mic_without_native_quality_tail(self):
        class Name:
            def __init__(self, text):
                self.name = text

        class FakePackage:
            def __init__(self, payload):
                self.names = [Name('None'), Name('ObjectProperty'), Name('TextureValue')]
                self._payload = payload

            def object_data(self, _export):
                return self._payload

        payload = (
            struct.pack('<i', 0)
            + struct.pack('<qqi', 2, 1, 4)
            + struct.pack('<ii', 0, 42)
            + struct.pack('<q', 0)
        )
        pkg = FakePackage(payload)
        patched = slot.clone_mic(runtime, pkg, None, {42: 99})
        self.assertEqual(len(patched), len(payload))
        self.assertEqual(struct.unpack_from('<i', patched, 28)[0], 99)
        with self.assertRaisesRegex(ValueError, 'verified private texture binding'):
            slot.clone_mic(runtime, pkg, None, {77: 99})

    def test_restore_retires_stale_record_when_body_is_verified_stock_update(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cooked = root / 'cooked'
            backup = root / 'backup'
            cooked.mkdir()
            backup.mkdir()
            orig_bytes = b'old stock startup'
            orig_hash = runtime.sha256_bytes(orig_bytes)
            (backup / 'no-decal-body-original.upk').write_bytes(orig_bytes)
            (cooked / 'Startup.upk').write_bytes(b'new dec17 stock startup')
            dec17_startup = 'f81d9a1204de27ee0cea8316f2fd362db985a287b7afca6e3545b7a4af46c8cf'
            rec_path = backup / slot.RECORD
            rec_path.write_text(json.dumps({
                'body': 'Startup.upk',
                'originalHash': orig_hash,
                'patchedHash': 'a' * 64,
                'generated': [],
            }), encoding='utf-8')

            class FakeRuntime:
                def common_paths(self, _cfg):
                    return cooked, backup, None, None
                def sha256_bytes(self, data):
                    return dec17_startup if data == b'new dec17 stock startup' else runtime.sha256_bytes(data)
                def result(self, ok, msg):
                    return {'ok': ok, 'message': msg}

            res = slot.restore(FakeRuntime(), {})
            self.assertTrue(res['ok'])
            self.assertFalse(rec_path.exists())
            self.assertEqual((cooked / 'Startup.upk').read_bytes(), b'new dec17 stock startup')
            self.assertTrue((backup / 'no-decal-body-original.upk').exists())

            # Unknown modified body bytes must still raise and retain the record.
            (cooked / 'Startup.upk').write_bytes(b'unknown modified startup')
            rec_path.write_text(json.dumps({
                'body': 'Startup.upk',
                'originalHash': orig_hash,
                'patchedHash': 'a' * 64,
                'generated': [],
            }), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'body package changed'):
                slot.restore(FakeRuntime(), {})
            self.assertTrue(rec_path.exists())


if __name__ == '__main__':
    unittest.main()
