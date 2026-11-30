from __future__ import annotations

import json
import sys
from pathlib import Path


def main() -> int:
    path = Path(sys.argv[1])
    for line in path.open(encoding="utf-8", errors="ignore"):
        try:
            record = json.loads(line)
        except json.JSONDecodeError:
            continue
        body = record.get("body")
        summary: dict[str, object] = {}
        if isinstance(body, dict):
            payload = body.get("MessagePayload")
            if isinstance(payload, str):
                try:
                    payload = json.loads(payload)
                except json.JSONDecodeError:
                    pass
            if isinstance(payload, dict):
                if isinstance(payload.get("Players"), list):
                    summary["players"] = [
                        {
                            "PlayerID": player.get("PlayerID"),
                            "Loadout": player.get("Loadout"),
                        }
                        for player in payload["Players"]
                        if isinstance(player, dict)
                    ]
                for key in ("ServerAddress", "PingAddress", "ProductIDs", "Keys"):
                    if key in payload:
                        summary[key] = payload[key]
            result = body.get("Result")
            if isinstance(result, dict) and isinstance(result.get("ProductData"), list):
                products = [
                    value for value in result["ProductData"]
                    if isinstance(value, dict) and value.get("ProductID") in (32, 6247)
                ]
                if products:
                    summary["products"] = products
        if summary:
            print(json.dumps({
                "timestamp": record.get("timestamp"),
                "direction": record.get("direction"),
                "service": record.get("service"),
                "rpc": record.get("rpc"),
                **summary,
            }, separators=(",", ":")))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
