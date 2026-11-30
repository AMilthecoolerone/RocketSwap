# RocketSwap v2.5.1

Offline Spawning & Launch Recovery Update - Unreleased. Changes from v2.5.0.

- Fixed save discovery on shared PCs: Launcher context and compatible-save validation now guide automatic detection, with the active Steam account used when available. Unsupported unrelated saves stay untouched, including future-dated older snapshots.
- Added bounded save validation and distinct save/recovery messages. Recovery records the exact files and local item ownership before writing, retains backups when a required save is unavailable, and keeps the original launch failure alongside cleanup details.
- Fixed local Epic display-helper startup when an encrypted certificate identity remains without its ownership marker, preserving the orphan for recovery and creating a fresh owned identity through the normal trust flow.
- Added a saved 0-200% underglow brightness slider in Miscellaneous. 100% keeps the previous brightness; changes apply to garage and match lighting on the next launch, and toggling underglow preserves the chosen value.
- Reworked items queued while Rocket League is closed to deliver automatically through the acknowledged local reward inbox after launching, using the same saved item IDs. Pending rewards are kept out of save pre-insertion and inventory refreshes until acknowledged so they can reach the NEW ITEM reveal.
- Improved queued-item replay with batched delivery, retries, same-session duplicate prevention, and restoration after a new game session or connection. Rejected or unacknowledged pending rewards retain their IDs for retry.
- Fixed repeated swap cleanup failing against an inactive journal's old baseline after a lower underglow or color layer had already been restored. Active recovery still verifies its original backup and preserves unrecognized external changes.
- Skipped unnecessary Alpha Boost color-helper startup when no color-recovery record exists. Pending recovery remains mandatory and keeps its records if its helper is unavailable.
- Corrected game-folder detection for nested Epic and Steam installations, preparation for the selected launcher, manual-folder fallback, and folder paths containing non-ASCII characters. Missing game folders are rejected before package preparation.
- Added menu banner and preset-bridge compatibility for the newer supported game-menu revision, including native profile-picture preparation and restoration of that revision's exact original menu.
- Replaced several generic RS-E01 failures with specific guidance for helper startup, Windows Application Control, missing files, recovery verification, and incompatible decal packs. Menu appearance warnings now distinguish unsupported game revisions from missing assets, backup, cleanup, and file-access failures.
- Added focused regression coverage for offline rewards, stable IDs, rotating saves, recovery ownership, game-folder selection, public error privacy, menu revisions, and underglow brightness. Targeted in-game QA is still required for affected users' launch/recovery cases, offline item reveals, and visual brightness.

# RocketSwap v2.4.1

Role Styles & Guest Access Update — October 5, 2026. This release only changed
account features that were removed in 2.6.7.

# RocketSwap v2.4.0

Changes from v2.3.2.

## Added

- **Custom quick chats:** create your own messages for global or team chat, with keyboard and controller shortcuts.
- **Custom sounds:** import MP3 clips for flip resets, the Standard goal explosion, and crossbar hits, with clip previews and options to restore the original sounds.
- **Donate page:** a dedicated place to support RocketSwap and view supporter information.
- **Donation reminders:** the first eligible use of v2.4.0, including after upgrading from v2.3.2, shows a reminder with Donate and Close buttons. A clear 10-second countdown runs before Close becomes available. Reminders repeat every 7–14 days. Donations remain optional.
- **Lobby arena selection:** choose from 10 supported lobby backgrounds, or return to the game default. Restart Rocket League through RocketSwap to apply your selection.
- **Paint appearance:** Gold, Rose Gold, White Gold, Onyx, and Platinum appear alongside the existing paints in one picker for compatible spawned items.
- **Player Platforms overlay:** show PC, PlayStation, Xbox, and Nintendo Switch icons beside scoreboard ranks.
- **Animated page backgrounds:** optional Constellation and Starfield backgrounds in Settings.

## Improved

- Refreshed Equip Items and item-swap layouts with more consistent controls, clearer item reviews, and better scrolling.
- Expanded presets with export, import previews, and a searchable saved-preset library for spawned items and item swaps.
- Improved title management with clearer Swap and Spawn actions, searchable title swaps, and a Revert all option.
- Reworked the Camera page with grouped range cards, a compact enable control, and clearer instructions for applying changes.
- Added Heroic launcher artwork and clearer launcher availability labels.
- Updated several navigation icons, including Donate, Presets, Miscellaneous, and notifications.
- Improved repair feedback and added **Settings → Fix items and titles → Fix connection** for item/title connection failures, including “items and titles were skipped.” Close Rocket League before using it.
- Improved **Fix overlays** and added Revert to restore the previous packet rate while preserving other game settings.
- Improved the MMR Tracker with separate session changes, wins, losses, and streaks for each ranked playlist.
- Refreshed the dashboard and published-update views, and added a persistent banner when a newer version is available.

## Fixed

- Improved restoration of locally spawned items after restarting or reconnecting, with stable item IDs, fewer duplicate entries, and recovery from interrupted inventory writes.
- Fixed custom decal texture handling for texture formats, mip levels, and transparency. Invalid artwork is rejected, and original decal redirects are restored correctly.
- Made the Discord main-menu advertisement temporary, with restoration after RocketSwap game sessions and recovery from failed or interrupted launches.
- Fixed registered painted bodies, including Octane, losing their paint during loadout refreshes.

## Defaults

- **All gameplay overlays now default to off** on fresh installations or when no saved overlay settings exist: MMR Tracker, Ball Speed, Magic Rank, Scoreboard MMR, and Player Platforms.
- Existing saved settings are preserved when updating. FPS and input overlays, tracking, custom quick chats and sounds, and other optional feature switches remain off until enabled.
