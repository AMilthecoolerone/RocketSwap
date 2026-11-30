"""Rocket League .save file I/O.

Decrypts, parses, and (optionally) re-encrypts SaveData files.
"""

from __future__ import annotations

import json
import struct
import sys
from pathlib import Path
from typing import Any

from nixwrap.save_file._crypto import (
    AES_KEY, CRC_SEED, OBJHEADER,
    crc32, aes_decrypt, aes_encrypt,
)
from nixwrap.save_file._binary_parser import read_ue3, parse_property_stream
from nixwrap.save_file._binary_serializer import write_ue3, serialize_property_stream


# Decrypt & Parse

def parse_savedata(filepath: str | Path,
                   check_crc: bool = True) -> dict[str, Any]:
    """Decrypt and parse a Rocket League .save file.

    Returns a raw dict with keys:
        file_info, header, object_types, properties, objects
    """
    # All consumers use the same validated immutable snapshot. A CRC mismatch
    # or swallowed object error is never eligible for mutation.
    from nixwrap.save_file._validation import parsed_save
    return parsed_save(filepath)


# Re-encrypt (EXPERIMENTAL)

def assemble_savedata(data: dict[str, Any], output_path: str | Path) -> None:
    """Serialize a parsed save-data dict back into a .save file.

    EXPERIMENTAL. Round-tripped files may differ in size from the
    original. It is not guaranteed that the game will accept the
    re-encrypted file.
    """
    hdr = data["header"]
    vi = hdr["version_info"]
    ot = data["object_types"]
    props = data["properties"]
    objects = data["objects"]

    prop_bytes = serialize_property_stream(props)
    prop_len = len(prop_bytes) + 4   # + OBJHEADER

    obj_blobs = []
    for obj in objects:
        oprops = {k: v for k, v in obj.items() if k != "__type"}
        obj_blobs.append(serialize_property_stream(oprops))

    sd = struct.pack('<I', OBJHEADER) + prop_bytes
    if obj_blobs:
        new_ot: list[dict[str, Any]] = []
        pos = prop_len
        for i, blob in enumerate(obj_blobs):
            fp = pos
            pos += 4 + len(blob)
            new_ot.append({
                "type": ot[i]["type"],
                "object_index": ot[i]["object_index"],
                "file_position": fp + 4,
            })
            sd += struct.pack('<I', OBJHEADER) + blob
        ot = new_ot

    savedata_len = len(sd) + 4

    buf  = struct.pack('<I', 0xF005BA11)
    buf += struct.pack('<I', 0x7FFFFFFF)
    buf += struct.pack('<iii', vi["engine_version"],
                       vi["licensee_version"], vi["type_version"])
    buf += struct.pack('<i', savedata_len)
    buf += sd
    buf += struct.pack('<i', len(ot))
    for o in ot:
        buf += write_ue3(o["type"])
        buf += struct.pack('<I', o["file_position"])
        buf += struct.pack('<I', o["object_index"])

    encrypted = aes_encrypt(buf)
    crc = crc32(encrypted)
    out  = struct.pack('<I', len(encrypted))
    out += struct.pack('<I', crc)
    out += encrypted

    with open(output_path, 'wb') as f:
        f.write(out)


# Convenience

def save_to_json(data: dict[str, Any], output_path: str | Path,
                 compact: bool = False) -> None:
    """Write parsed save data to a JSON file."""
    indent = None if compact else 2
    with open(output_path, 'w', encoding='utf-8') as f:
        json.dump(data, f, indent=indent, ensure_ascii=False)
