#!/usr/bin/env python3
"""Remove one exact duplicate OnlineProduct instance without rebuilding a save."""

from __future__ import annotations

import argparse
import shutil
import struct
from datetime import datetime
from pathlib import Path

from spawn_item import (
    _parse_value,
    aes_encrypt,
    crc32,
    find_online_products,
    notification_instance_id,
    numeric_instance_id,
    parse_savedata,
    read_envelope,
    read_ue3,
    serialize_property_stream,
    write_ue3,
)


def shift_table(table, position: int, delta: int):
    return [(kind, pos + (delta if pos > position else 0), index)
            for kind, pos, index in table]


def remove_inventory_reference(sd: bytearray, table, object_index: int):
    length_pos, value_pos, old_length = find_online_products(sd)
    count = struct.unpack_from("<i", sd, value_pos)[0]
    values = list(struct.unpack_from(f"<{count}i", sd, value_pos + 4))
    try:
        occurrence = values.index(object_index)
    except ValueError as error:
        raise ValueError("The duplicate was not referenced by OnlineProducts.") from error
    remove_at = value_pos + 4 + occurrence * 4
    del sd[remove_at:remove_at + 4]
    struct.pack_into("<i", sd, length_pos, old_length - 4)
    struct.pack_into("<i", sd, value_pos, count - 1)
    return shift_table(table, remove_at, -4)


def remove_known_instance(sd: bytearray, table, products_save_index: int, ident: int):
    entry = next(((kind, pos, index) for kind, pos, index in table
                  if index == products_save_index), None)
    if entry is None:
        raise ValueError("ProductsSave_TA is missing from the object table.")
    cursor = entry[1]
    wanted = serialize_property_stream(notification_instance_id(ident))
    while True:
        name, after_name = read_ue3(sd, cursor)
        if name == "None":
            return table
        tag, after_tag = read_ue3(sd, after_name)
        length = struct.unpack_from("<i", sd, after_tag)[0]
        value = after_tag + 8
        if name == "OnlineProductInstanceIDs128" and tag == "ArrayProperty":
            count = struct.unpack_from("<i", sd, value)[0]
            payload_start = value + 4
            payload_end = value + length
            relative = bytes(sd[payload_start:payload_end]).find(wanted)
            if relative < 0:
                return table
            remove_at = payload_start + relative
            del sd[remove_at:remove_at + len(wanted)]
            struct.pack_into("<i", sd, after_tag, length - len(wanted))
            struct.pack_into("<i", sd, value, count - 1)
            return shift_table(table, remove_at, -len(wanted))
        _, cursor = _parse_value(sd, value, tag, length)


def repair(path: Path, product_id: int, remove_ident: int):
    parsed = parse_savedata(path)
    products = parsed["properties"].get("OnlineProducts", [])
    target_index = next((index for index in products
                         if parsed["objects"][index].get("ProductID") == product_id
                         and numeric_instance_id(parsed["objects"][index].get("InstanceID")) == remove_ident), None)
    if target_index is None:
        raise ValueError(f"ProductID {product_id} instance {remove_ident} was not found.")
    products_save_index = next(index for index, value in enumerate(parsed["objects"])
                               if value.get("__type") == "TAGame.ProductsSave_TA")

    header, sd, table = read_envelope(path)
    table = remove_inventory_reference(sd, table, target_index)
    table = remove_known_instance(sd, table, products_save_index, remove_ident)

    struct.pack_into("<i", header, 20, len(sd) + 4)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(table))
    for kind, position, index in table:
        payload += write_ue3(kind) + struct.pack("<II", position, index)
    encrypted = aes_encrypt(payload)

    backup_dir = path.parent / "RocketSwap Backups"
    backup_dir.mkdir(exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    backup = backup_dir / f"{path.stem}-before-dedupe-{stamp}.save"
    shutil.copy2(path, backup)
    staged = path.with_suffix(".dedupe-stage")
    staged.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)

    verified = parse_savedata(staged)
    remaining = [numeric_instance_id(verified["objects"][index].get("InstanceID"))
                 for index in verified["properties"].get("OnlineProducts", [])
                 if verified["objects"][index].get("ProductID") == product_id]
    if remove_ident in remaining or len(remaining) != 1:
        staged.unlink(missing_ok=True)
        raise ValueError(f"Repair verification failed; remaining instances: {remaining}")
    staged.replace(path)
    return backup, remaining[0]


def repair_keep(path: Path, product_id: int, keep_ident: int):
    """Keep one exact instance and remove every duplicate of the ProductID."""
    parsed = parse_savedata(path)
    products = parsed["properties"].get("OnlineProducts", [])
    matching = [
        (index, numeric_instance_id(parsed["objects"][index].get("InstanceID")))
        for index in products
        if parsed["objects"][index].get("ProductID") == product_id
    ]
    if keep_ident not in [ident for _, ident in matching]:
        raise ValueError(f"ProductID {product_id} keep instance {keep_ident} was not found.")
    removals = [(index, ident) for index, ident in matching if ident != keep_ident]
    if not removals:
        return None, keep_ident, 0

    products_save_index = next(index for index, value in enumerate(parsed["objects"])
                               if value.get("__type") == "TAGame.ProductsSave_TA")
    header, sd, table = read_envelope(path)
    for object_index, ident in removals:
        table = remove_inventory_reference(sd, table, object_index)
        table = remove_known_instance(sd, table, products_save_index, ident)

    struct.pack_into("<i", header, 20, len(sd) + 4)
    payload = bytes(header) + bytes(sd) + struct.pack("<i", len(table))
    for kind, position, index in table:
        payload += write_ue3(kind) + struct.pack("<II", position, index)
    encrypted = aes_encrypt(payload)

    backup_dir = path.parent / "RocketSwap Backups"
    backup_dir.mkdir(exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    backup = backup_dir / f"{path.stem}-before-dedupe-all-{stamp}.save"
    shutil.copy2(path, backup)
    staged = path.with_suffix(".dedupe-stage")
    staged.write_bytes(struct.pack("<II", len(encrypted), crc32(encrypted)) + encrypted)

    verified = parse_savedata(staged)
    remaining = [numeric_instance_id(verified["objects"][index].get("InstanceID"))
                 for index in verified["properties"].get("OnlineProducts", [])
                 if verified["objects"][index].get("ProductID") == product_id]
    if remaining != [keep_ident]:
        staged.unlink(missing_ok=True)
        raise ValueError(f"Repair verification failed; remaining instances: {remaining}")
    staged.replace(path)
    return backup, keep_ident, len(removals)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("save", type=Path)
    parser.add_argument("--product-id", type=int, required=True)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--remove-instance", type=int)
    action.add_argument("--keep-instance", type=int)
    args = parser.parse_args()
    if args.keep_instance is not None:
        backup, remaining, removed = repair_keep(
            args.save, args.product_id, args.keep_instance)
        print(f"Repaired {args.save}; backup: {backup}; removed: {removed}; remaining instance: {remaining}")
    else:
        backup, remaining = repair(args.save, args.product_id, args.remove_instance)
        print(f"Repaired {args.save}; backup: {backup}; remaining instance: {remaining}")


if __name__ == "__main__":
    main()
