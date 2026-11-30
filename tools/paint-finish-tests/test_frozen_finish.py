"""Run the packaged helper on isolated game files, including failure recovery."""
from pathlib import Path
import hashlib,json,shutil,struct,subprocess,sys,tempfile
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/CarColorsRuntime'))
import rl_upk_editor as e
helper=Path(sys.argv[1]).resolve();source=Path(sys.argv[2]).resolve()
keys=ROOT/'assets/tools/custom-textures/keys.txt'
digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
original=digest(source)
with tempfile.TemporaryDirectory(prefix='finish-recovery-',dir=ROOT/'diagnostics') as name:
 folder=Path(name);cooked=folder/'game/TAGame/CookedPCConsole';cooked.mkdir(parents=True)
 target=cooked/'TAGame.upk';shutil.copy2(source,target);state=folder/'state'
 def run(operation,success=True):
  result=subprocess.run([str(helper),operation,'--cooked',str(cooked),'--data-root',str(state)],capture_output=True,text=True,timeout=120)
  assert (result.returncode==0)==success,result.stdout+result.stderr
  return result
 run('prepare-local-titles');run('verify-local-titles')
 prepared=digest(target);assert prepared!=original
 run('prepare-local-titles');assert digest(target)==prepared,'Repeated preparation changed the package'
 subprocess.run([sys.executable,str(ROOT/'tools/paint-finish-tests/verify_respawn.py'),
  str(ROOT/'diagnostics/native-cosmetics/TAGame_decrypted.upk'),str(target),str(folder/'inspect'),str(ROOT/'assets/tools/custom-textures')],check=True)
 run('restore-all');assert digest(target)==original,'Restoration did not return the original file'
 # Corrupt only the supported function's declared size in the encrypted table.
 provider=e.DecryptionProvider(str(keys));summary,meta,encrypted,key=e.find_valid_key(source,provider)
 plain=e.DecryptionProvider.decrypt_ecb(key,encrypted)
 package=e.parse_decrypted_package(ROOT/'diagnostics/native-cosmetics/TAGame_decrypted.upk')
 index=next(i for i in range(len(package.exports)) if package.resolve_object_path(i+1)=='Car_TA.UpdateTeamLoadout')
 offset=e.get_export_entry_offsets(package)[index]-summary.name_offset
 header=bytearray(plain);struct.pack_into('<i',header,offset+32,package.exports[index].serial_size+1)
 fault=bytearray(source.read_bytes());fault[summary.name_offset:summary.name_offset+len(header)]=e.DecryptionProvider.encrypt_ecb(key,bytes(header))
 target.write_bytes(fault);before=digest(target);state=folder/'unsupported-state'
 failed=run('prepare-local-titles',False)
 assert 'paint-finish initializer is unsupported' in failed.stdout+failed.stderr
 assert digest(target)==before,'Unsupported input was changed'
 print('PASS: frozen helper prepares and verifies both cosmetics, is idempotent, restores exact original bytes, and refuses an unsupported paint function without changing it.')
assert digest(source)==original,'Installed game file changed during an isolated test'
print('PASS: installed game files were unchanged.')
