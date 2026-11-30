# Native post-match automation

Misc > Instant Suite is an independent implementation of the core behavior
described at https://bakkesplugins.com/plugin/14. It does not load BakkesMod or
the plugin. It uses the game's existing Scaleform API for matchmaking,
Freeplay, and returning to the main menu.

The master switch defaults off. Settings persist under
`%LOCALAPPDATA%/RocketSwapRS/Profiles/instant-suite.json`; changes apply on the
next launch through RocketSwap. Auto-queue captures the match's numeric playlist
while it is active, resolving nonnumeric keys/names through the native playlist
table. If no unique ID is available, it uses StartMatchmaking(-1), the game's
own previous-selection sentinel, instead of guessing or dropping requeue.
The action, delay (0–30 seconds), Freeplay arena, casual inclusion, and private
match inclusion are independent settings. Private matches do not auto-queue.
Tournaments, LAN, replays, training, party followers, and trading are skipped.
There is no automated chat or AutoGG integration.

The controller must observe an active match before it can act. It waits for
both match completion and the game's leave-penalty flag to clear, acts once,
cancels on a changed server, and preserves existing matchmaking.
It polls at 200 ms while the game's Scaleform timers are running.

The version 2 implementation prepared files successfully but never logged a
controller start in the user's game. The imported UI did not execute the extra
eager initializer, so those offline package checks were insufficient.

Version 3 registers a lazy controller in the shell and Startup shared libraries,
then calls it from avatar, scoreboard, and task-bar lifecycle methods. The first
two are already exercised by the native title UI in the user's game logs.
The class uses one namespace and an idempotent start method within each VM
domain. Stock callback instructions are retained; only the added startup call
is protected by a new exception handler. Every unrelated method remains exact.
The existing package preparation, content cache, verified backup, and recovery
watcher own the reversible edits. Disabled mode inserts no controller. The
runtime logs `RocketSwapInstant: started-v4` and non-identifying state changes
so live initialization and eligibility can be checked independently.

Live version 3 initialization and automatic post-match Freeplay were confirmed
by the user and the game log. The same log recorded "queue-skipped: missing
playlist": the old code cast the postgame UI PlaylistId to a number and skipped
the request if that failed. Version 4 retains the mode before postgame clears
it, resolves native keys/names, and supports the native previous-selection
fallback. Freeplay/main-menu travel is requested first, then matchmaking is
submitted synchronously with the captured online match before UI unload. The
native matchmaking request is game-owned and is not tied to the old UI timer.

Validation: compiled AS3, controller behavior against mocked native API data,
C++ settings contracts, and frozen-helper preparation/cache/settings changes/
disable/restoration against copies of the current game package. Package
composition with portraits is checked as well. These
offline checks do not prove live matchmaking. Version 4 requeue after Freeplay
still needs a completed-match test; the Misc control labels it experimental.

Version 5 removes arena choices and always uses the last Freeplay arena. The
compact UI keeps the master switch, queue, action, delay and match filters.
While the v5 runtime is loaded, it requests settings through the existing
verified game-owned loopback transport every 500 ms. The RSINSTANT request has
a distinct RSINS1 response; normal developer-roster responses are unchanged.
Fresh-response timestamps prevent stale settings from authorizing an action.
Off clears pending actions; it does not cancel a search already requested.
One launch with this runtime is required. Live game verification remains pending.

Local-only wheel camber remains unresolved. The static body animation edit
has no per-owner condition, so it affects every instance of that body. The
existing body namespace separation isolates assets between body packages, not
between players. A per-car ownership-aware animation implementation is needed.
