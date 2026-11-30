RocketSwap Garage presets
=========================

Preset codes create real saved Garage slots by default. Choosing an existing
numbered slot requires explicit replacement confirmation. The selected in-game
car stays selected; the old launch auto-equip marker is no longer applied.

The Preset codes tab supports RS1/RS2 and copied BakkesMod v2/v3/v4 codes.
Omitted optional community-code items (including decal, antenna and topper)
clear to None. Missing required body/wheels/boost/finishes and colors without an
override inherit from the saved car at preview time. Close Rocket League before
saving a slot, then launch through RocketSwap
and select it in the Garage. Export reads the chosen slot's last saved state.

The helper reuses real or registered item variants, stages every rotating save,
verifies full backups and commits under revision/time checks with a pending
recovery journal. Other presets, current selection and progression are retained.
An explicit import also invalidates remembered local-item replay for only the
target loadouts. The replay ledger and its backup belong in the import journal;
otherwise a fingerprint-matching empty replacement can resurrect an old decal.

TeamPaint requires explicit UE3 encoding: TeamColorID, CustomColorID and Team are
ByteProperty with reported size 1; TeamFinishID and CustomFinishID are IntProperty.
The outer StructProperty size excludes the encoded LoadoutTeamPaint type name.
Do not roundtrip this struct with the generic dict serializer: it loses byte
tags and reports the wrong struct size. Tests must check the wire format in
addition to parsed values. Missing default fields are valid and must be added
using the game's correct types when saving a design.

Colors reuse existing matching entries before adding a row. Stock overrides and
existing custom rows stay intact. Saved color IDs must fit a byte, even though
the editor permits up to 32 custom palette rows. Reject unreachable colors
before making any persistent changes.

Tests: test_game_preset_slots.py uses disposable synthetic saves matching the
game's property layout. test_frozen_game_slots.py verifies the actual packaged
CLI and paint wire format. The older test_car_preset.py suite requires the
optional preview-natural.save fixture. Never write to a user's active save as
part of automated validation.

See validation/GARAGE-PRESET-SLOTS-2026-10-24.md and
validation/PRESET-PAINT-FIX-2026-10-24.md at the workspace root for evidence,
compatibility limits and local package details.
