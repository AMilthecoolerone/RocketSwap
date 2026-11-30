# Private-match UDP diagnostic

This tool records only the UDP flow whose IP and port Rocket League identifies
as the private match `GameURL`. It does not redirect, modify, replay, or inject
packets.

## Run

1. Start this while Rocket League is in the lobby, before joining. A new join is
   required because the initial replicated loadout is the primary target.
2. Double-click `Start Match UDP Diagnostic.cmd`.
3. Accept the administrator prompt required by Windows Packet Monitor.
4. Launch Rocket League and join a private match.
5. The capture starts automatically when the new private-match `GameURL` is
   assigned and saves itself after 45 seconds. No event buttons are required.
6. Keep the match open until the diagnostic window closes.

Each run creates a folder under `diagnostics/match-udp` containing:

- `match.pcapng`: the packet capture for the private-match endpoint only;
- `match.txt`: Windows Packet Monitor's timestamped packet/hex rendering;
- `events.tsv`: the manually marked event times;
- `session.json`: the endpoint and scope used for the capture.

Reservation tokens and PsyNet account traffic are not copied into the report.
The first capture is diagnostic only. Packet modification must not be attempted
unless the captured transport is demonstrably decodable and the relevant
replicated property can be identified without guessing.
