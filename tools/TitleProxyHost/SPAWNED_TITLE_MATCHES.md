# Spawned titles on the online scoreboard

Reference comparison: the 4.0 copy in
`Documents/GitHub/RocketSwap-Share/ROCKETSWAP 4.0` restores local product 3036
through `ProductsConfig.ProhibitedProducts/bShowForOwningClient`. These rules
remain in the current proxy. Its `ScoreboardRenderer.as` is identical to the
current renderer. There is no PRI title-name patch in 4.0.

Two prior PRI-based changes failed the user's live-match test. The client's
scoreboard has a separate path: `GFxData_PRI_TA.SetPRI` identifies the local row
through `HandleReceivedLocalPRI`, subscribes to title changes, and calls
`HandleTitleChanged`. That handler passes the replicated `PRI.Title` to
`SetPlayerTitle`. Owner/profile change callbacks also call that same setter.
A correction in `PRI.UpdateTitle` therefore does not cover every UI refresh.

The new correction is a guarded prefix in `GFxData_PRI_TA.SetPlayerTitle`.
For a row whose `bLocalPlayer` is true, with a valid shell/profile/loadout save,
it replaces the incoming `TitleId` argument with the shell profile's current
`ProfileLoadoutSave_TA.PlayerTitle`. That is the field written by the title picker.
The original setter then performs its normal anonymization check, catalog lookup,
stat-title formatting, color/glow assignment and XPTitle update. Opponent rows
never read the local profile. Missing profiles retain the incoming title; clearing
or changing the equipped title is observed on the next setter call.

Both prior PRI changes are restored to their supported original scripts. Only the
scoreboard setter export changes. The extended function is appended to the last
logical chunk and that export's size/offset are updated. Other export offsets,
serialized object data, names and imports remain intact. Absolute original branch
targets move by the prefix's loaded size; relative context/short-circuit skips do
not change. Object references use four bytes on disk and eight after loading.
Complete original compression blocks remain byte-for-byte intact; only the partial
tail/new appended data is compressed. The original chunk-table width, reserved
records, encryption and header gap are retained.

The existing hidden title-session transaction owns this change. Repeated launch
preparation is idempotent. Exact supported-script checks reject unknown layouts
before commit. Launch verification checks the installed package hash and complete
correction. Ordinary session cleanup restores the saved original package.

Validation: `tools/local-title-tests` applies the correction to real copied
packages, migrates previous patches and checks repeat preparation. The independent
Python reader checks every export and decodes the prefix's loaded branch/context
offsets. It exercises local/opponent, missing shell/profile/loadout, cleared and
changed titles and repeated empty-server refreshes; it also verifies the entire
original renderer body is unchanged apart from branch relocation. The painted
suite covers Affluenter/Sparkles coexistence, session rebuilds, conflict refusal and
exact original restoration. Packaged helper and repair-archive checks are required
for release. Offline validation does not establish live online-match visibility.

The relay's self-scoped title-list support and TitleId duplication rules remain.
Pending live rewards stay out of concurrent inventory replay until acknowledged.
Pre-launch title RevealPending behavior, stable instance IDs and save timestamp
preservation are unchanged by this scoreboard correction.
