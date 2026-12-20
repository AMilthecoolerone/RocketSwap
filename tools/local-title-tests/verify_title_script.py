"""Decode the actual packaged scoreboard correction independently of its builder."""
import struct
import sys
from dataclasses import replace
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'CarColorsRuntime'))
import rl_upk_editor as editor
original = editor.parse_decrypted_package(Path(sys.argv[1]))
_, patched, _, _, _ = editor.resolve_input_package(Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]))
assert original.names == patched.names and original.imports == patched.imports
assert len(original.exports) == len(patched.exports)
changed = []
for index, (old_export, new_export) in enumerate(zip(original.exports, patched.exports)):
    path = patched.resolve_object_path(index + 1)
    if original.object_data(old_export) != patched.object_data(new_export):
        changed.append(path)
    if path in ('GFxData_PRI_TA.SetPlayerTitle', 'Car_TA.UpdateTeamLoadout', 'PRI_TA.ValidateReplicatedLoadout'):
        assert replace(new_export, serial_size=old_export.serial_size, serial_offset=old_export.serial_offset) == old_export
    else:
        assert old_export == new_export, path
assert set(changed) == {'GFxData_PRI_TA.SetPlayerTitle', 'Car_TA.UpdateTeamLoadout', 'PRI_TA.ValidateReplicatedLoadout'}, changed
# Owned-item restore: only the server/local ID comparison changes, from
# NotEqual_IntInt (0x9b) to Or_IntInt (0x9e); sizes, branches and skips stay.
restore = next(i for i in range(len(patched.exports)) if patched.resolve_object_path(i+1) == 'PRI_TA.ValidateReplicatedLoadout')
old_restore = original.object_data(original.exports[restore])
new_restore = patched.object_data(patched.exports[restore])
assert len(old_restore) == len(new_restore) == 775
diff = [i for i in range(len(old_restore)) if old_restore[i] != new_restore[i]]
assert diff == [48 + 371] and old_restore[48 + 371] == 0x9b and new_restore[48 + 371] == 0x9e, diff
# The byte is the first operand of the restore guard's second AndAnd term.
assert new_restore[48 + 354:48 + 371].hex() == '073f04828282ce2be2e100002a16186800'
assert patched.exports[restore].serial_offset >= max(e.serial_offset + e.serial_size for e in original.exports)
idx = next(i for i in range(len(patched.exports)) if patched.resolve_object_path(i+1) == 'GFxData_PRI_TA.SetPlayerTitle')
old, raw = original.object_data(original.exports[idx]), patched.object_data(patched.exports[idx])
memory_size, disk_size = struct.unpack_from('<ii', raw, 40)
old_memory, old_disk = struct.unpack_from('<ii', old, 40)
prefix_size = disk_size - old_disk
assert raw[:40] == old[:40] and raw[48 + disk_size:] == old[48 + old_disk:]
prefix = raw[48:48 + prefix_size]
moved = bytearray(raw[48 + prefix_size:48 + disk_size])
memory_delta = memory_size - old_memory
for disk_offset, memory_target in [(59,171),(149,351),(223,452)]:
    assert moved[disk_offset] == 7
    assert struct.unpack_from('<H', moved, disk_offset+1)[0] == memory_target + memory_delta
    struct.pack_into('<H', moved, disk_offset+1, memory_target)
assert bytes(moved) == old[48:48+old_disk], 'Original rendering/anonymization/stat title logic changed'
# Both cosmetic corrections use appended storage; unrelated exports stay put.
assert patched.exports[idx].serial_offset >= max(e.serial_offset + e.serial_size for e in original.exports)
pos = mem = 0
nodes = {}
def take(n):
    global pos, mem
    value = prefix[pos:pos+n]
    assert len(value) == n
    pos += n; mem += n
    return value
def ref():
    global mem
    index = struct.unpack('<i',take(4))[0]; mem += 4
    return patched.resolve_object_path(index)
def expr():
    op = take(1)[0]
    if op == 0x1c:
        name = ref(); args = []
        while prefix[pos] != 0x16: args.append(expr())
        take(1); return ('call',name,args)
    if op == 1: return ('field',ref())
    if op == 0x2b: return ('local',ref())
    if op == 0x2d: return ('bool',expr())
    if op == 0x2e: return ('cast',ref(),expr())
    if op == 0x5e:
        assert take(2) == b'\x19\x00'
        obj=expr(); skip=struct.unpack('<H',take(2))[0]; prop=ref(); assert take(1) == b'\x00'
        start=mem; inner=expr(); assert mem-start == skip
        return ('context',obj,prop,inner)
    if op == 0xce:
        left,right=expr(),expr(); assert take(1) == b'\x16'; return ('ne',left,right)
    if op == 0x2a: return ('none',)
    if op == 0x0f: return ('assign',expr(),expr())
    raise AssertionError(('unexpected expression',hex(op),pos))
while pos < len(prefix):
    start = mem
    if prefix[pos] == 7:
        take(1); destination=struct.unpack('<H',take(2))[0]; node=('guard',destination,expr())
    else: node=expr()
    nodes[start]=(mem,node)
assert mem == memory_delta
assert [node[0] for _,node in nodes.values()] == ['guard','guard','assign']
assert all(node[1] == memory_delta for _,node in nodes.values() if node[0] == 'guard')

def execute(local, selected, incoming, has_shell=True, has_profile=True, has_loadout=True):
    profile = {'Profile_TA.LoadoutSave': {'ProfileLoadoutSave_TA.PlayerTitle': selected} if has_loadout else None} if has_profile else None
    shell = {'profile':profile} if has_shell else None
    row = {'GFxData_PRI_TA.bLocalPlayer':local,'ProjectX.GFxDataRow_X.Shell':shell}
    values = {'GFxData_PRI_TA.SetPlayerTitle.TitleId':incoming}
    calls=[]
    def evaluate(node, context=row):
        kind=node[0]
        if kind == 'none': return None
        if kind == 'field': return context.get(node[1]) if context is not None else None
        if kind == 'local': return values[node[1]]
        if kind == 'bool': return bool(evaluate(node[1], context))
        if kind == 'cast':
            assert node[1] == 'GFxShell_TA'; return evaluate(node[2],context)
        if kind == 'context':
            obj=evaluate(node[1],context)
            return evaluate(node[3],obj) if obj is not None else None
        if kind == 'ne': return evaluate(node[1],context) != evaluate(node[2],context)
        if kind == 'call':
            assert node[1] == 'GFxShell_TA.GetProfile' and not node[2]
            calls.append(node[1]); return context['profile']
        if kind == 'assign':
            assert node[1] == ('local','GFxData_PRI_TA.SetPlayerTitle.TitleId')
            values[node[1][1]] = evaluate(node[2],context); return None
        raise AssertionError(kind)
    pc=0
    while pc < memory_delta:
        next_pc,node=nodes[pc]
        if node[0] == 'guard': pc=next_pc if evaluate(node[2]) else node[1]
        else: evaluate(node); pc=next_pc
    assert pc == memory_delta, 'Did not enter original renderer at its instruction boundary'
    result=values['GFxData_PRI_TA.SetPlayerTitle.TitleId']
    assert result == (selected if local and has_shell and has_profile and has_loadout else incoming)
    if not local: assert not calls, 'Opponent read the local profile'
for local in [False,True]:
    for shell in [False,True]:
        for profile in [False,True]:
            for loadout in [False,True]:
                for selected in ['', 'None', 'FirstRocketeer', 'Moderator', 'SeasonX_GC']:
                    for incoming in ['', 'None', 'RealOpponentTitle']:
                        execute(local, selected, incoming, shell, profile, loadout)
# Simulate refreshes overwriting the incoming value after goals, rejoins and UI reopening.
for selected in ['FirstRocketeer', 'Moderator', 'None'] * 4:
    for incoming in ['', 'None', 'ServerFallback']:
        execute(True, selected, incoming)
print('PASS: owned-item restore changes only its server/local ID comparison (NotEqual_IntInt -> Or_IntInt).')
print('PASS: only scoreboard setter, local paint restoration and owned-item restore changed; native PRI functions, other exports, tables and rendering/privacy/style logic preserved.')
print('PASS: loaded branch/context offsets; local/opponent, missing-shell/profile/loadout, cleared/changed titles and repeated empty-server refreshes.')
