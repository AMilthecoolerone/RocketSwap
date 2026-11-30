from __future__ import annotations

import argparse
import json
import math
import shutil
import sys
from pathlib import Path


SCRIPT_DIR = Path(__file__).resolve().parent
REPOSITORY_EDITOR = SCRIPT_DIR.parent.parent / "custom-texture-runtime" / "Backend"
if REPOSITORY_EDITOR.is_dir():
    sys.path.insert(0, str(REPOSITORY_EDITOR))

import rl_upk_editor as upk


def parse_color(value: str) -> bytes:
    text = value.strip().lstrip("#")
    if len(text) != 6:
        raise ValueError("Trim color must be a six-digit RGB hex value.")
    channels = [int(text[index:index + 2], 16) / 255.0 for index in (0, 2, 4)]

    def linear(channel: float) -> float:
        return channel / 12.92 if channel <= 0.04045 else math.pow((channel + 0.055) / 1.055, 2.4)

    import struct
    return struct.pack("<ffff", linear(channels[0]), linear(channels[1]), linear(channels[2]), 1.0)


def property_named(properties: list[upk.ParsedProperty], name: str) -> upk.ParsedProperty | None:
    return next((item for item in properties if item.name == name), None)


def patch_trim_parameters(package: upk.ParsedPackage, color: bytes) -> tuple[bytes, list[str]]:
    output = bytearray(package.file_bytes)
    changed: list[str] = []
    found = 0

    for export in package.exports:
        class_name = package.export_class_name(export)
        path = package.resolve_object_path(export.table_index + 1)
        properties = upk.parse_serialized_properties(package, export, None)
        parameter_name = property_named(properties, "ParameterName")

        if class_name == "MaterialExpressionVectorParameter" and parameter_name and parameter_name.value == "TrimColor":
            found += 1
            value = property_named(properties, "DefaultValue")
            if value is None or value.size != 16:
                raise ValueError(f"TrimColor expression has an unsupported value layout: {path}")
            offset = export.serial_offset + value.value_offset
            if output[offset:offset + 16] != color:
                output[offset:offset + 16] = color
                changed.append(path + "::DefaultValue")

        if class_name == "ProductOverride_MaterialParameter_TA" and parameter_name and parameter_name.value == "TrimColor":
            found += 1
            value = property_named(properties, "ParameterValue")
            if value is None or value.size != 16:
                raise ValueError(f"TrimColor product override has an unsupported value layout: {path}")
            offset = export.serial_offset + value.value_offset
            if output[offset:offset + 16] != color:
                output[offset:offset + 16] = color
                changed.append(path + "::ParameterValue")

        if class_name != "MaterialInstanceConstant":
            continue
        vector_values = property_named(properties, "VectorParameterValues")
        if vector_values is None or vector_values.size < 4:
            continue
        raw = package.object_data(export)[
            vector_values.value_offset:vector_values.value_offset + vector_values.size
        ]
        count = int.from_bytes(raw[:4], "little", signed=True)
        cursor = 4
        for item_index in range(max(0, count)):
            end, nested, ended = upk._try_parse_property_stream(package, raw, cursor)
            if not nested or not ended or end <= cursor:
                raise ValueError(f"Could not parse vector parameter {item_index} in {path}.")
            nested_name = property_named(nested, "ParameterName")
            nested_value = property_named(nested, "ParameterValue")
            if nested_name and nested_name.value == "TrimColor":
                found += 1
                if nested_value is None or nested_value.size != 16:
                    raise ValueError(f"TrimColor instance override has an unsupported value layout: {path}")
                offset = export.serial_offset + vector_values.value_offset + nested_value.value_offset
                if output[offset:offset + 16] != color:
                    output[offset:offset + 16] = color
                    changed.append(path + f"::VectorParameterValues[{item_index}]")
            cursor = end

    if found == 0:
        raise ValueError("The decal contains no editable TrimColor material parameter.")
    return bytes(output), changed


def lock_trim_parameter_binding(
    package: upk.ParsedPackage,
    source_bytes: bytes,
) -> tuple[bytes, list[str]]:
    """Prevent the equipped body's inventory paint from replacing baked trim.

    Changing TrimColor's default is insufficient: the vehicle renderer resolves
    that named vector again whenever a skin is equipped.  Removing the name from
    the cooked material expression leaves its already-patched constant in the
    shader, while the independent PaintColor vector remains available to the
    painted decal MIC.
    """
    output = bytearray(source_bytes)
    changed: list[str] = []
    none_name_index = next(
        (index for index, entry in enumerate(package.names) if entry.name == "None"),
        None,
    )
    if none_name_index is None:
        raise ValueError("The decal package has no None name entry.")

    bindings = 0
    for export in package.exports:
        if package.export_class_name(export) != "MaterialExpressionVectorParameter":
            continue
        path = package.resolve_object_path(export.table_index + 1)
        properties = upk.parse_serialized_properties(package, export, None)
        parameter = property_named(properties, "ParameterName")
        if parameter is None or parameter.value != "TrimColor":
            continue
        bindings += 1
        if parameter.tag_type != "NameProperty" or parameter.size != 8:
            raise ValueError(f"TrimColor binding has an unsupported layout: {path}")
        offset = export.serial_offset + parameter.value_offset
        disabled_name = none_name_index.to_bytes(4, "little", signed=True) + (0).to_bytes(4, "little")
        if output[offset:offset + 8] != disabled_name:
            output[offset:offset + 8] = disabled_name
            changed.append(path + "::ParameterName")

    if bindings == 0:
        raise ValueError("The decal contains no TrimColor material binding to lock.")
    return bytes(output), changed


def privatize_decal_trim_binding(package: upk.ParsedPackage) -> tuple[upk.ParsedPackage, str]:
    """Rename TrimColor at the package name-table level.

    Cooked material resources retain the FName index even when the editor
    expression property is changed. Renaming the name-table entry updates that
    index everywhere, including the cooked shader parameter map, so the vehicle
    renderer can no longer overwrite the baked trim through global TrimColor.
    """
    trim_index = next(
        (index for index, entry in enumerate(package.names) if entry.name == "TrimColor"),
        None,
    )
    if trim_index is None:
        raise ValueError("The decal package has no TrimColor name entry to privatize.")
    if any(entry.name == "BlackTrim" for entry in package.names):
        raise ValueError("The decal package already contains the private BlackTrim name.")
    renamed = upk.rename_name_entry(package, trim_index, "BlackTrim")
    return renamed, f"Name[{trim_index}]::TrimColor->BlackTrim"


def freeze_decal_paint_controller(
    package: upk.ParsedPackage,
    source_bytes: bytes,
) -> tuple[bytes, list[str]]:
    """Keep the decal's baked MIC paint while stopping it repainting the car.

    Painted decal packages normally expose PaintColor through a
    ProductAttribute_PaintSettings_TA export.  Rocket League applies that
    attribute at the vehicle level, so it wins over a separately painted body.
    The decal MIC already contains the selected color; neutralizing only this
    controller leaves that visible color in place without resetting the body.
    """
    output = bytearray(source_bytes)
    changed: list[str] = []

    none_name_index = next(
        (index for index, entry in enumerate(package.names) if entry.name == "None"),
        None,
    )
    if none_name_index is None:
        raise ValueError("The decal package has no None name entry.")

    controllers = 0
    for export in package.exports:
        if package.export_class_name(export) != "ProductAttribute_PaintSettings_TA":
            continue
        controllers += 1
        path = package.resolve_object_path(export.table_index + 1)
        properties = upk.parse_serialized_properties(package, export, None)

        parameter = property_named(properties, "PaintParameterName")
        if parameter is None or parameter.tag_type != "NameProperty" or parameter.size != 8:
            raise ValueError(f"Paint controller has an unsupported parameter layout: {path}")
        parameter_offset = export.serial_offset + parameter.value_offset
        disabled_name = none_name_index.to_bytes(4, "little", signed=True) + (0).to_bytes(4, "little")
        if output[parameter_offset:parameter_offset + 8] != disabled_name:
            output[parameter_offset:parameter_offset + 8] = disabled_name
            changed.append(path + "::PaintParameterName")

        include_ids = property_named(properties, "IncludePaintIDs")
        if include_ids is None or include_ids.tag_type != "ArrayProperty" or include_ids.size < 8:
            raise ValueError(f"Paint controller has an unsupported paint-ID layout: {path}")
        first_id_offset = export.serial_offset + include_ids.value_offset + 4
        if output[first_id_offset:first_id_offset + 4] != b"\0\0\0\0":
            output[first_id_offset:first_id_offset + 4] = b"\0\0\0\0"
            changed.append(path + "::IncludePaintIDs[0]")

    if controllers == 0:
        raise ValueError("The decal contains no paint controller to isolate.")
    return bytes(output), changed


def activate_body_paint_controller(
    package: upk.ParsedPackage,
    source_bytes: bytes,
    color: bytes,
) -> tuple[bytes, list[str]]:
    """Map the real unpainted inventory ID to the package-baked body paint.

    A decal equip refreshes the vehicle from its OnlineProduct paint ID.  For a
    swapped unpainted body that ID is zero.  Keeping the body's TrimColor
    controller active and including ID zero makes that refresh reapply the
    selected package color to the decal material instead of restoring regular
    trim.
    """
    output = bytearray(source_bytes)
    changed: list[str] = []
    trim_name_index = next(
        (index for index, entry in enumerate(package.names) if entry.name == "TrimColor"),
        None,
    )
    if trim_name_index is None:
        raise ValueError("The body package has no TrimColor name entry.")

    controllers = 0
    overrides = 0
    for export in package.exports:
        class_name = package.export_class_name(export)
        path = package.resolve_object_path(export.table_index + 1)
        properties = upk.parse_serialized_properties(package, export, None)

        if class_name == "ProductAttribute_PaintSettings_TA":
            body_flag = property_named(properties, "bPaintBody")
            if body_flag is None or not bool(body_flag.value):
                continue
            controllers += 1
            parameter = property_named(properties, "PaintParameterName")
            if parameter is None or parameter.tag_type != "NameProperty" or parameter.size != 8:
                raise ValueError(f"Body paint controller has an unsupported parameter layout: {path}")
            parameter_offset = export.serial_offset + parameter.value_offset
            trim_name = trim_name_index.to_bytes(4, "little", signed=True) + (0).to_bytes(4, "little")
            if output[parameter_offset:parameter_offset + 8] != trim_name:
                output[parameter_offset:parameter_offset + 8] = trim_name
                changed.append(path + "::PaintParameterName")

            include_ids = property_named(properties, "IncludePaintIDs")
            if include_ids is None or include_ids.tag_type != "ArrayProperty" or include_ids.size < 8:
                raise ValueError(f"Body paint controller has an unsupported paint-ID layout: {path}")
            first_id_offset = export.serial_offset + include_ids.value_offset + 4
            if output[first_id_offset:first_id_offset + 4] != b"\0\0\0\0":
                output[first_id_offset:first_id_offset + 4] = b"\0\0\0\0"
                changed.append(path + "::IncludePaintIDs[0]")

        if class_name == "ProductOverride_MaterialParameter_TA":
            parameter = property_named(properties, "ParameterName")
            if parameter is None or parameter.value != "TrimColor":
                continue
            overrides += 1
            value = property_named(properties, "ParameterValue")
            if value is None or value.size != 16:
                raise ValueError(f"Body TrimColor override has an unsupported value layout: {path}")
            value_offset = export.serial_offset + value.value_offset
            if output[value_offset:value_offset + 16] != color:
                output[value_offset:value_offset + 16] = color
                changed.append(path + "::ParameterValue")

    if controllers == 0 or overrides == 0:
        raise ValueError("The body package lacks an active paint controller or TrimColor override.")
    return bytes(output), changed


def verify_only_expected_changes(before: upk.ParsedPackage, after: upk.ParsedPackage, expected_paths: set[str]) -> None:
    before_exports = {
        before.resolve_object_path(item.table_index + 1): before.object_data(item)
        for item in before.exports
    }
    after_exports = {
        after.resolve_object_path(item.table_index + 1): after.object_data(item)
        for item in after.exports
    }
    if before_exports.keys() != after_exports.keys():
        raise ValueError("Trim patch changed the decal export layout.")
    changed_exports = {
        path for path in before_exports if before_exports[path] != after_exports[path]
    }
    allowed_exports = {item.split("::", 1)[0] for item in expected_paths}
    if changed_exports != allowed_exports:
        raise ValueError(
            "Trim patch changed unexpected exports: " + ", ".join(sorted(changed_exports ^ allowed_exports))
        )


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Preserve a decal's visible paint while isolating it from body paint."
    )
    parser.add_argument("--package", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--keys", required=True)
    parser.add_argument("--color", required=True)
    parser.add_argument("--work-dir", required=True)
    parser.add_argument("--mode", choices=("decal", "body-controller"), default="decal")
    arguments = parser.parse_args()

    source = Path(arguments.package).resolve()
    destination = Path(arguments.output).resolve()
    work = Path(arguments.work_dir).resolve()
    if not source.is_file():
        raise FileNotFoundError(f"Decal package not found: {source}")
    work.mkdir(parents=True, exist_ok=True)
    decrypted = work / (source.stem + ".decrypted.upk")
    verified = work / (source.stem + ".verified.upk")
    provider = upk.DecryptionProvider(str(Path(arguments.keys).resolve()))
    upk.unpack_package(str(source), str(decrypted), provider)
    package = upk.parse_decrypted_package(decrypted)
    color = parse_color(arguments.color)
    if arguments.mode == "body-controller":
        modified, changed = activate_body_paint_controller(package, package.file_bytes, color)
        name_change = None
    else:
        modified, trim_changes = patch_trim_parameters(package, color)
        intermediate = upk.parse_decrypted_package_bytes(decrypted, modified)
        intermediate, name_change = privatize_decal_trim_binding(intermediate)
        modified = intermediate.file_bytes
        modified, controller_changes = freeze_decal_paint_controller(intermediate, modified)
        changed = trim_changes + controller_changes
    upk.build_reencrypted_package(source, modified, provider, destination)
    upk.unpack_package(str(destination), str(verified), provider)
    verified_package = upk.parse_decrypted_package(verified)
    verify_only_expected_changes(package, verified_package, set(changed))
    if name_change is not None:
        name_differences = [
            (index, before.name, after.name)
            for index, (before, after) in enumerate(zip(package.names, verified_package.names))
            if before.name != after.name
        ]
        if name_differences != [(next(
            index for index, entry in enumerate(package.names) if entry.name == "TrimColor"
        ), "TrimColor", "BlackTrim")]:
            raise ValueError(f"Unexpected decal name-table changes: {name_differences}")
    before_errors = {
        message for severity, message in upk.verify_package(package) if severity == "ERROR"
    }
    after_errors = {
        message for severity, message in upk.verify_package(verified_package) if severity == "ERROR"
    }
    introduced_errors = after_errors - before_errors
    if introduced_errors:
        raise ValueError(
            "Trim-patched package introduced verification errors: " +
            "; ".join(sorted(introduced_errors)[:3])
        )
    reported_changes = changed + ([name_change] if name_change is not None else [])
    print(json.dumps({"ok": True, "changed": reported_changes, "output": str(destination)}))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(json.dumps({"ok": False, "message": str(error)}), file=sys.stderr)
        raise SystemExit(1)
