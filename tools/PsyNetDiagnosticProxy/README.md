# RocketSwap PsyNet diagnostic proxy

Passive product/loadout diagnostics based on `rlapi/tools/mitm`. It forwards PsyNet
HTTP and WebSocket messages unchanged. The sole protocol mutation is the existing
`AuthPlayer` `PerConURLv2` redirect required to place the local WebSocket proxy in
the path; its response signature is recalculated.

When `-pending-product` points to RocketSwap's one-shot product JSON, the proxy
adds that exact local instance to the next successful `Products/GetPlayerProducts
v2` response, recalculates its signature, and consumes the file. The packaged
Product Delivery Bridge starts this mode automatically from RocketSwap's Launch
button and keeps the redirect active only for that Rocket League session.

## Run

Use the same local certificate and Frida redirect already used by the rlapi MITM:

```powershell
go run . -tracked-product 1234 -cert C:\path\server.crt -key C:\path\server.key
```

For the RocketSwap checkout, open an Administrator PowerShell in this directory
and run `./start_proxy.ps1 -TrackedProduct 3239`. In a second ordinary PowerShell,
run `python ./attach.py --wait 300`, then launch Rocket League. The checked-in
plain JavaScript hook requires Frida Python but does not require Node.js.

The current reference certificate expires on 2026-08-30. The Frida hook disables
verification for the redirected game connection, so it need not be installed in
the Windows trust store. Replace the pair before it expires for repeatable tests.

Two files are created in `logs`: a readable timeline and lossless JSONL records.
Product/loadout traffic and match assignment traffic (matchmaking, reservations,
game-server and DSR messages) are logged. Metrics and statistics calls are still
forwarded without being recorded.

## Event markers

Place markers from another terminal, an overlay, or a hotkey helper:

```text
http://127.0.0.1:8877/mark?event=before_match&visible=true
http://127.0.0.1:8877/mark?event=after_join&visible=true
http://127.0.0.1:8877/mark?event=before_demo&visible=true
http://127.0.0.1:8877/mark?event=after_demo&visible=true
http://127.0.0.1:8877/mark?event=after_respawn&visible=false
```

The included shortcut performs the same request, for example:

```powershell
./mark.ps1 -Event before_demo -Visible true
./mark.ps1 -Event after_respawn -Visible false
```

The final marker produces a snapshot diff. If visibility changes from true to
false without any relevant PsyNet RPC between markers, the log explicitly points
to local runtime reconstruction rather than a server response.

`/state` returns the current captured product/loadout state and `/health` returns
`ok` while the control server is running.
