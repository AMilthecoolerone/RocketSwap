# Item paintability data

paintability.json contains ProductID-to-paintable flags extracted from
https://github.com/rocketleagueapi/items at commit
cd8fb359f112c3474a7057243d9d633f3ce9d650 (src/parsed/products.json).
The upstream license is included as paintability-LICENSE.txt.
Only the data is used; no upstream executable code is linked.

The November 6, 2026 refresh validates item-level flags from the owner-supplied
CodeRed ProductDump.json, retaining historical entries absent from that dump.
No paintability flags changed from the November 2 refresh.
The original upstream license remains included. Product IDs, names, package
references and title data come from the same supplied game dumps.

Unknown products default to unpainted. Do not infer paintability from a slot,
rarity, name, or another product with the same display name. New entries should
only be added after checking item-level paint support. Cosmological (11330)
is explicitly non-paintable, as confirmed by the project owner.
