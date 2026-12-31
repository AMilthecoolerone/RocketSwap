#!/usr/bin/env python3
"""Surgically add a client-side Rocket League product to a DBE save.

Existing root/object bytes are preserved. Only the OnlineProducts index, two
new objects (product + optional paint), and the object table are rebuilt.
"""

from __future__ import annotations
import local_product_registry

import argparse
import bisect
from collections import Counter
import json
import os
import shutil
import struct
import sys
import time
import traceback
import uuid
from datetime import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "vendor" / "nixwrap" / "src"))

from nixwrap.save_file._binary_parser import _parse_value, parse_property_stream, read_ue3
from nixwrap.save_file._binary_serializer import QWord, serialize_property_stream, write_ue3
from nixwrap.save_file._crypto import OBJHEADER, aes_decrypt, aes_encrypt, crc32
from nixwrap.save_file._file_io import parse_savedata
from nixwrap.save_file._validation import SaveProblem,read_save
from session_recovery import GameProcessBlocked

PAINTS = {
    "none": 0, "unpainted": 0,
    "crimson": 1, "lime": 2, "black": 3, "sky blue": 4,
    "cobalt": 5, "burnt sienna": 6, "forest green": 7,
    "purple": 8, "pink": 9, "orange": 10, "grey": 11,
    "gray": 11, "titanium white": 12, "tw": 12, "saffron": 13,
    "gold": 14, "rose gold": 15, "white gold": 16, "onyx": 17,
    "platinum": 18,
}


def locate_all_saves() -> list[Path]:
    import save_profiles
    return save_profiles.discover_paths()


def locate_latest_save() -> Path:
    import save_profiles
    return save_profiles.select(locate_all_saves())


def read_envelope(path: Path):
    from nixwrap.save_file._validation import read_save
    snapshot=read_save(path)
    return bytearray(snapshot.header),bytearray(snapshot.data),list(snapshot.table)


def find_online_products(sd: bytearray):
    cursor = 4  # root OBJHEADER
    while True:
        name, after_name = read_ue3(sd, cursor)
        if name == "None":
            raise ValueError("The save has no OnlineProducts inventory index.")
        tag, after_tag = read_ue3(sd, after_name)
        length = struct.unpack_from("<i", sd, after_tag)[0]
        value = after_tag + 8
        if name == "OnlineProducts" and tag == "ArrayProperty":
            return after_tag, value, length
        # UE3 stores BoolProperty's byte outside its reported zero-length body.
        # Struct/string encodings are not always advanced by their reported
        # vlen in this Rocket League save version. Use the same decoder that
        # parsed the original save to find the next top-level property.
        _, cursor = _parse_value(sd, value, tag, length)


LOCAL_DROP_INSTANCE_PREFIX = "525344524f500001"
LOCAL_DROP_UPPER_BITS = 0x525344524F500001


def is_fake_drop_product(product_id: int) -> bool:
    return 5298 <= int(product_id) <= 5303


def new_instance_id_int(product_id: int) -> int:
    ident = uuid.uuid4().int
    if is_fake_drop_product(product_id):
        return (LOCAL_DROP_UPPER_BITS << 64) | (ident & 0xFFFFFFFFFFFFFFFF)
    return ident


def has_local_drop_prefix(instance_hex: str | None) -> bool:
    normalized = str(instance_hex or "").strip().replace("-", "").lower()
    return len(normalized) == 32 and normalized.startswith(LOCAL_DROP_INSTANCE_PREFIX)


def migrate_legacy_drop_records(records: list[dict]) -> tuple[list[dict], bool]:
    used = {
        str(entry.get("InstanceID", "")).strip().replace("-", "").lower()
        for entry in records
        if isinstance(entry, dict) and entry.get("InstanceID")
    }
    changed = False
    out = []
    for entry in records:
        if not isinstance(entry, dict):
            out.append(entry)
            continue
        pid = int(entry.get("ProductID", 0) or 0)
        iid = str(entry.get("InstanceID", "")).strip().replace("-", "").lower()
        if (is_fake_drop_product(pid) and len(iid) == 32 and
                all(ch in "0123456789abcdef" for ch in iid) and
                not iid.startswith(LOCAL_DROP_INSTANCE_PREFIX)):
            migrated = LOCAL_DROP_INSTANCE_PREFIX + iid[16:]
            while migrated in used:
                migrated = f"{new_instance_id_int(pid):032x}"
            used.add(migrated)
            updated = dict(entry)
            updated["InstanceID"] = migrated
            out.append(updated)
            changed = True
        else:
            out.append(entry)
    return out, changed


def instance_id(ident: int) -> dict:
    return {
        "UpperBits": (ident >> 64) & 0xFFFFFFFFFFFFFFFF,
        "LowerBits": ident & 0xFFFFFFFFFFFFFFFF,
        "__type": "ProductInstanceID",
    }


def notification_instance_id(ident: int) -> dict:
    return {
        "UpperBits": (ident >> 64) & 0xFFFFFFFFFFFFFFFF,
        "LowerBits": ident & 0xFFFFFFFFFFFFFFFF,
    }


_NOTIFICATION_TEMPLATE = serialize_property_stream(notification_instance_id(
    0x112233445566778899AABBCCDDEEFF00))
_NOTIFICATION_UPPER_OFFSET = _NOTIFICATION_TEMPLATE.index(
    struct.pack("<Q", 0x1122334455667788))
_NOTIFICATION_LOWER_OFFSET = _NOTIFICATION_TEMPLATE.index(
    struct.pack("<Q", 0x99AABBCCDDEEFF00))


def notification_blob(ident: int) -> bytes:
    encoded = bytearray(_NOTIFICATION_TEMPLATE)
    struct.pack_into("<Q", encoded, _NOTIFICATION_UPPER_OFFSET,
                     (ident >> 64) & 0xFFFFFFFFFFFFFFFF)
    struct.pack_into("<Q", encoded, _NOTIFICATION_LOWER_OFFSET,
                     ident & 0xFFFFFFFFFFFFFFFF)
    return bytes(encoded)


def numeric_instance_id(value: dict | None) -> int | None:
    if not isinstance(value, dict):
        return None
    try:
        upper = int(value.get("UpperBits", 0)) & 0xFFFFFFFFFFFFFFFF
        lower = int(value.get("LowerBits", 0)) & 0xFFFFFFFFFFFFFFFF
    except (TypeError, ValueError):
        return None
    return (upper << 64) | lower


def online_product_records(path: Path):
    """Yield referenced OnlineProduct objects without parsing the whole object table."""
    _, sd, table = read_envelope(path)
    _, value_pos, _ = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    refs = set(struct.unpack_from(f"<{count}i", sd, value_pos + 4)) if count else set()
    for index, (kind, position, object_index) in enumerate(table):
        if kind != "TAGame.OnlineProduct_TA" or object_index not in refs:
            continue
        end = table[index + 1][1] - 4 if index + 1 < len(table) else len(sd)
        try:
            properties, _ = parse_property_stream(sd[position:end], 0)
            yield object_index, properties
        except Exception:
            continue


def product_paint_id(parsed: dict, product: dict) -> int:
    for object_index in product.get("Attributes", []):
        if not isinstance(object_index, int) or not 0 <= object_index < len(parsed["objects"]):
            continue
        attribute = parsed["objects"][object_index]
        if attribute.get("__type") == "TAGame.ProductAttribute_Painted_TA":
            try:
                return int(attribute.get("PaintID", 0))
            except (TypeError, ValueError):
                return 0
    return 0


def product_title_id(parsed: dict, product: dict) -> str:
    for object_index in product.get("Attributes", []):
        if not isinstance(object_index, int) or not 0 <= object_index < len(parsed["objects"]):
            continue
        attribute = parsed["objects"][object_index]
        if attribute.get("__type") == "TAGame.ProductAttribute_TitleID_TA":
            value = attribute.get("TitleId", "")
            return value if isinstance(value, str) else ""
    return ""


def find_existing_product(parsed: dict, product_id: int, paint_id: int,
                          title_id: str | None = None):
    """Return an identical local inventory instance instead of duplicating it."""
    for object_index in parsed["properties"].get("OnlineProducts", []):
        if not isinstance(object_index, int) or not 0 <= object_index < len(parsed["objects"]):
            continue
        product = parsed["objects"][object_index]
        if product.get("ProductID") != product_id or product_paint_id(parsed, product) != paint_id:
            continue
        if title_id is not None and product_title_id(parsed, product) != title_id:
            continue
        ident = numeric_instance_id(product.get("InstanceID"))
        if ident is None:
            continue
        try:
            timestamp = int(product.get("AddedTimestamp", int(time.time())))
        except (TypeError, ValueError):
            timestamp = int(time.time())
        return ident, timestamp
    return None


def product_blob(product_id: int, attribute_object: int | None, ident: int,
                 added_timestamp: int) -> bytes:
    # The generic serializer performs extensive recursive type inspection.
    # A bulk import can contain more than 100,000 products, so patch the five
    # fixed-width values in a serializer-produced template instead.
    attributed = attribute_object is not None
    template, offsets = _product_template(attributed)
    encoded = bytearray(template)
    struct.pack_into("<i", encoded, offsets[0], product_id)
    struct.pack_into("<Q", encoded, offsets[1], (ident >> 64) & 0xFFFFFFFFFFFFFFFF)
    struct.pack_into("<Q", encoded, offsets[2], ident & 0xFFFFFFFFFFFFFFFF)
    struct.pack_into("<Q", encoded, offsets[3], added_timestamp)
    if attributed:
        struct.pack_into("<i", encoded, offsets[4], attribute_object)
    return bytes(encoded)


_PRODUCT_TEMPLATES: dict[bool, tuple[bytes, tuple[int, ...]]] = {}


def _product_template(painted: bool) -> tuple[bytes, tuple[int, ...]]:
    cached = _PRODUCT_TEMPLATES.get(painted)
    if cached is not None:
        return cached
    product_marker = 0x13572468
    upper_marker = 0x1122334455667788
    lower_marker = 0x99AABBCCDDEEFF00
    timestamp_marker = 0x1020304050607080
    paint_marker = 0x31415926
    props = {
        "ProductID": product_marker,
        "InstanceID": instance_id((upper_marker << 64) | lower_marker),
    }
    if painted:
        props["Attributes"] = [paint_marker]
    props["SeriesID"] = 1
    props["AddedTimestamp"] = QWord(timestamp_marker)
    template = struct.pack("<I", OBJHEADER) + serialize_property_stream(props)
    offsets = (
        template.index(struct.pack("<i", product_marker)),
        template.index(struct.pack("<Q", upper_marker)),
        template.index(struct.pack("<Q", lower_marker)),
        template.index(struct.pack("<Q", timestamp_marker)),
    )
    if painted:
        offsets += (template.index(struct.pack("<i", paint_marker)),)
    cached = (template, offsets)
    _PRODUCT_TEMPLATES[painted] = cached
    return cached


def simple_blob(props: dict) -> bytes:
    return struct.pack("<I", OBJHEADER) + serialize_property_stream(props)


def append_instance_array(sd: bytearray, table, products_save_index: int,
                          property_name: str, ident: int, create: bool):
    table_entry = next(
        ((kind, pos, idx) for kind, pos, idx in table if idx == products_save_index), None)
    if table_entry is None:
        raise ValueError("The product notification object is missing from the save table.")

    cursor = table_entry[1]
    while True:
        name, after_name = read_ue3(sd, cursor)
        if name == "None":
            if not create:
                raise ValueError(f"The save has no {property_name} product list.")
            encoded_instance = notification_blob(ident)
            payload = struct.pack("<i", 1) + encoded_instance
            encoded_property = (
                write_ue3(property_name) + write_ue3("ArrayProperty") +
                struct.pack("<ii", len(payload), 0) + payload
            )
            sd[cursor:cursor] = encoded_property
            return [
                (kind, pos + (len(encoded_property) if pos > cursor else 0), idx)
                for kind, pos, idx in table
            ]
        tag, after_tag = read_ue3(sd, after_name)
        length = struct.unpack_from("<i", sd, after_tag)[0]
        value = after_tag + 8
        if name == property_name and tag == "ArrayProperty":
            count = struct.unpack_from("<i", sd, value)[0]
            # ProductInstanceID arrays omit the struct type tag; each element
            # is a plain UE3 property stream.
            encoded_instance = notification_blob(ident)
            insert_at = value + length
            sd[insert_at:insert_at] = encoded_instance
            struct.pack_into("<i", sd, after_tag, length + len(encoded_instance))
            struct.pack_into("<i", sd, value, count + 1)
            return [
                (kind, pos + (len(encoded_instance) if pos > insert_at else 0), idx)
                for kind, pos, idx in table
            ]
        _, cursor = _parse_value(sd, value, tag, length)


def append_instance_array_many(sd: bytearray, table, products_save_index: int,
                               property_name: str, idents: list[int], create: bool):
    """Append several ProductInstanceIDs with one structural save edit."""
    if not idents:
        return table
    table_entry = next(
        ((kind, pos, idx) for kind, pos, idx in table if idx == products_save_index), None)
    if table_entry is None:
        raise ValueError("The product notification object is missing from the save table.")

    encoded = b"".join(
        notification_blob(ident) for ident in idents)
    cursor = table_entry[1]
    while True:
        name, after_name = read_ue3(sd, cursor)
        if name == "None":
            if not create:
                raise ValueError(f"The save has no {property_name} product list.")
            payload = struct.pack("<i", len(idents)) + encoded
            encoded_property = (
                write_ue3(property_name) + write_ue3("ArrayProperty") +
                struct.pack("<ii", len(payload), 0) + payload
            )
            sd[cursor:cursor] = encoded_property
            return [
                (kind, pos + (len(encoded_property) if pos > cursor else 0), idx)
                for kind, pos, idx in table
            ]
        tag, after_tag = read_ue3(sd, after_name)
        length = struct.unpack_from("<i", sd, after_tag)[0]
        value = after_tag + 8
        if name == property_name and tag == "ArrayProperty":
            count = struct.unpack_from("<i", sd, value)[0]
            insert_at = value + length
            sd[insert_at:insert_at] = encoded
            struct.pack_into("<i", sd, after_tag, length + len(encoded))
            struct.pack_into("<i", sd, value, count + len(idents))
            return [
                (kind, pos + (len(encoded) if pos > insert_at else 0), idx)
                for kind, pos, idx in table
            ]
        _, cursor = _parse_value(sd, value, tag, length)


def set_instance_array(sd: bytearray, table, object_index: int, property_name: str, idents: list[int]):
    """Replace one notification array without touching inventory membership."""
    cursor = next(position for _, position, index in table if index == object_index)
    while True:
        name, after_name = read_ue3(sd, cursor)
        if name == 'None': raise ValueError('Missing notification array: ' + property_name)
        tag, after_tag = read_ue3(sd, after_name)
        length = struct.unpack_from('<i', sd, after_tag)[0]
        value = after_tag + 8
        if name == property_name and tag == 'ArrayProperty':
            replacement = struct.pack('<i', len(idents)) + b''.join(notification_blob(ident) for ident in idents)
            end = value + length
            delta = len(replacement) - length
            sd[value:end] = replacement
            struct.pack_into('<i', sd, after_tag, len(replacement))
            return [(kind, pos + (delta if pos >= end else 0), index) for kind, pos, index in table]
        _, cursor = _parse_value(sd, value, tag, length)


def append_new_item_notification(sd: bytearray, table, parsed: dict, ident: int):
    """Register the instance and queue Rocket League's full-screen NEW ITEM reveal."""
    products_save_index = next(
        (i for i, obj in enumerate(parsed["objects"])
         if obj.get("__type") == "TAGame.ProductsSave_TA"), None)
    if products_save_index is None:
        raise ValueError("The save has no product notification state.")
    table = append_instance_array(
        sd, table, products_save_index, "OnlineProductInstanceIDs128", ident, False)
    return append_instance_array(
        sd, table, products_save_index, "NewProductIDs128", ident, True)


def patch_equipped_loadouts(sd: bytearray, table, parsed: dict,
                            base_product_id: int, slot_index: int,
                            static_base: bool = False) -> None:
    """Equip a server-valid base in both team loadouts without rebuilding them."""
    # Prefer an instance already used by another saved preset. This avoids
    # selecting a local-only injected OnlineProduct that happens to share the
    # same ProductID as the legitimate base.
    instance = {"UpperBits": 0, "LowerBits": base_product_id} if static_base else None
    for obj in parsed["objects"]:
        if instance is not None:
            break
        if obj.get("__type") != "TAGame.Loadout_TA":
            continue
        products_in_loadout = obj.get("Products", [])
        instances_in_loadout = obj.get("OnlineProducts128", [])
        if (slot_index < len(products_in_loadout) and slot_index < len(instances_in_loadout)
                and products_in_loadout[slot_index] == base_product_id):
            instance = instances_in_loadout[slot_index]
            if int(instance.get("UpperBits", 0)) == 0 and int(instance.get("LowerBits", 0)) == base_product_id:
                break
    if instance is None:
        products = [parsed["objects"][i] for i in parsed["properties"].get("OnlineProducts", [])]
        instance = next((p.get("InstanceID") for p in products
                         if p.get("ProductID") == base_product_id and p.get("InstanceID")), None)
    upper = int(instance.get("UpperBits", 0)) if instance else 0
    lower = int(instance.get("LowerBits", base_product_id)) if instance else base_product_id

    profile = parsed["objects"][parsed["properties"]["Profiles"][0]]
    loadout_save = next(parsed["objects"][i] for i in profile["SaveObjects"]
                        if parsed["objects"][i].get("__type") == "TAGame.ProfileLoadoutSave_TA")
    loadout_set = parsed["objects"][loadout_save["EquippedLoadoutSet"]]
    table_by_index = {index: (kind, position) for kind, position, index in table}
    for object_index in loadout_set["Loadouts"]:
        if object_index not in table_by_index:
            raise ValueError("The equipped loadout object was missing from the save table.")
        cursor = table_by_index[object_index][1]  # first property follows the object header
        patched_products = False
        patched_instances = False
        while True:
            name, after_name = read_ue3(sd, cursor)
            if name == "None":
                break
            tag, after_tag = read_ue3(sd, after_name)
            length = struct.unpack_from("<i", sd, after_tag)[0]
            value = after_tag + 8
            if name == "Products" and tag == "ArrayProperty":
                count = struct.unpack_from("<i", sd, value)[0]
                if slot_index >= count:
                    raise ValueError("The equipped loadout does not contain the requested product slot.")
                struct.pack_into("<i", sd, value + 4 + slot_index * 4, base_product_id)
                patched_products = True
            elif name == "OnlineProducts128" and tag == "ArrayProperty":
                count = struct.unpack_from("<i", sd, value)[0]
                if slot_index >= count:
                    raise ValueError("The equipped loadout does not contain the requested online-product slot.")
                entry = value + 4
                for current in range(count):
                    while True:
                        field, field_name_end = read_ue3(sd, entry)
                        if field == "None":
                            entry = field_name_end
                            break
                        field_tag, field_tag_end = read_ue3(sd, field_name_end)
                        field_length = struct.unpack_from("<i", sd, field_tag_end)[0]
                        field_value = field_tag_end + 8
                        if current == slot_index and field in ("UpperBits", "LowerBits"):
                            struct.pack_into("<Q", sd, field_value,
                                             upper if field == "UpperBits" else lower)
                        entry = field_value + (1 if field_tag == "BoolProperty" else field_length)
                patched_instances = True
            if patched_products and patched_instances:
                break
            cursor = value + (1 if tag == "BoolProperty" else length)


def build(path: Path, product_id: int, paint_id: int, output: Path,
          base_product_id: int | None = None, slot_index: int | None = None,
          static_base: bool = False, title_id: str | None = None) -> tuple[int, int, bool]:
    header, sd, table = read_envelope(path)
    original = parse_savedata(path)
    existing = find_existing_product(original, product_id, paint_id, title_id)
    if existing is not None and base_product_id is None and slot_index is None:
        if path.resolve() != output.resolve():
            shutil.copyfile(path, output)
        return existing[0], existing[1], False
    if base_product_id is not None and slot_index is not None:
        patch_equipped_loadouts(sd, table, original, base_product_id, slot_index, static_base)
    ident = new_instance_id_int(product_id)
    added_timestamp = int(time.time())
    previous_unlock_marker = original["objects"][next(
        i for i, obj in enumerate(original["objects"])
        if obj.get("__type") == "TAGame.ProductsSave_TA")].get("LastUnlockDisplayId128")
    # Do not put the instance in ProductsSave_TA's known-ID list. On startup,
    # ProductsSave discovers inventory instances missing from that list and
    # queues the normal full-screen NEW ITEM reveal itself.
    product_index = len(table)
    attribute_index = product_index + 1 if paint_id or title_id is not None else None

    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    insert_at = value_pos + old_length
    sd[insert_at:insert_at] = struct.pack("<i", product_index)
    struct.pack_into("<i", sd, length_pos, old_length + 4)
    struct.pack_into("<i", sd, value_pos, count + 1)

    shifted = [(kind, pos + 4, idx) for kind, pos, idx in table]
    product = product_blob(product_id, attribute_index, ident, added_timestamp)
    product_pos = len(sd) + 4
    sd.extend(product)
    shifted.append(("TAGame.OnlineProduct_TA", product_pos, product_index))
    if attribute_index is not None:
        attribute = simple_blob({"TitleId": title_id} if title_id is not None else {"PaintID": paint_id})
        attribute_pos = len(sd) + 4
        sd.extend(attribute)
        kind = "TAGame.ProductAttribute_TitleID_TA" if title_id is not None else "TAGame.ProductAttribute_Painted_TA"
        shifted.append((kind, attribute_pos, attribute_index))

    struct.pack_into("<i", header, 20, len(sd) + 4)
    table_payload = b"".join(
        write_ue3(kind) + struct.pack("<II", pos, idx)
        for kind, pos, idx in shifted)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(shifted)) + table_payload
    encrypted = aes_encrypt(payload)
    output.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)

    verified = parse_savedata(output)
    products = verified["properties"].get("OnlineProducts", [])
    obj = verified["objects"][product_index]
    if product_index not in products or obj.get("ProductID") != product_id:
        raise ValueError("Post-write inventory verification failed.")
    if attribute_index is not None:
        if obj.get("Attributes") != [attribute_index]:
            raise ValueError("Post-write product attribute verification failed.")
        attribute = verified["objects"][attribute_index]
        if title_id is not None:
            if attribute.get("__type") != "TAGame.ProductAttribute_TitleID_TA" or attribute.get("TitleId") != title_id:
                raise ValueError("Post-write title verification failed.")
        elif attribute.get("PaintID") != paint_id:
            raise ValueError("Post-write paint verification failed.")
    products_save = next(obj for obj in verified["objects"]
                         if obj.get("__type") == "TAGame.ProductsSave_TA")
    if notification_instance_id(ident) in products_save.get("OnlineProductInstanceIDs128", []):
        raise ValueError("The spawned item was incorrectly marked as already known.")
    if notification_instance_id(ident) in products_save.get("NewProductIDs128", []):
        raise ValueError("The spawned item was prematurely inserted into the reveal queue.")
    if products_save.get("LastUnlockDisplayId128") != previous_unlock_marker:
        raise ValueError("The previous new-item display marker was changed unexpectedly.")
    if base_product_id is not None and slot_index is not None:
        profile = verified["objects"][verified["properties"]["Profiles"][0]]
        loadout_save = next(verified["objects"][i] for i in profile["SaveObjects"]
                            if verified["objects"][i].get("__type") == "TAGame.ProfileLoadoutSave_TA")
        loadout_set = verified["objects"][loadout_save["EquippedLoadoutSet"]]
        if any(verified["objects"][i]["Products"][slot_index] != base_product_id
               for i in loadout_set["Loadouts"]):
            raise ValueError("Post-write equipped base verification failed.")
    return ident, added_timestamp, True


def build_many(path: Path, variants: list[tuple[int, int]], output: Path) -> tuple[list[tuple[int, int, int, int]], int]:
    """Add distinct ProductID/PaintID variants in a single verified rewrite."""
    unique_variants = list(dict.fromkeys(
        (product_id, paint_id)
        for product_id, paint_id in variants
        if product_id > 0 and 0 <= paint_id <= 18))
    header, sd, table = read_envelope(path)
    original = parse_savedata(path)

    existing_variants = {
        (int(product.get("ProductID", 0)), product_paint_id(original, product))
        for object_index in original["properties"].get("OnlineProducts", [])
        if isinstance(object_index, int) and 0 <= object_index < len(original["objects"])
        for product in [original["objects"][object_index]]
    }
    pending_variants = [variant for variant in unique_variants if variant not in existing_variants]
    if not pending_variants:
        if path.resolve() != output.resolve():
            shutil.copyfile(path, output)
        return [], len(unique_variants)

    products_save_index = next(
        i for i, obj in enumerate(original["objects"])
        if obj.get("__type") == "TAGame.ProductsSave_TA")
    products_save = original["objects"][products_save_index]
    previous_unlock_marker = products_save.get("LastUnlockDisplayId128")
    previous_new_ids = products_save.get("NewProductIDs128", [])

    added_timestamp = int(time.time())
    created = [
        (product_id, paint_id, new_instance_id_int(product_id), added_timestamp)
        for product_id, paint_id in pending_variants
    ]
    next_object_index = len(table)
    object_indexes = []
    for _, paint_id, _, _ in created:
        product_index = next_object_index
        next_object_index += 1
        paint_index = next_object_index if paint_id else None
        if paint_index is not None:
            next_object_index += 1
        object_indexes.append((product_index, paint_index))

    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    insert_at = value_pos + old_length
    refs = b"".join(struct.pack("<i", product_index)
                    for product_index, _ in object_indexes)
    sd[insert_at:insert_at] = refs
    struct.pack_into("<i", sd, length_pos, old_length + len(refs))
    struct.pack_into("<i", sd, value_pos, count + len(created))
    shifted = [
        (kind, pos + (len(refs) if pos > insert_at else 0), idx)
        for kind, pos, idx in table
    ]

    # A bulk import must not produce thousands of blocking NEW ITEM screens.
    # Mark the new instances as known while leaving NewProductIDs128 untouched.
    shifted = append_instance_array_many(
        sd, shifted, products_save_index, "OnlineProductInstanceIDs128",
        [ident for _, _, ident, _ in created], False)

    for (product_id, paint_id, ident, timestamp), (product_index, paint_index) in zip(created, object_indexes):
        product_pos = len(sd) + 4
        sd.extend(product_blob(product_id, paint_index, ident, timestamp))
        shifted.append(("TAGame.OnlineProduct_TA", product_pos, product_index))
        if paint_index is not None:
            paint_pos = len(sd) + 4
            sd.extend(simple_blob({"PaintID": paint_id}))
            shifted.append(("TAGame.ProductAttribute_Painted_TA", paint_pos, paint_index))

    struct.pack_into("<i", header, 20, len(sd) + 4)
    table_payload = b"".join(
        write_ue3(kind) + struct.pack("<II", pos, idx)
        for kind, pos, idx in shifted)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(shifted)) + table_payload
    encrypted = aes_encrypt(payload)
    output.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)

    verified = parse_savedata(output)
    inventory = set(verified["properties"].get("OnlineProducts", []))
    for (product_id, paint_id, _, _), (product_index, paint_index) in zip(created, object_indexes):
        if product_index not in inventory or verified["objects"][product_index].get("ProductID") != product_id:
            raise ValueError("Post-write bulk inventory verification failed.")
        product = verified["objects"][product_index]
        if paint_index is None:
            if product.get("Attributes", []):
                raise ValueError("Post-write unpainted inventory verification failed.")
        elif (product.get("Attributes") != [paint_index] or
              verified["objects"][paint_index].get("PaintID") != paint_id):
            raise ValueError("Post-write bulk paint verification failed.")
    verified_products_save = verified["objects"][products_save_index]
    verified_known = {
        numeric_instance_id(value)
        for value in verified_products_save.get("OnlineProductInstanceIDs128", [])
    }
    if any(ident not in verified_known for _, _, ident, _ in created):
        raise ValueError("Post-write bulk notification verification failed.")
    if verified_products_save.get("NewProductIDs128", []) != previous_new_ids:
        raise ValueError("The bulk import incorrectly queued a new-item popup.")
    if verified_products_save.get("LastUnlockDisplayId128") != previous_unlock_marker:
        raise ValueError("The previous new-item display marker was changed unexpectedly.")
    return created, len(unique_variants) - len(created)


def build_registered(path: Path, records: list[dict], output: Path) -> int:
    """Restore saved selections with stable IDs before the game loads its cache."""
    header, sd, table = read_envelope(path)
    original = parse_savedata(path)
    selected = {}
    first_reveals = set()
    for record in records:
        ident = uuid.UUID(str(record['InstanceID'])).int
        product_id = int(record['ProductID'])
        attributes = {str(value['Key']).lower(): value['Value'] for value in record.get('Attributes', [])}
        paint_id = int(attributes.get('painted', attributes.get('paintid', 0)))
        title_id = attributes.get('titleid')
        timestamp = int(record.get('AddedTimestamp', int(time.time())))
        if (not ident or not 0 < product_id <= 0x7fffffff or not 0 <= paint_id <= 18 or
                not 0 <= timestamp < (1 << 64)):
            raise ValueError('A registered item has an invalid product, instance, paint or timestamp.')
        if product_id == 3036:
            if (paint_id or not isinstance(title_id, str) or not title_id or len(title_id) > 256 or
                    any(ord(char) < 32 for char in title_id)):
                raise ValueError('A registered player title is missing its valid TitleId.')
        elif title_id is not None:
            raise ValueError('A title attribute was registered on a non-title product.')
        value = (product_id, paint_id, title_id, timestamp)
        if ident in selected and selected[ident] != value:
            raise ValueError('Conflicting registered items use the same instance ID.')
        selected[ident] = value
        if product_id == 3036 and record.get('RevealPending') is True: first_reveals.add(ident)
    active = {numeric_instance_id(original['objects'][index].get('InstanceID')): original['objects'][index]
              for index in original['properties'].get('OnlineProducts', [])}
    for ident in selected.keys() & active.keys():
        product_id, paint_id, title_id, _ = selected[ident]
        existing = active[ident]
        if (existing.get('ProductID') != product_id or product_paint_id(original, existing) != paint_id or
                (title_id is not None and product_title_id(original, existing) != title_id)):
            raise ValueError('A registered instance differs from its saved product. Restore the session before retrying.')
    pending = [(ident, value) for ident, value in selected.items() if ident not in active]
    products_save_index = next(index for index, value in enumerate(original['objects'])
                               if value.get('__type') == 'TAGame.ProductsSave_TA')
    old_known = [numeric_instance_id(value) for value in original['objects'][products_save_index].get('OnlineProductInstanceIDs128', [])]
    if not pending and not (first_reveals & set(old_known)):
        if path.resolve() != output.resolve(): shutil.copyfile(path, output)
        return 0
    products_save_index = next(index for index, value in enumerate(original['objects'])
                               if value.get('__type') == 'TAGame.ProductsSave_TA')
    next_index = len(table)
    indexes = []
    reusable = {}
    for index, product in enumerate(original['objects']):
        if product.get('__type') != 'TAGame.OnlineProduct_TA': continue
        ident = numeric_instance_id(product.get('InstanceID'))
        if ident not in selected or ident in active: continue
        product_id, paint_id, title_id, _ = selected[ident]
        if (product.get('ProductID') == product_id and product_paint_id(original, product) == paint_id and
                (title_id is None or product_title_id(original, product) == title_id)):
            reusable[ident] = index
    reused = set(reusable.values())
    for ident, (_, paint_id, title_id, _) in pending:
        if ident in reusable:
            indexes.append((reusable[ident], None)); continue
        product_index = next_index; next_index += 1
        attribute_index = next_index if paint_id or title_id is not None else None
        if attribute_index is not None: next_index += 1
        indexes.append((product_index, attribute_index))
    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from('<i', sd, value_pos)[0]
    insert_at = value_pos + old_length
    refs = b''.join(struct.pack('<i', product_index) for product_index, _ in indexes)
    sd[insert_at:insert_at] = refs
    struct.pack_into('<i', sd, length_pos, old_length + len(refs))
    struct.pack_into('<i', sd, value_pos, count + len(indexes))
    shifted = [(kind, position + (len(refs) if position > insert_at else 0), index)
               for kind, position, index in table]
    known = [ident for ident in old_known if ident not in first_reveals]
    known.extend(ident for ident, _ in pending if ident not in first_reveals and ident not in known)
    shifted = set_instance_array(sd, shifted, products_save_index, 'OnlineProductInstanceIDs128', known)
    for (ident, (product_id, paint_id, title_id, timestamp)), (product_index, attribute_index) in zip(pending, indexes):
        if product_index in reused: continue
        product_position = len(sd) + 4
        sd.extend(product_blob(product_id, attribute_index, ident, timestamp))
        shifted.append(('TAGame.OnlineProduct_TA', product_position, product_index))
        if attribute_index is not None:
            attribute_position = len(sd) + 4
            sd.extend(simple_blob({'TitleId': title_id} if title_id is not None else {'PaintID': paint_id}))
            kind = 'TAGame.ProductAttribute_TitleID_TA' if title_id is not None else 'TAGame.ProductAttribute_Painted_TA'
            shifted.append((kind, attribute_position, attribute_index))
    struct.pack_into('<i', header, 20, len(sd) + 4)
    payload = bytes(header) + bytes(sd) + struct.pack('<i', len(shifted)) + b''.join(
        write_ue3(kind) + struct.pack('<II', position, index) for kind, position, index in shifted)
    encrypted = aes_encrypt(payload)
    output.write_bytes(struct.pack('<II', len(encrypted), crc32(encrypted)) + encrypted)
    verified = parse_savedata(output)
    restored = {numeric_instance_id(verified['objects'][index].get('InstanceID')): verified['objects'][index]
                for index in verified['properties'].get('OnlineProducts', [])}
    for ident, (product_id, paint_id, title_id, _) in selected.items():
        product = restored.get(ident)
        if (product is None or product.get('ProductID') != product_id or product_paint_id(verified, product) != paint_id or
                (title_id is not None and product_title_id(verified, product) != title_id)):
            raise ValueError('Registered inventory failed stable instance, product or attribute verification.')
    checked_known = {numeric_instance_id(value) for value in verified['objects'][products_save_index].get('OnlineProductInstanceIDs128', [])}
    if first_reveals & checked_known: raise ValueError('A new title was marked already seen before its first launch.')
    for ident, product in active.items():
        if restored.get(ident) != product: raise ValueError('Preparing spawned items changed an existing inventory product.')
    if verified['properties'].get('Credits') != original['properties'].get('Credits'):
        raise ValueError('Preparing spawned items changed saved credits.')
    return len(pending)


def remove_instance(path: Path, instance_hex: str, output: Path) -> tuple[int, int]:
    """Remove one local product reference while preserving all existing objects.

    Rocket League's root OnlineProducts array owns inventory membership. The
    serialized product objects can safely remain unreferenced; avoiding an
    object-table renumber keeps every unrelated save object byte-for-byte
    intact.
    """
    normalized = instance_hex.strip().lower().replace("-", "")
    if len(normalized) != 32:
        raise ValueError("The local item instance ID must contain 32 hexadecimal characters.")
    try:
        wanted = int(normalized, 16)
    except ValueError as exc:
        raise ValueError("The local item instance ID is not hexadecimal.") from exc

    header, sd, table = read_envelope(path)
    target_index = None
    product_id = 0
    for object_index, product in online_product_records(path):
        if numeric_instance_id(product.get("InstanceID")) == wanted:
            target_index = object_index
            product_id = int(product.get("ProductID", 0))
            break
    if target_index is None:
        raise ValueError("The selected local item is no longer present in the Rocket League save.")

    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    refs = list(struct.unpack_from(f"<{count}i", sd, value_pos + 4)) if count else []
    try:
        position = refs.index(target_index)
    except ValueError as exc:
        raise ValueError("The selected local item is missing from the inventory index.") from exc
    remove_at = value_pos + 4 + position * 4
    del sd[remove_at:remove_at + 4]
    struct.pack_into("<i", sd, length_pos, old_length - 4)
    struct.pack_into("<i", sd, value_pos, count - 1)
    shifted = [(kind, pos - 4 if pos > remove_at else pos, idx) for kind, pos, idx in table]

    struct.pack_into("<i", header, 20, len(sd) + 4)
    table_payload = b"".join(write_ue3(kind) + struct.pack("<II", pos, idx)
                             for kind, pos, idx in shifted)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(shifted)) + table_payload
    encrypted = aes_encrypt(payload)
    output.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)
    _, verified_sd, _ = read_envelope(output)
    _, verified_value, _ = find_online_products(verified_sd)
    verified_count = struct.unpack_from("<i", verified_sd, verified_value)[0]
    verified_refs = struct.unpack_from(f"<{verified_count}i", verified_sd, verified_value + 4) if verified_count else ()
    if target_index in verified_refs:
        raise ValueError("Post-write inventory removal verification failed.")
    return product_id, wanted


def remove_instances(path: Path, instance_hexes: list[str], output: Path) -> int:
    """Remove many RocketSwap instances with one parse, rewrite, and verification."""
    wanted: set[int] = set()
    for value in instance_hexes:
        normalized = str(value).strip().lower().replace("-", "")
        if len(normalized) != 32:
            continue
        try:
            wanted.add(int(normalized, 16))
        except ValueError:
            continue
    if not wanted:
        raise ValueError("The bulk removal list contains no valid instance IDs.")

    header, sd, table = read_envelope(path)
    targets: set[int] = set()
    for object_index, product in online_product_records(path):
        if numeric_instance_id(product.get("InstanceID")) in wanted:
            targets.add(object_index)

    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    refs = list(struct.unpack_from(f"<{count}i", sd, value_pos + 4)) if count else []
    removed_positions = [value_pos + 4 + index * 4
                         for index, object_index in enumerate(refs)
                         if object_index in targets]
    kept = [object_index for object_index in refs if object_index not in targets]
    refs_start = value_pos + 4
    refs_end = refs_start + count * 4
    sd[refs_start:refs_end] = struct.pack(f"<{len(kept)}i", *kept) if kept else b""
    removed_bytes = len(removed_positions) * 4
    struct.pack_into("<i", sd, length_pos, old_length - removed_bytes)
    struct.pack_into("<i", sd, value_pos, len(kept))
    shifted = [(kind, pos - 4 * bisect.bisect_left(removed_positions, pos), idx)
               for kind, pos, idx in table]

    struct.pack_into("<i", header, 20, len(sd) + 4)
    table_payload = b"".join(write_ue3(kind) + struct.pack("<II", pos, idx)
                             for kind, pos, idx in shifted)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(shifted)) + table_payload
    encrypted = aes_encrypt(payload)
    output.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)

    _, verified_sd, _ = read_envelope(output)
    _, verified_value, _ = find_online_products(verified_sd)
    verified_count = struct.unpack_from("<i", verified_sd, verified_value)[0]
    remaining = struct.unpack_from(f"<{verified_count}i", verified_sd, verified_value + 4) if verified_count else ()
    if any(object_index in targets for object_index in remaining):
        raise ValueError("Post-write bulk inventory removal verification failed.")
    return len(removed_positions)


def remove_local_product_state(instance_hex: str) -> None:
    remove_local_product_states([instance_hex])


def remove_local_product_states(instance_hexes: list[str]) -> None:
    normalized = {str(value).strip().lower().replace('-', '') for value in instance_hexes}
    local = os.environ.get('LOCALAPPDATA')
    if not local or not normalized:
        return
    folder = Path(local) / 'RocketSwapRS'
    registry = folder / 'spawned-local-products.json'
    local_product_registry.update(registry, lambda products:
        [entry for entry in products if not isinstance(entry, dict) or
         str(entry.get('InstanceID', '')).lower().replace('-', '') not in normalized])
    pending = folder / 'pending-local-product.json'
    if pending.is_file():
        loaded = json.loads(pending.read_text(encoding='utf-8'))
        if str(loaded.get('InstanceID', '')).lower().replace('-', '') in normalized:
            pending.unlink(missing_ok=True)


def detect_owned_product_ids(path: Path) -> list[int]:
    """Return real owned ProductIDs, excluding items generated by RocketSwap."""
    spawned_instances: set[int] = set()
    local = os.environ.get("LOCALAPPDATA")
    registry = Path(local) / "RocketSwapRS" / "spawned-local-products.json" if local else None
    if registry and registry.is_file():
        try:
            loaded = json.loads(registry.read_text(encoding="utf-8"))
            if isinstance(loaded, list):
                for entry in loaded:
                    if not isinstance(entry, dict):
                        continue
                    normalized = str(entry.get("InstanceID", "")).strip().lower().replace("-", "")
                    if len(normalized) == 32:
                        try:
                            spawned_instances.add(int(normalized, 16))
                        except ValueError:
                            pass
        except (OSError, json.JSONDecodeError):
            pass
    owned: set[int] = set()
    for _, product in online_product_records(path):
        if numeric_instance_id(product.get("InstanceID")) in spawned_instances:
            continue
        try:
            product_id = int(product.get("ProductID", 0))
        except (TypeError, ValueError):
            product_id = 0
        if product_id > 0:
            owned.add(product_id)
    return sorted(owned)


def detect_owned_title_ids(path: Path) -> list[str]:
    """Return the TitleId attributes attached to owned title products."""
    parsed = parse_savedata(path)
    objects = parsed["objects"]
    owned: set[str] = set()
    for object_index in parsed["properties"].get("OnlineProducts", []):
        if not isinstance(object_index, int) or not 0 <= object_index < len(objects):
            continue
        product = objects[object_index]
        if product.get("ProductID") != 3036:
            continue
        for attribute_index in product.get("Attributes", []):
            if not isinstance(attribute_index, int) or not 0 <= attribute_index < len(objects):
                continue
            title_id = objects[attribute_index].get("TitleId", "")
            if isinstance(title_id, str) and title_id:
                owned.add(title_id)
    return sorted(owned, key=str.casefold)


def local_product_document(product_id: int, paint_id: int, ident: int,
                           added_timestamp: int, title_id: str | None = None) -> dict:
    attributes = ([{"Key": "TitleId", "Value": title_id}] if title_id is not None else
                  [] if paint_id == 0 else [{"Key": "Painted", "Value": paint_id}])
    return {
        "ProductID": product_id,
        # PsyNet serializes ProductInstanceID values as a 32-character GUID
        # (without dashes), not as a base-10 128-bit integer. Sending decimal
        # made Rocket League overflow the value and import a sign-extended
        # second inventory instance instead of recognizing the save instance.
        "InstanceID": uuid.UUID(int=ident).hex,
        "Attributes": attributes,
        "SeriesID": 1,
        "AddedTimestamp": added_timestamp,
        "UpdatedTimestamp": added_timestamp,
    }


def product_variant_key(document: dict) -> tuple:
    try:
        product_id = int(document.get("ProductID", 0))
    except (TypeError, ValueError):
        product_id = 0
    paint_id = 0
    title_id = ""
    attributes = document.get("Attributes", [])
    if isinstance(attributes, list):
        for attr in attributes:
            if not isinstance(attr, dict):
                continue
            key = attr.get("Key")
            value = attr.get("Value")
            if key == "Painted":
                try:
                    paint_id = int(value)
                except (TypeError, ValueError):
                    paint_id = 0
            elif key == "TitleId" and value is not None:
                title_id = str(value)
    return product_id, paint_id, title_id


def write_local_product_state(product_id: int, paint_id: int, ident: int,
                              added_timestamp: int, queue_popup: bool,
                              title_id: str | None = None) -> Path:
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        raise RuntimeError("LOCALAPPDATA is unavailable; the popup delivery could not be queued.")
    path = Path(local) / "RocketSwapRS" / "pending-local-product.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    document = local_product_document(product_id, paint_id, ident, added_timestamp, title_id)
    if queue_popup:
        staged = path.with_suffix(".stage")
        staged.write_text(json.dumps(document, separators=(",", ":")), encoding="utf-8")
        staged.replace(path)
    else:
        # An identical variant already exists, so there is no new item to
        # reveal. Never leave a different product's one-shot reveal behind:
        # that made selecting an existing Titanium White item display an older
        # different paint popup on the next launch even though the selected
        # variant was already present.
        path.unlink(missing_ok=True)

    # The one-shot file above drives the NEW ITEM reveal. Keep a separate
    # registry so equipped local instances can be returned again whenever
    # Rocket League validates a loadout after a join, goal, or demolition.
    registry = path.with_name("spawned-local-products.json")
    wanted_variant = product_variant_key(document)
    local_product_registry.update(registry, lambda products:
        [entry for entry in products if product_variant_key(entry) != wanted_variant] + [document])
    return path


def write_local_product_states(created: list[tuple[int, int, int, int]]) -> Path:
    """Update the local proxy registry once for a completed bulk import."""
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        raise RuntimeError("LOCALAPPDATA is unavailable; local items could not be registered.")
    folder = Path(local) / "RocketSwapRS"
    folder.mkdir(parents=True, exist_ok=True)
    pending = folder / "pending-local-product.json"
    pending.unlink(missing_ok=True)
    registry = folder / "spawned-local-products.json"
    documents = [local_product_document(product_id, paint_id, ident, timestamp)
                 for product_id, paint_id, ident, timestamp in created]
    variants = {product_variant_key(document) for document in documents}
    local_product_registry.update(registry, lambda products:
        [entry for entry in products if product_variant_key(entry) not in variants] + documents)
    return registry


def remove_registered_instances(instances: list[str], selected_save: Path | None = None) -> tuple[int, str]:
    if selected_save:read_save(selected_save)
    local = os.environ.get('LOCALAPPDATA')
    if not local:
        raise OSError('Local AppData is unavailable.')
    wanted = {uuid.UUID(str(value)).hex for value in instances}
    registry = Path(local) / 'RocketSwapRS/spawned-local-products.json'
    records = local_product_registry.update(registry)
    registered = sum(str(value.get('InstanceID', '')).replace('-', '').lower() in wanted
                     for value in records if isinstance(value, dict))
    backup = ''
    removed = 0
    try:
        source = selected_save or locate_latest_save()
    except FileNotFoundError:
        source = None
    if source:
        import session_recovery
        import save_recovery_targets as targets
        root=registry.parent
        removed=session_recovery.restore_inventory(root,source,only_instances=wanted)
        import save_profiles
        record=next((r for r in targets.records(root) if r['source']==save_profiles.canonical(source)),None)
        if record:backup=record.get('backup','')
    remove_local_product_states(list(wanted))
    return max(registered, removed), backup


def register_local_variants(variants: list[tuple[int, int, str | None]]) -> tuple[int, int]:
    local = os.environ.get('LOCALAPPDATA')
    if not local:
        raise OSError('Local AppData is unavailable; items could not be registered.')
    registry = Path(local) / 'RocketSwapRS/spawned-local-products.json'
    added = 0
    seen = set()
    def merge(products):
        nonlocal added
        by_variant = {product_variant_key(entry): entry for entry in products if isinstance(entry, dict)}
        for product_id, paint_id, title_id in variants:
            if product_id <= 0 or not 0 <= paint_id <= 18:
                raise ValueError('Invalid product or paint.')
            if product_id == 3036 and (paint_id != 0 or not title_id or len(title_id) > 256 or
                    any(ord(char) < 32 for char in title_id)):
                raise ValueError('Choose a valid catalogue title.')
            document = local_product_document(product_id, paint_id, new_instance_id_int(product_id), int(time.time()), title_id)
            document['DeliveryPending'] = True
            if product_id == 3036: document['RevealPending'] = True
            stackable_drop = is_fake_drop_product(product_id) and paint_id == 0 and not title_id
            if stackable_drop:
                document['SeriesID'] = 0
                products.append(document)
                added += 1
                continue
            key = product_variant_key(document)
            if key in seen:
                continue
            seen.add(key)
            if key not in by_variant:
                products.append(document)
                by_variant[key] = document
                added += 1
        return products
    local_product_registry.update(registry, merge)
    return added, max(0, len(seen) - added)


def result_json(document,**options):
    import save_profiles
    document.setdefault('saveDiagnostics',save_profiles.current().diagnostics)
    return json.dumps(document,**options)


def main() -> int:
    parser = argparse.ArgumentParser()
    operation = parser.add_mutually_exclusive_group(required=True)
    operation.add_argument("--product-id", type=int)
    operation.add_argument("--product-ids-file", type=Path)
    operation.add_argument("--remove-instance")
    operation.add_argument("--remove-instances-file", type=Path)
    operation.add_argument("--list-owned", action="store_true")
    operation.add_argument("--list-owned-titles", action="store_true")
    operation.add_argument("--restore-session", action="store_true")
    operation.add_argument("--prepare-session", action="store_true")
    operation.add_argument("--watch-session", type=int)
    operation.add_argument("--capture-car-preset", type=Path)
    operation.add_argument("--list-car-presets", type=Path)
    operation.add_argument("--apply-car-preset", type=Path)
    operation.add_argument("--list-save-profiles", action="store_true")
    parser.add_argument("--platform",choices=('auto','steam','epic','heroic'),default='auto')
    parser.add_argument("--account-id",default='')
    parser.add_argument("--profile",default='')
    parser.add_argument("--documents-root",type=Path,action='append',default=[])
    parser.add_argument("--ready-event", default="")
    parser.add_argument("--watch-child", action="store_true")
    parser.add_argument("--paint", default="none")
    parser.add_argument("--title-id")
    parser.add_argument("--save", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--register-only", action="store_true")
    parser.add_argument("--equip-base-product", type=int)
    parser.add_argument("--slot-index", type=int)
    parser.add_argument("--static-base", action="store_true")
    args = parser.parse_args()
    import save_profiles
    save_profiles.configure(args.platform,args.account_id,args.profile,args.documents_root)
    if args.save:read_save(args.save)
    if args.list_save_profiles:
        result=save_profiles.profile_list()
        result['saveDiagnostics']=save_profiles.current().diagnostics
        print(result_json(result))
        return 0
    if args.capture_car_preset or args.apply_car_preset or args.list_car_presets:
        import car_preset
        path = args.capture_car_preset or args.apply_car_preset or args.list_car_presets
        if path.stat().st_size > 131072: raise ValueError('The car preset request is too large.')
        request = json.loads(path.read_text(encoding='utf-8-sig'))
        if args.list_car_presets:
            import game_preset_slots
            result = game_preset_slots.list_slots(args.save)
        else:
            result = car_preset.capture(request, args.save) if args.capture_car_preset else car_preset.apply(request, args.save)
        print(result_json(result))
        return 0
    if args.restore_session or args.prepare_session or args.watch_session is not None:
        import session_recovery
        if args.watch_session is not None:
            if args.watch_child: session_recovery.watch_session(args.watch_session, args.ready_event)
            else: session_recovery.launch_watch(args.watch_session, args.ready_event)
        elif args.prepare_session: print(result_json(session_recovery.prepare_session(args.save)))
        else: print(result_json(session_recovery.restore_session(args.save)))
        return 0
    if args.product_id is not None and args.product_id <= 0:
        parser.error("--product-id must be positive")
    if args.product_ids_file is not None and not args.apply:
        parser.error("--product-ids-file requires --apply")
    if args.remove_instance and not args.apply:
        parser.error("--remove-instance requires --apply")
    if args.remove_instances_file is not None and not args.apply:
        parser.error("--remove-instances-file requires --apply")
    if args.remove_instances_file is not None:
        loaded = json.loads(args.remove_instances_file.read_text(encoding="utf-8"))
        if not isinstance(loaded, list):
            raise ValueError("The bulk removal file must contain a JSON array.")
        instances = [str(value) for value in loaded]
        removed, backup = remove_registered_instances(instances, args.save)
        print(result_json({'success': True, 'removed': removed, 'backup': backup}))
        return 0
    if args.remove_instance:
        removed, backup = remove_registered_instances([args.remove_instance], args.save)
        print(result_json({'success': True, 'removed': removed, 'backup': backup}))
        return 0
    if args.list_owned:
        source = args.save or locate_latest_save()
        if not source.is_file():
            raise FileNotFoundError(source)
        owned = detect_owned_product_ids(source)
        print(result_json({"success": True, "ownedProductIds": owned}, separators=(",", ":")))
        return 0
    if args.list_owned_titles:
        source = args.save or locate_latest_save()
        if not source.is_file():
            raise FileNotFoundError(source)
        owned = detect_owned_title_ids(source)
        print(result_json({"success": True, "ownedTitleIds": owned}, separators=(",", ":")))
        return 0
    if args.product_ids_file is not None:
        loaded = json.loads(args.product_ids_file.read_text(encoding="utf-8"))
        if not isinstance(loaded, list):
            raise ValueError("The bulk item file must contain a JSON array.")
        variants = []
        for value in loaded:
            if not isinstance(value, dict):
                raise ValueError("Every bulk item must contain productId and paintId.")
            product_id = value.get("productId")
            paint_id = value.get("paintId")
            if (not isinstance(product_id, int) or isinstance(product_id, bool) or
                    not isinstance(paint_id, int) or isinstance(paint_id, bool) or
                    product_id <= 0 or not 0 <= paint_id <= 18):
                raise ValueError("Every bulk item needs a positive productId and paintId from 0 to 18.")
            if product_id == 3036:
                raise ValueError("Player titles require a TitleId and the separate title spawn action.")
            variants.append((product_id, paint_id))
        if not variants:
            raise ValueError("The bulk item file did not contain any variants.")
        if args.register_only:
            added, skipped = register_local_variants([(product, paint, None) for product, paint in variants])
            print(result_json({'success': True, 'added': added, 'skipped': skipped, 'queued': True}))
            return 0
        source = args.save or locate_latest_save()
        if not source.is_file():
            raise FileNotFoundError(source)
        import save_mutation
        (created,skipped),backup=save_mutation.apply(source,
            lambda stage:build_many(source,variants,stage),
            lambda result:write_local_product_states(result[0]) if result[0] else None)
        registry=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS/spawned-local-products.json' if created else None
        print(result_json({
            "success": True,
            "added": len(created),
            "skipped": skipped,
            "backup": str(backup),
            "registry": str(registry) if registry else "",
        }, separators=(",", ":")))
        return 0
    paint_key = args.paint.strip().lower().replace("_", " ").replace("-", " ")
    if paint_key.isdigit():
        paint_id = int(paint_key)
    elif paint_key in PAINTS:
        paint_id = PAINTS[paint_key]
    else:
        parser.error(f"unknown paint: {args.paint}")
    if not 0 <= paint_id <= 18:
        parser.error("paint ID must be from 0 to 18")
    if args.title_id is not None:
        if (args.product_id != 3036 or paint_id != 0 or not args.title_id or
                len(args.title_id) > 256 or any(ord(char) < 32 for char in args.title_id)):
            parser.error("--title-id requires an unpainted player title and a valid catalogue TitleId")
    elif args.product_id == 3036:
        parser.error("player title ProductID 3036 requires --title-id")
    if (args.equip_base_product is None) != (args.slot_index is None):
        parser.error("--equip-base-product and --slot-index must be used together")
    if args.slot_index is not None and not 0 <= args.slot_index < 28:
        parser.error("--slot-index must be from 0 to 27")

    if args.register_only:
        added, skipped = register_local_variants([(args.product_id, paint_id, args.title_id)])
        print(result_json({'success': True, 'added': added, 'skipped': skipped, 'queued': True}))
        return 0
    source = args.save or locate_latest_save()
    if not source.is_file():
        raise FileNotFoundError(source)
    output = args.output or (source if args.apply else HERE / "preview.save")
    if args.apply:
        import save_mutation
        (ident,added_timestamp,created),backup=save_mutation.apply(source,
            lambda stage:build(source,args.product_id,paint_id,stage,
                args.equip_base_product,args.slot_index,args.static_base,args.title_id),
            lambda result:write_local_product_state(args.product_id,paint_id,result[0],result[1],True,args.title_id) if result[2] else None)
        if created:
            pending=Path(os.environ['LOCALAPPDATA'])/'RocketSwapRS/pending-local-product.json'
            print(f"Added ProductID {args.product_id} ({args.paint}); backup: {backup}; popup: {pending}")
        else:
            # An existing real item must never become locally owned just
            # because this diagnostic command found the same variant.
            print(f"ProductID {args.product_id} ({args.paint}) already exists; no duplicate was added.")
    else:
        build(source, args.product_id, paint_id, output,
              args.equip_base_product, args.slot_index, args.static_base, args.title_id)
        print(f"Verified preview: {output}")
    return 0


def report_save_evidence(details):
    return {key: report_save_evidence(value) if isinstance(value, dict) else value
            for key, value in details.items() if key not in ('filename', 'profile')}


def save_failure_reason(error, diagnostics):
    evidence = report_save_evidence(error.diagnostic())
    encoded = json.dumps(evidence, separators=(',', ':'))
    skipped_events = {'legacy_save_skipped', 'unrelated_profile_skipped', 'skipped_snapshot', 'skipped_family_snapshot'}
    counts = Counter((entry['outcome'], entry['stage']) for entry in diagnostics if entry['event'] in skipped_events)
    skipped = []
    for (outcome, stage), count in counts.most_common(3):
        skipped.append(dict(outcome=outcome, stage=stage, count=count))
        candidate = json.dumps({**evidence, 'skippedSaves': skipped}, separators=(',', ':'))
        # Leave room for the desktop's operation and helper identity. Include
        # only complete summaries so a long list cannot crowd out the cause.
        if len(candidate) > 510:
            break
        encoded = candidate
    return encoded


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SaveProblem as exc:
        import save_profiles
        diagnostics = save_profiles.current().diagnostics
        print(result_json(dict(success=False,message=str(exc),outcome=exc.outcome,
                             technicalReason=save_failure_reason(exc, diagnostics), saveDiagnostics=diagnostics)))
        raise SystemExit(1)
    except GameProcessBlocked as exc:
        print(result_json(dict(success=False, message=str(exc),
                               technicalReason=json.dumps(exc.diagnostic(), separators=(',', ':')))))
        raise SystemExit(1)
    except PermissionError as exc:
        from nixwrap.save_file._validation import PUBLIC
        print(result_json({'success':False,'message':PUBLIC['temporarily_unavailable'],
                           'technicalReason':traceback.format_exc(limit=12)}))
        raise SystemExit(1)
    except (OSError, ValueError, struct.error) as exc:
        print(result_json({"success": False, "message": str(exc),
                          "technicalReason": traceback.format_exc(limit=12)}))
        raise SystemExit(1)
    except Exception:
        # Schema/runtime failures must still produce the structured response
        # consumed by the desktop app. Never turn them into apparent success.
        print(result_json({"success": False,
                          "message": "Inventory session recovery could not finish. Close Rocket League and restart RocketSwap; use Settings > Repair if it repeats. [RS-R04]",
                          "technicalReason": traceback.format_exc(limit=12)}))
        raise SystemExit(1)
