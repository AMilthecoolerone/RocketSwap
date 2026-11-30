from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

import frida


def wait_for_process(timeout: float) -> None:
    deadline = time.monotonic() + timeout if timeout > 0 else None
    while True:
        try:
            frida.get_local_device().get_process("RocketLeague.exe")
            return
        except frida.ProcessNotFoundError:
            if deadline is not None and time.monotonic() >= deadline:
                raise TimeoutError("RocketLeague.exe did not start before the timeout")
            time.sleep(0.1)


def main() -> None:
    parser = argparse.ArgumentParser(description="Attach passive RocketSwap PsyNet diagnostics")
    parser.add_argument("--wait", type=float, default=300, help="seconds to wait for Rocket League; 0 waits forever")
    args = parser.parse_args()

    script_path = Path(__file__).with_name("frida_hook.js")
    wait_for_process(args.wait)
    session = frida.attach("RocketLeague.exe", persist_timeout=None)
    script = session.create_script(script_path.read_text(encoding="utf-8"))

    def on_message(message: dict, data: bytes | None) -> None:
        print(message if data is None else (message, f"{len(data)} data bytes"), flush=True)

    script.on("message", on_message)
    script.load()
    print("Attached. Keep this window open for the capture. Press Ctrl+C to detach.", flush=True)
    try:
        sys.stdin.read()
    except KeyboardInterrupt:
        pass
    finally:
        session.detach()


if __name__ == "__main__":
    main()
