import argparse
import json
import struct
import tempfile
from pathlib import Path
import sys

runtime = Path(__file__).parent / "CarColorsRuntime"
sys.path.insert(0, str(runtime))
import rl_upk_editor as editor
from rocketswap_car_colors_patcher import repair_alignment


def boost_actors(package):
    result = {}
    for index, export in enumerate(package.exports):
        path = package.resolve_object_path(index + 1)
        cls = package.resolve_object_path(export.class_index)
        if not (cls.endswith("VehiclePickup_Boost_TA") and
                path.startswith("TheWorld.PersistentLevel.")):
            continue
        archetype = package.resolve_object_path(export.archetype_index)
        if not archetype:
            raise ValueError(f"Boost actor has no archetype: {path}")
        result[archetype] = (export, path.rsplit(".", 1)[-1])
    return result


def guid_offset(data):
    if len(data) < 80 or struct.unpack_from("<I", data, 0)[0] != 0x9E2A83C1:
        raise ValueError("Invalid Unreal package header")
    folder_length = struct.unpack_from("<i", data, 12)[0]
    folder_bytes = folder_length if folder_length >= 0 else -folder_length * 2
    offset = 16 + folder_bytes + 12 * 4
    if offset + 16 > len(data):
        raise ValueError("Invalid package GUID offset")
    return offset


def apply_source_guid(output, source):
    output_bytes = bytearray(output.read_bytes())
    source_bytes = source.read_bytes()
    output_offset = guid_offset(output_bytes)
    source_offset = guid_offset(source_bytes)
    output_bytes[output_offset:output_offset + 16] = source_bytes[source_offset:source_offset + 16]
    output.write_bytes(output_bytes)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--donor", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--keys-dir", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="rs_synced_arena_") as folder:
        work = Path(folder)
        _sp, source, _source_provider, _sk, source_encrypted = editor.resolve_input_package(
            args.source, work / "source", args.keys_dir)
        _dp, donor, donor_provider, _dk, donor_encrypted = editor.resolve_input_package(
            args.donor, work / "donor", args.keys_dir)
        if not source_encrypted or not donor_encrypted or donor_provider is None:
            raise ValueError("Arena packages are not supported encrypted Rocket League packages")
        source_boosts = boost_actors(source)
        donor_boosts = boost_actors(donor)
        if set(source_boosts) != set(donor_boosts) or len(source_boosts) != 34:
            raise ValueError("Source and donor do not share the standard 34-pad archetype layout")
        current = donor
        renamed = []
        # Patch by export-table index. Reparse after every rename because the
        # helper returns a fresh immutable ParsedPackage view.
        donor_indices = {key: value[0].table_index for key, value in donor_boosts.items()}
        for archetype in sorted(source_boosts):
            wanted = source_boosts[archetype][1]
            table_index = donor_indices[archetype]
            existing = current.resolve_name(current.exports[table_index].object_name)
            if existing == wanted:
                continue
            current = editor.rename_export_fname(current, current.exports[table_index], wanted)
            renamed.append({"archetype": archetype, "from": existing, "to": wanted})
        editor.build_reencrypted_package(args.donor, current.file_bytes, donor_provider, args.output)
        repair_alignment(args.donor, args.output, donor_provider)
        apply_source_guid(args.output, args.source)
        _vp, verified, _provider, _key, verified_encrypted = editor.resolve_input_package(
            args.output, work / "verify", args.keys_dir)
        if not verified_encrypted:
            raise ValueError("Generated alias is not encrypted")
        if tuple(verified.summary.guid) != tuple(source.summary.guid):
            raise ValueError("Generated alias did not preserve the source package GUID")
        verified_names = {key: value[1] for key, value in boost_actors(verified).items()}
        expected_names = {key: value[1] for key, value in source_boosts.items()}
        if verified_names != expected_names:
            raise ValueError("Generated alias did not preserve the source boost actor paths")
        print(json.dumps({"source": args.source.name, "donor": args.donor.name,
                          "renamed": len(renamed), "details": renamed}))


if __name__ == "__main__":
    main()
