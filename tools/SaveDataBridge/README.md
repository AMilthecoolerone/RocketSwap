# RocketSwap SaveData Bridge

Adds client-only catalog products to a Rocket League `DBE_Production` save.
The game must be closed before applying a change. Every live write creates a
timestamped copy under `RocketSwap Backups` next to the selected save.

Preview and verify without touching the live save:

```powershell
python spawn_item.py --product-id 3224 --paint "Titanium White"
```

Apply to the newest Epic/Steam save:

```powershell
python spawn_item.py --product-id 3224 --paint "Sky Blue" --apply
```

Paints accept names, `TW`, or numeric paint IDs 0 through 18.

Spawn a catalogue player title while Rocket League is closed:

```powershell
python spawn_item.py --product-id 3036 --title-id CRL_Analyst --apply
```

The title is written with its `TitleId` attribute and registered for local
inventory delivery when RocketSwap launches the game. Paint IDs 14 through 18
are available only for supported items. Glow paint IDs are not offered.

Native spawning queues stable IDs in `spawned-local-products.json`. New offline
selections have `DeliveryPending: true`; they are delivered automatically through
the authenticated HTTP reward inbox when the game connects. Only a successful
game acknowledgement clears that flag. Missing acknowledgements retry the same
IDs, and a rejected delivery remains queued for a later connection.

RocketSwap launch calls `--prepare-session` while the game is closed. Confirmed
selections and their paint/title attributes are cached in the active profile's
base and rotating saves for preset recovery. Pending rewards are excluded so
the game does not classify them as existing items and suppress the NEW ITEM
reveal. Every changed cache is verified and backed up. The inbox also replays
registered selections on each new game/session capability, since the official
startup inventory can replace a prepared cache. Already acknowledged instances
are deduplicated within that connection.

`--restore-session` and the parent-exit watcher remove only recorded local
instances and their equipment/notification references. Selections are retained;
the live relay continues to supply them during server inventory refreshes.
Tests cover a full cleanup/prepare/cleanup cycle, stable IDs, no duplicate objects
on repeated launches, rotating caches and unchanged real inventory/progress.

Inventory preparation and cleanup preserve each save's original modification
time. Rotating save snapshots must retain their order: promoting an older cache
can make recently changed settings and presets appear to revert. The regression
tests retain different preset/settings values across repeated cleanup/launch
cycles and check the exact nanosecond timestamps, including the frozen helper.
