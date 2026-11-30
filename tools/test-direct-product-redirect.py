"""Check a disposable painted-decal redirect's actual ProductAsset record.

Usage: python tools/test-direct-product-redirect.py FIXTURE_ROOT WORK_DIR PRISTINE_TARGET
"""
import hashlib
from pathlib import Path
import sys

repo = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(repo / 'tools/custom-texture-runtime/Backend'))
import rocketswap_custom_texture_injector as r
import rl_upk_editor as upk

fixture, work, pristine = map(Path, sys.argv[1:])
cooked = fixture / 'CookedPCConsole'
_, package, *_ = r.resolve_with_optional_keys(cooked / 'TAGame.upk', work, repo / 'assets/tools/swapper/keys.txt')
target = next(e for e in package.exports if package.export_class_name(e) == 'Product_TA' and package.resolve_name(e.object_name).lower() == 'skin_grain_lightning')
props = upk.parse_serialized_properties(package, target, None)
values = {p.name: p.value for p in props}
assert values['AssetPackageName'].lower() == 'skin_bartees', values
assert values['AssetPath'].lower() == 'skin_bartees.skin_bartees', values
assert hashlib.sha256((cooked / 'skin_grain_lightning_SF.upk').read_bytes()).digest() == hashlib.sha256(pristine.read_bytes()).digest(), 'Original target package was replaced'
print('PASS: Lightning ProductAsset points to Affluenter; original Lightning package is unchanged.')
