import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "Backend"))

import rocketswap_custom_texture_injector as injector


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def restore_ranges_into_copy(record_path: Path, copied_file: Path) -> None:
    if not record_path.is_file():
        return
    record = json.loads(record_path.read_text(encoding="utf-8"))
    matching = [entry for entry in record.get("ranges", [])
                if Path(entry["filePath"]).name.lower() == copied_file.name.lower()]
    with copied_file.open("r+b") as stream:
        for entry in matching:
            stream.seek(int(entry["offset"]))
            stream.write(Path(entry["backupFile"]).read_bytes())
        for entry in record.get("truncates", []):
            if Path(entry["filePath"]).name.lower() == copied_file.name.lower():
                stream.truncate(int(entry["size"]))


def assert_readable(package_path: Path, config: dict, work: Path) -> None:
    _, package, _, _, _ = injector.resolve_with_optional_keys(
        package_path, work, Path(config["keysPath"])
    )
    if not package.exports:
        raise AssertionError(f"No exports parsed from {package_path.name}")


def main() -> int:
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: test_isolated_runtime.py BOOST_CONFIG DECAL_CONFIG [INJECTOR_EXE]")
    boost = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig"))
    decal = json.loads(Path(sys.argv[2]).read_text(encoding="utf-8-sig"))
    source_cooked = Path(boost["cookedDir"])
    sandbox = ROOT / "isolated-test"
    if sandbox.exists():
        shutil.rmtree(sandbox)
    cooked = sandbox / "CookedPCConsole"
    cooked.mkdir(parents=True)
    executable = Path(sys.argv[3]) if len(sys.argv) == 4 else None

    def run_action(config: dict, source_action) -> int:
        if executable is None:
            return source_action(config)
        config_path = sandbox / "compiled-test-config.json"
        config_path.write_text(json.dumps(config), encoding="utf-8")
        completed = subprocess.run(
            [str(executable), "--config", str(config_path)], check=False,
            text=True, capture_output=True,
        )
        print(completed.stdout.strip())
        if completed.stderr.strip():
            print(completed.stderr.strip(), file=sys.stderr)
        return completed.returncode

    # Begin with a known-vanilla HUD backup and reconstruct the decal cache from
    # its range backups. Startup.upk was never modified by the old injector.
    boost_record = Path(boost["backupDir"]) / "boost_meter_ranges.json"
    if boost_record.is_file():
        boost_data = json.loads(boost_record.read_text(encoding="utf-8"))
        vanilla_hud = Path(boost_data["ranges"][0]["backupFile"])
    else:
        vanilla_hud = source_cooked / "GFX_Hud_SF.upk"
    shutil.copy2(vanilla_hud, cooked / "GFX_Hud_SF.upk")
    shutil.copy2(source_cooked / "Startup.upk", cooked / "Startup.upk")
    shutil.copy2(source_cooked / "Textures6.tfc", cooked / "Textures6.tfc")
    shutil.copy2(source_cooked / "Textures2.tfc", cooked / "Textures2.tfc")
    decal_record = Path(decal["backupDir"]) / "custom_decal_ranges.json"
    restore_ranges_into_copy(decal_record, cooked / "Textures6.tfc")
    ball_records = list(Path(boost["vanillaBackupDir"]).parent.glob(
        "Custom Balls/*/custom_ball_ranges.json"
    ))
    for ball_record in ball_records:
        restore_ranges_into_copy(ball_record, cooked / "Textures2.tfc")

    boost_test = dict(boost)
    boost_test.update(cookedDir=str(cooked), backupDir=str(sandbox / "boost-backup"),
                      vanillaBackupDir=str(sandbox / "vanilla"), workDir=str(sandbox / "work"))
    hud_before = sha256(cooked / "GFX_Hud_SF.upk")
    if run_action(boost_test, injector.apply_boost_meter) != 0:
        raise AssertionError("Boost apply failed")
    # The supported HUD format intentionally changes the encrypted-header
    # trigger to point Rocket League at appended compatibility chunks, so the
    # generic UPK reader must not be used as its validity oracle.
    if sha256(cooked / "GFX_Hud_SF.upk") == hud_before:
        raise AssertionError("Boost apply did not change the HUD package")
    boost_test["action"] = "restore_boost_meter"
    if (run_action(boost_test, injector.restore_boost_meter) != 0 or
            sha256(cooked / "GFX_Hud_SF.upk") != hud_before):
        raise AssertionError("Boost restore was not byte-exact")

    decal_test = dict(decal)
    decal_test.update(cookedDir=str(cooked), backupDir=str(sandbox / "decal-backup"),
                      vanillaBackupDir=str(sandbox / "vanilla"), workDir=str(sandbox / "work"))
    startup_before = sha256(cooked / "Startup.upk")
    tfc_before = sha256(cooked / "Textures6.tfc")
    tfc2_before = sha256(cooked / "Textures2.tfc")
    if run_action(decal_test, injector.apply_decal) == 0:
        raise AssertionError("Unsafe No Decal image was incorrectly accepted")
    if sha256(cooked / "Startup.upk") != startup_before:
        raise AssertionError("No Decal apply rewrote launch-critical Startup.upk")
    if (sha256(cooked / "Startup.upk") != startup_before or
            sha256(cooked / "Textures6.tfc") != tfc_before or
            sha256(cooked / "Textures2.tfc") != tfc2_before):
        raise AssertionError("Rejected decal changed game files")

    print(json.dumps({"success": True, "hudVanillaSha256": hud_before,
                      "startupVanillaSha256": startup_before, "tfcVanillaSha256": tfc_before}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
