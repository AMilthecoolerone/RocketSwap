from __future__ import annotations

import argparse
import socket
import subprocess
import sys
import time
import traceback
from pathlib import Path


def bundle_root() -> Path:
    return Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parent))


def wait_for_port(process: subprocess.Popen, timeout: float = 15.0) -> None:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"product proxy stopped with exit code {process.returncode}")
        try:
            with socket.create_connection(("127.0.0.1", 8025), timeout=0.2):
                return
        except OSError:
            time.sleep(0.1)
    raise TimeoutError("product proxy did not become ready")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--pending", type=Path, required=True)
    parser.add_argument("--ready", type=Path, required=True)
    parser.add_argument("--logs", type=Path, required=True)
    parser.add_argument("--tracked-product", type=int, required=True)
    args = parser.parse_args()

    root = bundle_root()
    args.ready.unlink(missing_ok=True)
    args.logs.mkdir(parents=True, exist_ok=True)
    proxy = subprocess.Popen([
        str(root / "PsyNetDiagnosticProxy.exe"),
        "-tracked-product", str(args.tracked_product),
        "-listen", "127.0.0.1:8025",
        "-plain-http",
        "-local-ws-url", "ws://127.0.0.1:8025/ws/gc2",
        "-log-dir", str(args.logs),
        "-pending-product", str(args.pending),
        "-product-registry", str(args.pending.with_name("spawned-local-products.json")),
    ], creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for_port(proxy)
        args.ready.parent.mkdir(parents=True, exist_ok=True)
        args.ready.write_text("ready\n", encoding="ascii")
        deadline = time.monotonic() + 300.0
        while time.monotonic() < deadline and not any_process_named("RocketLeague.exe"):
            if proxy.poll() is not None:
                raise RuntimeError("product proxy stopped before Rocket League launched")
            time.sleep(0.25)
        while True:
            if not any_process_named("RocketLeague.exe"):
                break
            if proxy.poll() is not None:
                raise RuntimeError("product proxy stopped while Rocket League was running")
            time.sleep(0.5)
        return 0
    finally:
        args.ready.unlink(missing_ok=True)
        if proxy.poll() is None:
            proxy.terminate()
            try:
                proxy.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proxy.kill()


def any_process_named(name: str) -> bool:
    completed = subprocess.run(
        ["tasklist", "/FI", f"IMAGENAME eq {name}", "/NH"],
        capture_output=True, text=True, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    return name.lower() in completed.stdout.lower()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SystemExit:
        raise
    except Exception:
        try:
            ready_index = sys.argv.index("--ready") + 1
            error_path = Path(sys.argv[ready_index]).with_name("error.log")
            error_path.parent.mkdir(parents=True, exist_ok=True)
            error_path.write_text(traceback.format_exc(), encoding="utf-8")
        except Exception:
            pass
        raise SystemExit(1)
