from pathlib import Path
import hashlib
import json
import os
import struct
import sys
import tempfile
import unittest

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))
sys.path.insert(0, str(TOOLS_DIR.parent / 'custom-texture-runtime' / 'Backend'))

import developer_bridge as bridge
import live_lobby as lobby

PROBE_DIR = Path(
    r'C:\Users\amilm\.gemini\antigravity\brain\8259dd3c-028e-4e34-bdbb-bdb5382db32b\scratch\tagame_probe'
)


class _DummyEntry:
    def __init__(self, data=b''):
        self.data = data


class _DummyName:
    def __init__(self, name):
        self.name = name


class _SyntheticPackage:
    """Minimal self-contained UPK model for testing live_lobby bytecode without live game files."""

    def __init__(self):
        self._exp_paths = {}
        self._imp_paths = {}
        self.exports = []
        self.imports = []
        self.names = []
        self._name_idx = {}

        for name in ('None', '__MainMenuBG__ChangeNotifyFunc', 'MMBG_Default', *lobby.ARENAS,
                     *lobby.FREEPLAY_ARENAS):
            self._add_name(name)

        fn_body = b'\x00' * 64 + b'\x04\x0b\x4c' + b'\x00' * 13
        # Ensure matching sha256 only if real hash isn't required; stub hashlib in unit tests or match hash:
        self._add_exp('GFxShell_TA.ReplaceHtmlEntities', fn_body)
        self._add_exp('GFxShell_TA.ReplaceHtmlEntities.Text', b'\x00' * 32)
        enum_raw = bytearray(20 + 8 * (1 + len(lobby.ARENAS)))
        struct.pack_into('<i', enum_raw, 16, 1 + len(lobby.ARENAS))
        for idx, arena in enumerate(('MMBG_Default', *lobby.ARENAS)):
            struct.pack_into('<ii', enum_raw, 20 + idx * 8, self._name_idx[arena], 0)
        self._add_exp('_Types_TA.EMainMenuBackground', bytes(enum_raw))

        needed_exports = (
            'UIConfig_TA', 'UIConfig_TA.MainMenuBG', 'UIConfig_TA.__MainMenuBG__ChangeNotify',
            'GameInfo_GFxMenu_TA',
            'GameInfo_GFxMenu_TA.eventOnMainMenuBGChanged',
            '__GameInfo_GFxMenu_TA__eventOnMainMenuBGChanged_0x1',
            'OnlineGame_X',
            'GFxData_Training_TA',
            'GFxData_Training_TA.PlayFreeplayMap',
        )
        for path in needed_exports:
            self._add_exp(path, b'\x00' * 16)

        needed_imports = (
            'Engine.WorldInfo.GetWorldInfo',
            'Engine.WorldInfo.Game',
            'Core.Object.GetSingleton',
            'ProjectX.OnlineGame_X',
            'ProjectX.OnlineGame_X.GetPrimaryPlayer',
            'ProjectX.OnlineGame_X.GetPrimaryPlayer.ReturnValue',
            'ProjectX.OnlinePlayer_X.SetPlayerName',
            'ProjectX.GFxShell_X.DataStore',
            'ProjectX.GFxDataStore_X.CreateObject',
            'ProjectX.GFxDataStore_X.CreateObject.ReturnValue',
        )
        for path in needed_imports:
            self._add_imp(path)

    def _add_name(self, text):
        idx = len(self.names)
        self.names.append(_DummyName(text))
        self._name_idx[text] = idx
        return idx

    def _add_exp(self, path, data):
        idx = len(self.exports) + 1
        self.exports.append(_DummyEntry(data))
        self._exp_paths[idx] = path
        return idx

    def _add_imp(self, path):
        idx = len(self.imports) + 1
        self.imports.append(_DummyEntry())
        self._imp_paths[-idx] = path
        return -idx

    def resolve_object_path(self, idx):
        if idx > 0:
            return self._exp_paths[idx]
        return self._imp_paths[idx]

    def resolve_name(self, ref):
        return self.names[ref.name_index].name

    def object_data(self, entry):
        return entry.data


class FreeplayBytecodeVM:
    """Executes the generated ReplaceHtmlEntities UnrealScript bytecode."""

    def __init__(self, pkg):
        self.pkg = pkg
        self.paths = {i: pkg.resolve_object_path(i) for i in range(1, len(pkg.exports) + 1)}
        self.paths.update({-i: pkg.resolve_object_path(-i) for i in range(1, len(pkg.imports) + 1)})
        self.datastore = object()
        self.training_obj = object()
        self.online_game = object()
        self.primary_player = object()
        self.argument = ''
        self.freeplay_calls = []
        self.set_name_calls = []

    def run(self, code_bytes):
        at = 0
        mem_offsets = {}

        def build_mem_map(data):
            # Track exact byte -> memory offset mapping used by Script.jump / unless.
            # We simply parse statements by file offset OR use mem_offsets matching live_lobby.Code.memory!
            pass

        # Since Script jump targets store memory offsets (pointer op = +4 extra, context +2, else 1:1),
        # scan instructions forward and build mem->byte offset lookup first.
        mem = 0
        pos = 0
        mem_to_byte = {}

        def walk_expr(idx, m):
            mem_to_byte[m] = idx
            op = code_bytes[idx]
            idx += 1
            m += 1
            if op in (0x01, 0x20, 0x2b, 0x2e):
                idx += 4
                m += 8
                if op == 0x2e:
                    idx, m = walk_expr(idx, m)
                return idx, m
            if op in (0x21,):
                return idx + 8, m + 8
            if op == 0x1d:
                return idx + 4, m + 4
            if op == 0x1f:
                end = code_bytes.index(0, idx) + 1
                ln = end - idx
                return end, m + ln
            if op in (0x24,):
                return idx + 1, m + 1
            if op in (0x25, 0x26, 0x27, 0x28, 0x2a, 0x48):
                return idx, m
            if op == 0x38:
                idx += 1  # cast token
                m += 1
                return walk_expr(idx, m)
            if op == 0x0f:
                idx, m = walk_expr(idx, m)
                return walk_expr(idx, m)
            if op == 0x5e:
                return walk_expr(idx, m)
            if op == 0x19:
                idx += 1  # flag
                m += 1
                idx, m = walk_expr(idx, m)  # obj
                idx += 7  # <H mem><i prop><B 0>
                m += 11
                idx, m = walk_expr(idx, m)  # body
                return idx, m
            if op == 0x1b:
                idx += 8  # FNameRef
                m += 8
                while code_bytes[idx] != 0x16:
                    idx, m = walk_expr(idx, m)
                return idx + 1, m + 1
            if op == 0x1c:
                idx += 4
                m += 8
                while code_bytes[idx] != 0x16:
                    idx, m = walk_expr(idx, m)
                return idx + 1, m + 1
            if op in (0x80, 0x9a, 0x9b, 0xcc, 0xce, 0xd0, 0xf8):
                while code_bytes[idx] != 0x16:
                    idx, m = walk_expr(idx, m)
                return idx + 1, m + 1
            if op == 0x42:
                idx += 1 + 4  # flag + delegate i32
                m += 1 + 8
                idx += 8 + 1  # FNameRef(8) + end(1)
                m += 9
                return idx, m
            raise ValueError(f'Unknown opcode in walk: {hex(op)} at {idx - 1}')

        while pos < len(code_bytes):
            mem_to_byte[mem] = pos
            op = code_bytes[pos]
            pos += 1
            mem += 1
            if op == 0x06:
                pos += 2
                mem += 2
            elif op == 0x07:
                pos += 2
                mem += 2
                pos, mem = walk_expr(pos, mem)
            elif op == 0x04:
                pos, mem = walk_expr(pos, mem)
            else:
                pos -= 1
                mem -= 1
                pos, mem = walk_expr(pos, mem)
        mem_to_byte[mem] = pos

        def eval_expr(idx, current_self=None):
            op = code_bytes[idx]
            idx += 1
            if op == 0x01:
                prop_idx = struct.unpack_from('<i', code_bytes, idx)[0]
                path = self.paths[prop_idx]
                val = self.datastore if path == 'ProjectX.GFxShell_X.DataStore' else None
                return val, idx + 4
            if op == 0x20:
                obj_idx = struct.unpack_from('<i', code_bytes, idx)[0]
                return self.paths[obj_idx], idx + 4
            if op == 0x21:
                name_idx, _ = struct.unpack_from('<ii', code_bytes, idx)
                return self.pkg.names[name_idx].name, idx + 8
            if op == 0x2a or op == 0x48:
                return None, idx
            if op == 0x2b:
                param_idx = struct.unpack_from('<i', code_bytes, idx)[0]
                val = self.argument if self.paths[param_idx] == 'GFxShell_TA.ReplaceHtmlEntities.Text' else None
                return val, idx + 4
            if op == 0x2e:
                cls_idx = struct.unpack_from('<i', code_bytes, idx)[0]
                inner, nxt = eval_expr(idx + 4, current_self)
                if self.paths[cls_idx] == 'GFxData_Training_TA' and inner is self.training_obj:
                    return inner, nxt
                return None, nxt
            if op == 0x1d:
                return struct.unpack_from('<i', code_bytes, idx)[0], idx + 4
            if op == 0x1f:
                end = code_bytes.index(0, idx)
                return code_bytes[idx:end].decode('ascii'), end + 1
            if op == 0x5e:
                return eval_expr(idx, current_self)
            if op == 0x19:
                idx += 1
                obj, idx = eval_expr(idx, current_self)
                mem_skip = struct.unpack_from('<H', code_bytes, idx)[0]
                idx += 7  # mem_skip + prop + 0
                if obj is None:
                    # Skip without invoking if context receiver is None (UE3 EX_Context behavior)
                    _, body_end = walk_expr(idx, 0)
                    return None, body_end
                return eval_expr(idx, obj)
            if op == 0x1c:
                fn_idx = struct.unpack_from('<i', code_bytes, idx)[0]
                idx += 4
                args = []
                while code_bytes[idx] != 0x16:
                    v, idx = eval_expr(idx, current_self)
                    args.append(v)
                idx += 1
                fn_path = self.paths[fn_idx]
                if fn_path == 'Core.Object.GetSingleton':
                    return self.online_game if args[0] == 'ProjectX.OnlineGame_X' else None, idx
                if fn_path == 'ProjectX.OnlineGame_X.GetPrimaryPlayer':
                    return self.primary_player, idx
                if fn_path == 'ProjectX.OnlinePlayer_X.SetPlayerName':
                    self.set_name_calls.append(args[0])
                    return None, idx
                if fn_path == 'ProjectX.GFxDataStore_X.CreateObject':
                    if current_self is self.datastore and args[0] == 'GFxData_Training_TA':
                        return self.training_obj, idx
                    return None, idx
                if fn_path == 'GFxData_Training_TA.PlayFreeplayMap':
                    self.freeplay_calls.append((current_self, args[0], args[1]))
                    return None, idx
                return None, idx
            if op == 0x80:
                s, idx = eval_expr(idx, current_self)
                n, idx = eval_expr(idx, current_self)
                assert code_bytes[idx] == 0x16
                return (s or '')[:n], idx + 1
            if op == 0xcc:
                a, idx = eval_expr(idx, current_self)
                b, idx = eval_expr(idx, current_self)
                assert code_bytes[idx] == 0x16
                return a == b, idx + 1
            if op == 0xce:
                a, idx = eval_expr(idx, current_self)
                b, idx = eval_expr(idx, current_self)
                assert code_bytes[idx] == 0x16
                return a is not b, idx + 1
            if op == 0xd0:
                s, idx = eval_expr(idx, current_self)
                i, idx = eval_expr(idx, current_self)
                n, idx = eval_expr(idx, current_self)
                assert code_bytes[idx] == 0x16
                return (s or '')[i:i + n], idx + 1
            raise ValueError(f'Unhandled opcode in VM: {hex(op)}')

        while at < len(code_bytes):
            op = code_bytes[at]
            if op == 0x06:
                target_mem = struct.unpack_from('<H', code_bytes, at + 1)[0]
                at = mem_to_byte[target_mem]
                continue
            if op == 0x07:
                target_mem = struct.unpack_from('<H', code_bytes, at + 1)[0]
                cond, nxt = eval_expr(at + 3)
                at = nxt if cond else mem_to_byte[target_mem]
                continue
            if op == 0x04:
                val, _ = eval_expr(at + 1)
                return ('return', val)
            _, at = eval_expr(at)
        return ('stock', None)


class WorkshopLaunchBridgeTests(unittest.TestCase):
    def test_workshop_launch_wire_valid_dedupe_and_status(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            profiles = root / 'Profiles'
            profiles.mkdir()
            req_path = profiles / 'workshop-launch-request.json'
            status_path = profiles / 'workshop-launch-status.json'

            delivered = set()
            now_ms = int(__import__('time').time() * 1000)
            req_path.write_text(
                json.dumps({'nonce': '987654', 'map': 'Labs_Underpass_P', 'requestedAtMs': now_ms}),
                encoding='utf-8',
            )
            self.assertEqual(bridge.workshop_launch_wire(root, delivered), '987654\tLabs_Underpass_P')
            self.assertFalse(req_path.exists())
            self.assertTrue(status_path.is_file())
            status_doc = json.loads(status_path.read_text(encoding='utf-8'))
            self.assertEqual(status_doc['nonce'], '987654')
            self.assertEqual(status_doc['map'], 'Labs_Underpass_P')
            self.assertGreater(status_doc['deliveredAtMs'], 0)

            # Replaying same nonce is ignored.
            req_path.write_text(
                json.dumps({'nonce': '987654', 'map': 'Labs_Underpass_P', 'requestedAtMs': now_ms}),
                encoding='utf-8',
            )
            self.assertEqual(bridge.workshop_launch_wire(root, delivered), '')

    def test_workshop_launch_wire_rejects_invalid_and_stale(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            profiles = root / 'Profiles'
            profiles.mkdir()
            req_path = profiles / 'workshop-launch-request.json'
            now_ms = int(__import__('time').time() * 1000)

            for bad_payload in (
                {'nonce': 'abc', 'map': 'Labs_Underpass_P', 'requestedAtMs': now_ms},
                {'nonce': '11', 'map': 'Labs_Cosmic_P', 'requestedAtMs': now_ms},
                {'nonce': '12', 'map': '../Labs_Underpass_P', 'requestedAtMs': now_ms},
                {'nonce': '13', 'map': 'Labs_Underpass_P', 'requestedAtMs': now_ms - 60000},
            ):
                req_path.write_text(json.dumps(bad_payload), encoding='utf-8')
                self.assertEqual(bridge.workshop_launch_wire(root, set()), '')

    def test_developer_title_actionscript_contains_rsfreeplay1_handler(self):
        source = (TOOLS_DIR / 'DeveloperTitle.as').read_text(encoding='utf-8')
        self.assertIn('private static var lastFreeplayNonce:String = "";', source)
        self.assertIn('body.indexOf("RSFREEPLAY1\\t")==0', source)
        self.assertIn('"RocketSwap.Freeplay.v1:"+fpParts[1]', source)

    def test_freeplay_bytecode_executes_and_guards_null_state(self):
        pkg = _SyntheticPackage()
        orig_hash = lobby.FUNCTION_HASH
        lobby.FUNCTION_HASH = hashlib.sha256(pkg.exports[0].data).hexdigest()
        try:
            _, _, script = lobby.build_command_script(pkg)
        finally:
            lobby.FUNCTION_HASH = orig_hash
        code = script.finish(0)

        vm = FreeplayBytecodeVM(pkg)
        vm.argument = 'RocketSwap.Freeplay.v1:probe'
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Freeplay.v1:'))
        self.assertEqual(vm.freeplay_calls, [])

        vm.argument = 'RocketSwap.Freeplay.v1:Labs_Underpass_P'
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Freeplay.v1:ok:Labs_Underpass_P'))
        self.assertEqual(len(vm.freeplay_calls), 1)
        self.assertIs(vm.freeplay_calls[0][0], vm.training_obj)
        self.assertEqual(vm.freeplay_calls[0][1:], ('Labs_Underpass_P', 0))

        vm.argument = 'RocketSwap.Freeplay.v1:Labs_Utopia_P'
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Freeplay.v1:ok:Labs_Utopia_P'))
        self.assertEqual(vm.freeplay_calls[-1][1:], ('Labs_Utopia_P', 0))

        vm.argument = 'RocketSwap.Freeplay.v1:UnknownArena'
        self.assertEqual(vm.run(code.data), ('stock', None))
        self.assertEqual(len(vm.freeplay_calls), 2)

        vm.datastore = None
        vm.argument = 'RocketSwap.Freeplay.v1:Labs_Underpass_P'
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Freeplay.v1:unavailable'))

        vm.datastore = object()
        vm.training_obj = None
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Freeplay.v1:unavailable'))

        # Existing name spoof and stock passthrough still intact.
        vm.argument = 'RocketSwap.Name.v1:Tester'
        self.assertEqual(vm.run(code.data), ('return', 'RocketSwap.Name.v1:ok'))
        self.assertEqual(vm.set_name_calls, ['Tester'])
        vm.argument = 'Normal &amp; HTML'
        self.assertEqual(vm.run(code.data), ('stock', None))

    def test_real_upk_script_validation_when_probe_present(self):
        tagame_path = PROBE_DIR / 'TAGame.dec.upk'
        core_path = PROBE_DIR / 'Core.plain'
        if not (tagame_path.is_file() and core_path.is_file()):
            self.skipTest('Unpacked UPK probe fixtures not present on this machine')
        import rl_upk_editor as editor
        import script_validation as sv

        pkg = editor.parse_decrypted_package(tagame_path)
        ops = sv.core_operators(editor.parse_decrypted_package(core_path))
        _, _, script = lobby.build_command_script(pkg)
        sv.validate(script.finish(0), pkg, ops)


if __name__ == '__main__':
    unittest.main()
