"""Integration checks against a copy of the currently installed game package."""
import argparse
from pathlib import Path
import shutil
import tempfile
from unittest.mock import patch

import car_color_session as session
import rocketswap_car_colors_patcher as palette


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--keys-dir", type=Path, required=True)
    args = parser.parse_args()
    original_hash = palette.sha256(args.source)
    with tempfile.TemporaryDirectory(prefix="RS-palette-test-") as work:
        root = Path(work)
        live, settings = root / "TAGame.upk", root / "car-colors.txt"
        shutil.copyfile(args.source, live)
        settings.write_text(",".join(["FF00FF"] * 15) + "\n", encoding="utf-8")
        recovery = root / "recovery"
        session.install(live, settings, recovery, args.keys_dir)
        first_hash = palette.sha256(live)
        assert first_hash != original_hash
        provider = palette.editor.DecryptionProvider(str(args.keys_dir / "keys.txt"))
        summary, _, _, _ = palette.editor.find_valid_key(args.source, provider)
        assert live.read_bytes()[:summary.name_offset] == args.source.read_bytes()[:summary.name_offset]
        settings.write_text("INVALID", encoding="utf-8")
        try:
            session.install(live, settings, recovery, args.keys_dir)
            raise AssertionError("Invalid palette was accepted")
        except ValueError:
            assert palette.sha256(live) == first_hash
        session.restore(live, recovery)
        assert palette.sha256(live) == original_hash
        settings.write_text(",".join(["00FFFF"] * 15) + "\n", encoding="utf-8")
        session.install(live, settings, recovery, args.keys_dir)
        assert palette.sha256(live) != first_hash
        session.restore(live, recovery)
        assert palette.sha256(live) == original_hash
        with patch.object(session, "game_running", return_value=True):
            try:
                session.install(live, settings, recovery, args.keys_dir)
                raise AssertionError("Running game guard was ignored")
            except ValueError:
                assert palette.sha256(live) == original_hash
        assert not list(recovery.glob("*/session.json"))
    assert palette.sha256(args.source) == original_hash
    print("PASS: preserved loader header, verified all exports, two saved-palette sessions, exact restores, invalid-palette and running-game guards.")


if __name__ == "__main__":
    main()
