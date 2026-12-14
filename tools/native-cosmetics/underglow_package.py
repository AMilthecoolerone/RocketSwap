"""Build the staged native underglow backend; no injection or installation.

The existing preview-color function retains its complete nonnegative-input
behavior. Negative inputs are reserved for the new garage editor's RGB/off
commands. New point lights use the engine's existing team FX states.
"""
from dataclasses import dataclass,replace
from pathlib import Path
import json
import struct
import tempfile
import sys
import native_avatar as avatar
from underglow_brightness import normalize_brightness
import probe_underglow_tab as tab
import rl_upk_editor as editor
from underglow_movie import patch_movie

ROOT = Path(__file__).resolve().parents[2]
OFF = -16777217
LIGHT_BRIGHTNESS = 10.0
LIGHT_RADIUS = 220.0
GARAGE_HASH = 'bac838c520986b538978f46c724f123faf3d874965c022cdbbcfcc80dba377d1'


@dataclass
class Code:
    data: bytes
    memory: int
    def __add__(self, other): return Code(self.data+other.data,self.memory+other.memory)


def bytes_code(data): return Code(data,len(data))
def ref(op,index): return Code(bytes((op,))+struct.pack('<i',index),9)
def integer(value): return bytes_code(b'\x1d'+struct.pack('<i',value))
def number(value): return bytes_code(b'\x1e'+struct.pack('<f',value))
def cat(items):
    out=bytes_code(b'')
    for item in items: out+=item
    return out
def call(index,*args): return ref(0x1c,index)+cat(args)+bytes_code(b'\x16')
def native(op,*args):
    # RL's installed Core.Object.Concat_StrStr declares native index 0xF8.
    # Treating 0x70 as concatenation makes its loader read string bytes as an
    # FName and abort package loading (the failed appearance v2 prototype).
    if op == 0x70:
        raise ValueError('Unverified native opcode 0x70; RL string concatenation uses 0xF8')
    return bytes_code(bytes((op,)))+cat(args)+bytes_code(b'\x16')
def context(obj,body,prop=0,flag=0):
    return bytes_code(bytes((0x19,flag)))+obj+Code(struct.pack('<HiB',body.memory,prop,0),11)+body
def value(code): return bytes_code(b'\x5e')+code


class Script:
    def __init__(self): self.code=bytes_code(b'');self.labels={};self.jumps=[]
    def add(self,code): self.code+=code
    def mark(self,label): self.labels[label]=self.code.memory
    def jump(self,label):
        self.jumps.append((len(self.code.data)+1,label))
        self.add(bytes_code(b'\x06\x00\x00'))
    def unless(self,condition,label):
        self.jumps.append((len(self.code.data)+1,label))
        self.add(bytes_code(b'\x07\x00\x00')+condition)
    def finish(self,base=0):
        data=bytearray(self.code.data)
        for at,label in self.jumps:struct.pack_into('<H',data,at,base+self.labels[label])
        return Code(bytes(data),self.code.memory)


def build_changes(p,dedicated_root=False,brightness=100.0):
    # Underglow has been removed; keep stock FXActor_Car_TA and CarPreviewActor_TA intact.
    return {}


def build(source=None,output=None,keys=None,module=None,quiet=False,brightness=100.0,camber=0.0,enabled=True,live_lobby=False,appearance_config=""):
    brightness = normalize_brightness(brightness)
    source=Path(source) if source is not None else tab.SOURCE
    source_hash=avatar.digest(source)
    if source_hash not in tab.SUPPORTED_HASHES:
        raise ValueError('Unsupported Rocket League version. Update RocketSwap before enabling underglow.')
    output=Path(output) if output is not None else ROOT/'diagnostics/native-cosmetics/underglow-editor-probe'
    output.mkdir(parents=True,exist_ok=True)
    keys=Path(keys) if keys is not None else ROOT/'assets/tools/custom-textures/keys.txt'
    module=Path(module) if module is not None else Path(__file__).with_name('NativeUnderGlowStock.abc')
    provider=editor.DecryptionProvider(str(keys))
    with tempfile.TemporaryDirectory(dir=output) as folder:
        folder=Path(folder);plain=folder/'original.upk';editor.unpack_package(str(source),str(plain),provider)
        dedicated_root='--dedicated-root-probe' in sys.argv
        p=editor.parse_decrypted_package(plain)
        if live_lobby:
            from live_appearance import prepare_package
            engine_plain=folder/'engine.plain'
            editor.unpack_package(str(source.parent/'Engine.upk'),str(engine_plain),provider)
            core_plain=folder/'core.plain'
            editor.unpack_package(str(source.parent/'Core.upk'),str(core_plain),provider)
            core_pkg=editor.parse_decrypted_package(core_plain)
            p=prepare_package(p,editor.parse_decrypted_package(engine_plain),core_pkg)
        changes=build_changes(p,dedicated_root,brightness) if (enabled or live_lobby) else {}
        if live_lobby:
            from live_lobby import changes as lobby_changes
            from script_validation import core_operators
            operators=core_operators(core_pkg)
            lobby = lobby_changes(p,operators,appearance_config)
            from live_appearance import runtime_changes
            lobby.update(runtime_changes(p,operators,appearance_config))
            if changes.keys() & lobby.keys():raise ValueError('Lobby and lighting callbacks overlap')
            changes.update(lobby)
        if camber:
            from local_wheel_camber import build_changes as local_camber_changes
            local_changes=local_camber_changes(p,camber)
            if changes.keys() & local_changes.keys():raise ValueError('Wheel and lighting callbacks overlap')
            changes.update(local_changes)
        data=bytearray(p.file_bytes)
        for i,b in changes.items():
            item=p.exports[i-1];item.serial_offset=len(data);item.serial_size=len(b);data+=b
        table=b''.join(editor.serialize_export_entry(x,p.summary) for x in p.exports)
        if len(table)!=p.summary.depends_offset-p.summary.export_offset:raise ValueError('Loader layout changed')
        data[p.summary.export_offset:p.summary.depends_offset]=table
        target=output/'TAGame.upk'
        if live_lobby:
            # Importing the rotation properties grows the header. Recompute
            # garbage_size and last_block_size so the rebuilt header satisfies
            # all three stock DecryptAESBlock invariants:
            #   total_header_size == chunks[0].compressed_offset
            #   total_header_size - garbage_size - name_offset == chunk_table_end
            #   last_block_size == physical_gap % 16
            editor.build_reencrypted_package(source,bytes(data),provider,target)
            from map_merge import _stock_header_layout
            _stock_header_layout(source, target, provider)
        else:
            avatar.write_package(source,target,data,provider)
        check=folder/'check.upk';editor.unpack_package(str(target),str(check),provider)
        start=p.summary.name_offset if live_lobby else 0
        if check.read_bytes()[start:]!=data[start:]:raise ValueError('Backend package roundtrip failed')
        if live_lobby:
            actual=editor.parse_decrypted_package(check).summary
            for field in ('import_count','import_offset','name_count','name_offset','export_count','export_offset','depends_offset'):
                if getattr(actual,field)!=getattr(p.summary,field):raise ValueError('Backend package header mismatch: '+field)
        report=dict(status='native-underglow-backend-and-editor',installed=False,sourceSha256=source_hash,
                    outputSha256=avatar.digest(target),modifiedExports=list(changes),brightness=brightness,
                    validation='decrypted-package-roundtrip',
                    liveValidationReport='diagnostics/native-cosmetics/underglow-live-validation.json',
                    isolatedAssets={p.resolve_object_path(i):i for i in changes if i>=122100 and i<=122141},
                    preservedThumbnailTemplates=[78584,78585],preservedFXClassDefault=dedicated_root)
        report['files']={target.name:dict(original=source_hash,applied=avatar.digest(target))}
        (output/'verification.json').write_text(json.dumps(report,indent=2))
        if not quiet:print(json.dumps(report,indent=2))
        return report


if __name__=='__main__':build()
