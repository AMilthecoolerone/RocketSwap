"""Online-safe Match Map Override with fast chunk-preserving source-key, forced-package & NetIndex aliasing."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from dataclasses import replace
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import uuid

import native_avatar as avatar
import rl_upk_editor as editor
from rocketswap_car_colors_patcher import (
    _arena_audio_banks,
    _arena_boost_actors,
)

CACHE_VERSION = 'v7'
RF_HAS_STACK = 0x0200000000000000

EXCLUDED_PREFIXES = (
    'labs_', 'menu_', 'bg_', 'ko_', 'hoops', 'shattershot', 'throwback',
    'haunted', 'basketball', 'hockey', 'dropshot', 'godball', 'rs_lobby_',
)
EXCLUDED_SUBSTRINGS = ('_art_', '_fx_', '_signs', '_oob', '_vfx', 'mapimage')


def _guid_offset(data: bytes | bytearray) -> int:
    if len(data) < 80 or struct.unpack_from('<I', data, 0)[0] != 0x9E2A83C1:
        raise ValueError('Invalid Unreal package header')
    length = struct.unpack_from('<i', data, 12)[0]
    folder_bytes = length if length >= 0 else -length * 2
    if folder_bytes < 0 or folder_bytes > 1024 * 1024:
        raise ValueError('Invalid Unreal package folder field')
    return 16 + folder_bytes + 12 * 4


def read_guid(path: Path) -> bytes:
    with path.open('rb') as handle:
        head = handle.read(4096)
    offset = _guid_offset(head)
    if offset + 16 > len(head):
        with path.open('rb') as handle:
            head = handle.read(offset + 16)
    return bytes(head[offset:offset + 16])


def _is_candidate_map(name: str) -> bool:
    low = name.lower()
    if not low.endswith('_p.upk'):
        return False
    if any(low.startswith(prefix) for prefix in EXCLUDED_PREFIXES):
        return False
    if any(part in low for part in EXCLUDED_SUBSTRINGS):
        return False
    return True


def _clear_compression_flags(prefix_bytes: bytes, summary) -> bytes:
    buf = bytearray(prefix_bytes)
    struct.pack_into('<I', buf, summary.compression_flags_offset, 0)
    return bytes(buf)


def _parse_header_only(upk_path: Path, provider):
    """Decrypt ONLY the ~400KB package header (skipping 20-70MB chunk decompression)."""
    summary, meta, enc_hdr, key = editor.find_valid_key(upk_path, provider)
    plain_hdr = editor.DecryptionProvider.decrypt_ecb(key, enc_hdr)
    with upk_path.open('rb') as handle:
        prefix = handle.read(summary.name_offset)
    hdr_bytes = _clear_compression_flags(prefix, summary) + plain_hdr[:summary.depends_offset - summary.name_offset]
    pkg = editor.parse_decrypted_package_bytes(str(upk_path), hdr_bytes)
    return summary, meta, enc_hdr, key, plain_hdr, prefix, pkg


def _arena_forced_packages(pkg) -> dict[str, tuple[str, object]]:
    """Return top-level forced-export Package exports with non-empty net_objects (keyed lowercase)."""
    result: dict[str, tuple[str, object]] = {}
    for exp in pkg.exports:
        if exp.outer_index == 0 and pkg.export_class_name(exp) == 'Package' and exp.net_objects:
            name = pkg.resolve_name(exp.object_name)
            result[name.lower()] = (name, exp)
    return result


def _arena_replicated_actors(pkg) -> dict[tuple[str, str], tuple[int, str]]:
    """Find standard replicated PersistentLevel actors & subobjects keyed by (kind, archetype_or_class)."""
    result: dict[tuple[str, str], tuple[int, str]] = {}
    for export in pkg.exports:
        path = pkg.resolve_object_path(export.table_index + 1)
        if not path.startswith('TheWorld.PersistentLevel.'):
            continue
        cls = pkg.export_class_name(export)
        name = path.rsplit('.', 1)[-1]
        if cls == 'VehiclePickup_Boost_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('boost', arch)] = (export.table_index, name)
        elif cls == 'GoalVolume_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('goal', arch)] = (export.table_index, name)
        elif cls == 'Goal_TA':
            # Replicated ScoredGoal object referenced by server for goal explosions & animations!
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('goal_obj', arch)] = (export.table_index, name)
        elif cls == 'GoalCrossbarVolume_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('crossbar', arch)] = (export.table_index, name)
        elif cls == 'GoalCrossbarVolumeManager_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('crossbar_mgr', arch)] = (export.table_index, name)
        elif cls == 'Pylon_Soccar_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('pylon', arch)] = (export.table_index, name)
        elif cls == 'PlayerStart_TA':
            arch = pkg.resolve_object_path(export.archetype_index)
            if arch:
                result[('spawn', arch)] = (export.table_index, name)
        elif cls == 'MapInfo_TA':
            result[('mapinfo', 'MapInfo_TA')] = (export.table_index, name)
        elif cls == 'WorldInfo':
            result[('worldinfo', 'WorldInfo')] = (export.table_index, name)
    return result


def _find_chunk_loc(chunks, abs_offset: int) -> tuple[int, int] | None:
    for ci, ch in enumerate(chunks):
        if ch.uncompressed_offset <= abs_offset < ch.uncompressed_offset + ch.uncompressed_size:
            return ci, abs_offset - ch.uncompressed_offset
    return None


def _netindex_offset_in_export(export, cls_name: str = '') -> int | None:
    """Fast NetIndex byte offset for known replicated map exports
    (RF_HasStack -> 22, Goal_TA component -> 4, plain UObject -> 0)."""
    if export.serial_size < 4:
        return None
    if export.object_flags & RF_HAS_STACK:
        return 22 if export.serial_size >= 26 else None
    if cls_name == 'Goal_TA':
        return 4 if export.serial_size >= 8 else None
    return 0


def _detect_verified_netindex_offset(pkg, exp, raw: bytes, max_ni: int) -> tuple[int, int] | None:
    """Detect exact NetIndex byte offset (22 for RF_HasStack, 4/12 for UComponents, 0 for UObject)
    and verify a valid UE3 property stream ending in None starts immediately after NetIndex."""
    if len(raw) < 12 or pkg.export_class_name(exp) == 'Package':
        return None
    if exp.object_flags & RF_HAS_STACK:
        candidates = (22,)
    else:
        candidates_list: list[int] = []
        toc = struct.unpack_from('<i', raw, 0)[0]
        if toc == 0 and len(raw) >= 16:
            candidates_list.append(4)
        elif toc != 0 and len(raw) >= 24:
            tname_idx = struct.unpack_from('<i', raw, 4)[0]
            if 0 <= tname_idx < len(pkg.names):
                candidates_list.append(12)
        candidates_list.append(0)
        candidates = tuple(candidates_list)
    for off in candidates:
        if off + 12 > len(raw):
            continue
        ni = struct.unpack_from('<i', raw, off)[0]
        if not (ni == -1 or (0 <= ni < max_ni)):
            continue
        end_off, props, ended = editor._try_parse_property_stream(pkg, raw, off + 4)
        if ended and (props or end_off == off + 12):
            return off, ni
    return None


def _read_source_replicated_netindices(
    source_path: Path,
    source_summary,
    source_meta,
    source_plain_hdr: bytes,
    source_pkg,
    source_replicated: dict[tuple[str, str], tuple[int, str]],
) -> dict[tuple[str, str], int]:
    """Read NetIndex for the ~47 replicated actors by decompressing ONLY the 1-3 chunks containing them."""
    file_size = source_path.stat().st_size
    chunks, _ = editor.parse_rl_compressed_chunks(
        source_plain_hdr,
        source_meta.compressed_chunks_offset,
        package_size=file_size,
        expected_uncompressed_offset=source_summary.depends_offset,
        return_entry_size=True,
    )
    needed_chunks: dict[int, list[tuple[tuple[str, str], int]]] = {}
    for key, (eidx, _name) in source_replicated.items():
        exp = source_pkg.exports[eidx]
        ni_rel_in_obj = _netindex_offset_in_export(exp, source_pkg.export_class_name(exp))
        if ni_rel_in_obj is None:
            continue
        loc = _find_chunk_loc(chunks, exp.serial_offset + ni_rel_in_obj)
        if loc is not None:
            ci, rel = loc
            needed_chunks.setdefault(ci, []).append((key, rel))

    net_indices: dict[tuple[str, str], int] = {}
    with source_path.open('rb') as handle:
        for ci, items in needed_chunks.items():
            ch = chunks[ci]
            handle.seek(ch.compressed_offset)
            raw_compressed = handle.read(ch.compressed_size)
            decompressed = editor.decompress_chunk_payload(raw_compressed, ch.uncompressed_size)
            for key, rel in items:
                if rel + 4 <= len(decompressed):
                    net_indices[key] = struct.unpack_from('<i', decompressed, rel)[0]
    return net_indices


def _analyze_donor(donor_path: Path, donor_sha: str, keys_path: Path, provider, state: Path, work: Path):
    """Extract donor header, chunks, replicated actors, verified NetIndex map (including UComponents),
    and AkCue RequiredBank offsets. Caches per donor SHA-256 so relaunches skip donor decompression."""
    summary, meta, enc_hdr, key, plain_hdr, prefix, hdr_pkg = _parse_header_only(donor_path, provider)
    donor_bytes = donor_path.read_bytes()
    chunks, entry_size = editor.parse_rl_compressed_chunks(
        plain_hdr,
        meta.compressed_chunks_offset,
        package_size=len(donor_bytes),
        expected_uncompressed_offset=summary.depends_offset,
        return_entry_size=True,
    )
    donor_actors = _arena_boost_actors(hdr_pkg)
    if len(donor_actors) != 34:
        raise ValueError(f'The selected arena does not use the standard 34-pad Soccar layout: {donor_path.name}')
    donor_banks = _arena_audio_banks(hdr_pkg)
    donor_replicated = _arena_replicated_actors(hdr_pkg)
    donor_gen_net_cnt = summary.generations[-1][2] if summary.generations else 0

    meta_dir = state / 'donor-meta' / f'{donor_sha[:16]}_{CACHE_VERSION}'
    meta_file = meta_dir / 'donor-analysis.json'
    bank_to_patches: dict[int, list[tuple[int, int]]] = {}
    replicated_locs: dict[tuple[str, str], tuple[int, int, int]] = {}
    non_replicated_net_objs: list[tuple[int, int, int]] = []
    dirty_uncompressed: dict[int, bytes] = {}

    loaded_cache = False
    if meta_file.is_file():
        try:
            saved = json.loads(meta_file.read_text(encoding='utf-8'))
            if saved.get('donorSha') == donor_sha and saved.get('chunkCount') == len(chunks):
                for bank_idx_str, entries in saved.get('bankPatches', {}).items():
                    bank_to_patches[int(bank_idx_str)] = [(int(ci), int(rel)) for ci, rel in entries]
                for entry in saved.get('replicatedLocs', []):
                    replicated_locs[(entry[0], entry[1])] = (int(entry[2]), int(entry[3]), int(entry[4]))
                for entry in saved.get('nonRepNetObjs', []):
                    non_replicated_net_objs.append((int(entry[0]), int(entry[1]), int(entry[2])))
                needed_cis = {int(ci) for ci in saved.get('savedChunks', [])}
                ok_chunks = True
                for ci in needed_cis:
                    cpath = meta_dir / f'chunk-{ci}.bin'
                    if not cpath.is_file():
                        ok_chunks = False
                        break
                    dirty_uncompressed[ci] = cpath.read_bytes()
                if ok_chunks:
                    loaded_cache = True
        except (OSError, ValueError, KeyError, TypeError):
            bank_to_patches.clear()
            replicated_locs.clear()
            non_replicated_net_objs.clear()
            dirty_uncompressed.clear()

    if not loaded_cache:
        keys_dir = keys_path.parent if keys_path.is_file() else keys_path
        _, full_pkg, _, _, enc_flag = editor.resolve_input_package(donor_path, work / 'donor', keys_dir)
        if not enc_flag:
            raise ValueError(f'The selected arena is not a supported encrypted package: {donor_path.name}')

        # 1. Scan AkCue RequiredBank references -> chunk offsets.
        req_idx = next((n.index for n in full_pkg.names if n.name == 'RequiredBank'), None)
        if req_idx is not None and donor_banks:
            req_needle = struct.pack('<i', req_idx)
            valid_bank_refs = {idx + 1: idx for idx in donor_banks.values()}
            for exp in full_pkg.exports:
                raw = full_pkg.object_data(exp)
                if req_needle not in raw:
                    continue
                for prop in editor.parse_serialized_properties(full_pkg, exp, None):
                    if prop.name != 'RequiredBank' or prop.tag_type != 'ObjectProperty':
                        continue
                    ref_val = struct.unpack_from('<i', raw, prop.value_offset)[0]
                    if ref_val in valid_bank_refs:
                        loc = _find_chunk_loc(chunks, exp.serial_offset + prop.value_offset)
                        if loc is not None:
                            bank_to_patches.setdefault(valid_bank_refs[ref_val], []).append(loc)
                    break

        # 2. Record chunk offsets of all donor replicated actors & ALL verified non-replicated NetIndex objects
        #    (including UComponent subclasses at offset 4/12 so zero invalid/duplicate NetIndex can occur!).
        rep_eidxs: set[int] = set()
        for rkey, (eidx, _name) in donor_replicated.items():
            exp = full_pkg.exports[eidx]
            ni_off = _netindex_offset_in_export(exp, full_pkg.export_class_name(exp))
            if ni_off is None:
                continue
            loc = _find_chunk_loc(chunks, exp.serial_offset + ni_off)
            if loc is not None:
                replicated_locs[rkey] = (eidx, loc[0], loc[1])
                rep_eidxs.add(eidx)

        def _is_map_owned_export(pkg, exp) -> bool:
            """Return True for exports owned by the map package itself (TheWorld, TheWorld.*,
            top-level LightMapTexture2D, etc.) and False for exports inside forced-export
            sub-packages (Archetypes.*, Pickup_Boost.*, StatEvents.*, etc.)."""
            if pkg.export_class_name(exp) == 'Package':
                return False
            cur = exp
            seen = set()
            while cur.outer_index > 0:
                if cur.outer_index in seen:
                    return False
                seen.add(cur.outer_index)
                cur = pkg.exports[cur.outer_index - 1]
            if cur.outer_index == 0 and pkg.export_class_name(cur) == 'Package':
                return False
            return True

        actor_nonrep: list[tuple[int, int, int]] = []
        other_nonrep: list[tuple[int, int, int]] = []
        for eidx, exp in enumerate(full_pkg.exports):
            if eidx in rep_eidxs:
                continue
            if not _is_map_owned_export(full_pkg, exp):
                continue
            raw = full_pkg.object_data(exp)
            detected = _detect_verified_netindex_offset(full_pkg, exp, raw, donor_gen_net_cnt)
            if detected is None:
                continue
            ni_off, ni = detected
            if 0 <= ni < donor_gen_net_cnt:
                loc = _find_chunk_loc(chunks, exp.serial_offset + ni_off)
                if loc is not None:
                    entry = (loc[0], loc[1], ni)
                    if exp.object_flags & RF_HAS_STACK:
                        actor_nonrep.append(entry)
                    else:
                        other_nonrep.append(entry)
        non_replicated_net_objs.extend(actor_nonrep)
        non_replicated_net_objs.extend(other_nonrep)

        meta_dir.mkdir(parents=True, exist_ok=True)
        needed_cis = (
            {ci for entries in bank_to_patches.values() for ci, _ in entries}
            | {ci for _, ci, _ in replicated_locs.values()}
            | {ci for ci, _, _ in non_replicated_net_objs}
        )
        for ci in sorted(needed_cis):
            ch = chunks[ci]
            raw_chunk = bytes(full_pkg.file_bytes[ch.uncompressed_offset:ch.uncompressed_offset + ch.uncompressed_size])
            dirty_uncompressed[ci] = raw_chunk
            avatar.atomic(meta_dir / f'chunk-{ci}.bin', raw_chunk)
        avatar.atomic(meta_file, json.dumps({
            'donorSha': donor_sha,
            'chunkCount': len(chunks),
            'bankPatches': {str(k): v for k, v in bank_to_patches.items()},
            'replicatedLocs': [[k[0], k[1], v[0], v[1], v[2]] for k, v in replicated_locs.items()],
            'nonRepNetObjs': non_replicated_net_objs,
            'savedChunks': sorted(needed_cis),
        }).encode('utf-8'))

    netindex_to_nonrep: dict[int, list[tuple[int, int]]] = {}
    for ci, rel, ni in non_replicated_net_objs:
        netindex_to_nonrep.setdefault(ni, []).append((ci, rel))

    # Pre-extract donor Package helpers for fast forced-export Package syncing.
    donor_top_packages: dict[str, int] = {}
    donor_pkg_class_index: int | None = None
    donor_self_serial_offset: int | None = None
    donor_empty_slots: list[int] = []
    for eidx, exp in enumerate(hdr_pkg.exports):
        if exp.outer_index == 0 and hdr_pkg.export_class_name(exp) == 'Package':
            pname = hdr_pkg.resolve_name(exp.object_name)
            donor_top_packages[pname.lower()] = eidx
            if donor_pkg_class_index is None:
                donor_pkg_class_index = exp.class_index
            if exp.serial_size == 12 and donor_self_serial_offset is None:
                donor_self_serial_offset = exp.serial_offset
        elif (exp.serial_size == 0 and exp.class_index == 0 and exp.outer_index == 0
              and exp.super_index == 0 and exp.archetype_index == 0
              and hdr_pkg.resolve_name(exp.object_name) == 'None'):
            donor_empty_slots.append(eidx)

    donor_self_eidx = donor_top_packages.get(donor_path.stem.lower())
    if donor_self_eidx is not None and hdr_pkg.exports[donor_self_eidx].serial_size == 12:
        donor_self_serial_offset = hdr_pkg.exports[donor_self_eidx].serial_offset

    # Original import table bytes (never modified).
    import_bytes = hdr_pkg.file_bytes[summary.import_offset:summary.export_offset]
    summary_offsets = editor._find_summary_offsets(prefix)
    meta_offsets = editor._find_file_compression_metadata_offsets(io.BytesIO(prefix))
    gap_bytes = donor_bytes[summary.name_offset + len(enc_hdr):chunks[0].compressed_offset]

    return {
        'donor_stem': donor_path.stem,
        'summary': summary,
        'meta': meta,
        'summary_offsets': summary_offsets,
        'meta_offsets': meta_offsets,
        'enc_hdr': enc_hdr,
        'key': key,
        'plain_hdr': plain_hdr,
        'prefix': prefix,
        'hdr_pkg': hdr_pkg,
        'import_bytes': import_bytes,
        'donor_top_packages': donor_top_packages,
        'donor_self_eidx': donor_self_eidx,
        'donor_pkg_class_index': donor_pkg_class_index,
        'donor_self_serial_offset': donor_self_serial_offset,
        'donor_empty_slots': donor_empty_slots,
        'chunks': chunks,
        'entry_size': entry_size,
        'actors': donor_actors,
        'banks': donor_banks,
        'replicated': donor_replicated,
        'replicated_locs': replicated_locs,
        'non_replicated_net_objs': non_replicated_net_objs,
        'netindex_to_nonrep': netindex_to_nonrep,
        'bank_to_patches': bank_to_patches,
        'dirty_uncompressed': dirty_uncompressed,
        'gap_bytes': gap_bytes,
        'raw_chunks': [donor_bytes[ch.compressed_offset:ch.compressed_offset + ch.compressed_size] for ch in chunks],
    }


def _write_fast_source_key_alias(
    donor_info: dict,
    source_path: Path,
    source_guid: bytes,
    source_key: bytes,
    source_net_object_count: int,
    source_actors: dict,
    source_banks: dict,
    source_rep_netindices: dict[tuple[str, str], int],
    source_forced_packages: dict[str, tuple[str, object]],
    compressed_memo: dict,
    provider,
    memo_lock: threading.Lock | None = None,
) -> tuple[Path, str]:
    """Assemble a verified, source-key + forced-package + NetIndex synced alias without recompressing untouched chunks."""
    ds = donor_info['summary']
    dmeta = donor_info['meta']
    hdr_pkg = donor_info['hdr_pkg']
    da = donor_info['actors']
    db = donor_info['banks']
    dchunks = donor_info['chunks']
    des = donor_info['entry_size']
    gap_bytes = donor_info['gap_bytes']
    raw_chunks = donor_info['raw_chunks']

    # 1. Clone donor NameTable and ExportTable in memory for this target map.
    new_names = list(hdr_pkg.names)
    name_to_idx = {e.name: e.index for e in new_names}
    new_exports = [replace(e, net_objects=list(e.net_objects)) for e in hdr_pkg.exports]

    def ensure_name(text: str) -> int:
        idx = name_to_idx.get(text)
        if idx is None:
            idx = len(new_names)
            new_names.append(editor.NameEntry(idx, text, 0x0007001000000000))
            name_to_idx[text] = idx
        return idx

    # 1a. Patch all 34 boost-pad FNames on donor's boost exports.
    for archetype in sorted(source_actors):
        wanted = source_actors[archetype][1]
        eidx = da[archetype][0]
        if hdr_pkg.resolve_name(new_exports[eidx].object_name) == wanted:
            continue
        base, inst = editor._split_name_instance(wanted)
        bidx = ensure_name(base)
        in_mem_inst = -1 if (ds.file_version >= editor.NUMBER_ADDED_TO_NAME and inst == 0) else inst
        new_exports[eidx].object_name = editor.FNameRef(bidx, in_mem_inst)

    # 1b. Sync ALL forced-export Package entries with non-empty net_objects from the target server map
    #     (e.g. MX_NeoTokyo_Stingers, VO_NeoTokyo, PongBall, SFX_BG_Crowd, StatEvents, map self-package)
    #     so UE3 never disconnects with "Required package '<X>' not found"!
    donor_top_packages = donor_info['donor_top_packages']
    donor_self_eidx = donor_info['donor_self_eidx']
    donor_pkg_cls = donor_info['donor_pkg_class_index']
    donor_self_ser_off = donor_info['donor_self_serial_offset']
    empty_pool = list(donor_info['donor_empty_slots'])
    source_stem_low = source_path.stem.lower()

    for low_name, (src_pkg_name, src_exp) in sorted(source_forced_packages.items()):
        p_name_idx = ensure_name(src_pkg_name)
        p_fname = editor.FNameRef(p_name_idx, -1 if ds.file_version >= editor.NUMBER_ADDED_TO_NAME else 0)
        if low_name == source_stem_low and donor_self_eidx is not None:
            t_exp = new_exports[donor_self_eidx]
            t_exp.object_name = p_fname
            t_exp.export_flags = src_exp.export_flags
            t_exp.net_objects = list(src_exp.net_objects)
            t_exp.package_guid = src_exp.package_guid
            t_exp.package_flags = src_exp.package_flags
        elif low_name in donor_top_packages:
            t_exp = new_exports[donor_top_packages[low_name]]
            t_exp.object_name = p_fname
            t_exp.export_flags = src_exp.export_flags
            t_exp.net_objects = list(src_exp.net_objects)
            t_exp.package_guid = src_exp.package_guid
            t_exp.package_flags = src_exp.package_flags
        else:
            if not empty_pool or donor_pkg_cls is None or donor_self_ser_off is None:
                raise ValueError(f'No free placeholder slot for forced-export package {src_pkg_name}')
            slot_eidx = empty_pool.pop(0)
            new_exports[slot_eidx] = editor.ExportEntry(
                table_index=slot_eidx,
                class_index=donor_pkg_cls,
                super_index=0,
                outer_index=0,
                object_name=p_fname,
                archetype_index=0,
                object_flags=src_exp.object_flags,
                serial_size=12,
                serial_offset=donor_self_ser_off,
                export_flags=src_exp.export_flags,
                net_objects=list(src_exp.net_objects),
                package_guid=src_exp.package_guid,
                package_flags=src_exp.package_flags,
            )

    # 1c. Serialize NameTable + ImportTable + ExportTable and compute exact header delta.
    new_name_bytes = b''.join(editor.serialize_name_entry(n) for n in new_names)
    import_bytes = donor_info['import_bytes']
    new_export_bytes = b''.join(editor.serialize_export_entry(e, ds) for e in new_exports)
    orig_tables_len = ds.depends_offset - ds.name_offset
    new_tables_len = len(new_name_bytes) + len(import_bytes) + len(new_export_bytes)
    table_delta = new_tables_len - orig_tables_len
    if table_delta != 0:
        for e in new_exports:
            if e.serial_size > 0:
                e.serial_offset += table_delta
        new_export_bytes = b''.join(editor.serialize_export_entry(e, ds) for e in new_exports)

    new_name_count = len(new_names)
    new_import_offset = ds.name_offset + len(new_name_bytes)
    new_export_offset = new_import_offset + len(import_bytes)
    new_depends_offset = new_export_offset + len(new_export_bytes)
    new_ie_guids_offset = (ds.import_export_guids_offset + table_delta) if ds.import_export_guids_offset else 0
    new_thumb_offset = (ds.thumbnail_table_offset + table_delta) if ds.thumbnail_table_offset else 0

    # 2. Collect chunk-level 4-byte int32 patches:
    #    (a) Disabled donor-only AkBank RequiredBank references -> 0
    #    (b) All synced replicated map actors (34 boost pads, 2 goals, pylon, 9 spawns, WorldInfo)
    #        -> exact source NetIndex so online pickup/respawn/goal replication binds 1:1!
    #    (c) ALL colliding or overflowing (>= source_net_object_count) non-replicated donor objects
    #        (including every UComponent at offset 4/12) -> -1!
    chunk_patches: dict[int, dict[int, int]] = {}

    disabled = sorted(set(db) - set(source_banks))
    for bname in disabled:
        for ci, rel in donor_info['bank_to_patches'].get(db[bname], ()):
            chunk_patches.setdefault(ci, {})[rel] = 0

    claimed_netindices: set[int] = set()
    for rkey, (_eidx, ci, rel) in donor_info['replicated_locs'].items():
        if rkey in source_rep_netindices:
            target_ni = source_rep_netindices[rkey]
            chunk_patches.setdefault(ci, {})[rel] = target_ni
            if target_ni >= 0:
                claimed_netindices.add(target_ni)
        else:
            chunk_patches.setdefault(ci, {})[rel] = -1

    # Reassign colliding or overflowing non-replicated donor objects (such as
    # InMapScoreboard_TA_0) to unique unused NetIndices within
    # [0, source_net_object_count) rather than -1, so UE3's replay serializer
    # never crashes with "Could not serialize object ... for replay"!
    donor_gen_net_cnt = ds.generations[-1][2] if ds.generations else 0
    kept_nis: set[int] = set(claimed_netindices)
    needs_reassign: list[tuple[int, int]] = []
    for ci, rel, ni in donor_info['non_replicated_net_objs']:
        if ni in kept_nis or (source_net_object_count > 0 and ni >= source_net_object_count):
            needs_reassign.append((ci, rel))
        else:
            kept_nis.add(ni)
    if needs_reassign:
        free_nis = [x for x in range(source_net_object_count) if x not in kept_nis] if source_net_object_count > 0 else []
        free_idx = 0
        for ci, rel in needs_reassign:
            if free_idx < len(free_nis):
                chunk_patches.setdefault(ci, {})[rel] = free_nis[free_idx]
                free_idx += 1
            else:
                chunk_patches.setdefault(ci, {})[rel] = -1

    # 3. Compute new encrypted header length & chunk offsets, recompressing ONLY dirty chunks!
    #    Satisfy ALL 3 stock Psyonix invariants simultaneously (verified across 116/116 stock maps):
    #      (1) total_header_size == chunks[0].compressed_offset
    #      (2) total_header_size - garbage_size - name_offset == compressed_chunks_offset + chunk_table_size
    #      (3) last_block_size == len(gap_bytes) % 16 (unchanged because gap_bytes is preserved verbatim!)
    new_chunk_table_offset = new_depends_offset - ds.name_offset
    chunk_table_size = len(editor.serialize_rl_chunk_table(dchunks, des))
    required_plain_len = new_chunk_table_offset + chunk_table_size
    encrypted_plain_len = (required_plain_len + 15) & ~15
    aes_pad = encrypted_plain_len - required_plain_len
    new_garbage_size = len(gap_bytes) + aes_pad
    new_total_header_size = ds.name_offset + required_plain_len + new_garbage_size

    new_chunks = []
    chunk_payloads = []
    cur_off = new_total_header_size
    for ci, ch in enumerate(dchunks):
        patches = chunk_patches.get(ci)
        if patches:
            patch_key = tuple(sorted(patches.items()))
            memo_key = (ci, patch_key)
            if memo_lock is not None:
                with memo_lock:
                    payload = compressed_memo.get(memo_key)
            else:
                payload = compressed_memo.get(memo_key)
            if payload is None:
                cbytes = bytearray(donor_info['dirty_uncompressed'][ci])
                for rel, val in patch_key:
                    struct.pack_into('<i', cbytes, rel, val)
                payload = editor.compress_chunk_payload(bytes(cbytes))
                if memo_lock is not None:
                    with memo_lock:
                        compressed_memo[memo_key] = payload
                else:
                    compressed_memo[memo_key] = payload
        else:
            payload = raw_chunks[ci]
        chunk_payloads.append(payload)
        new_chunks.append(editor.FCompressedChunk(
            ch.uncompressed_offset + table_delta,
            ch.uncompressed_size,
            cur_off,
            len(payload),
        ))
        cur_off += len(payload)

    # 4. Assemble and encrypt the patched header with the TARGET SERVER MAP'S EXACT AES KEY (source_key).
    new_plain_hdr = bytearray(encrypted_plain_len)
    tables_blob = new_name_bytes + import_bytes + new_export_bytes
    new_plain_hdr[:len(tables_blob)] = tables_blob
    ctable = editor.serialize_rl_chunk_table(new_chunks, des)
    new_plain_hdr[new_chunk_table_offset:new_chunk_table_offset + len(ctable)] = ctable
    new_enc_hdr = editor.DecryptionProvider.encrypt_ecb(source_key, bytes(new_plain_hdr))

    # 5. Update unencrypted prefix (summary offsets, garbage_size, compressed_chunks_offset, source GUID,
    #    Generations[*].name_count & net_object_count = source_net_object_count), keeping stock last_block_size!
    prefix = bytearray(donor_info['prefix'])
    so = donor_info['summary_offsets']
    mo = donor_info['meta_offsets']
    editor.patch_i32_le(prefix, so['total_header_size_offset'], new_total_header_size)
    editor.patch_i32_le(prefix, so['name_count_offset'], new_name_count)
    editor.patch_i32_le(prefix, so['export_count_offset'], len(new_exports))
    editor.patch_i32_le(prefix, so['export_offset_offset'], new_export_offset)
    editor.patch_i32_le(prefix, so['import_offset_offset'], new_import_offset)
    editor.patch_i32_le(prefix, so['depends_offset_offset'], new_depends_offset)
    editor.patch_i32_le(prefix, so['import_export_guids_offset_offset'], new_ie_guids_offset)
    if 'thumbnail_table_offset_offset' in so:
        editor.patch_i32_le(prefix, so['thumbnail_table_offset_offset'], new_thumb_offset)
    editor._patch_generation_counts(prefix, so, len(new_exports), new_name_count)
    editor.patch_i32_le(prefix, mo['garbage_size_offset'], new_garbage_size)
    editor.patch_i32_le(prefix, mo['compressed_chunks_offset_offset'], new_chunk_table_offset)

    pg = _guid_offset(prefix)
    prefix[pg:pg + 16] = source_guid
    if ds.generations and source_net_object_count > 0:
        gen_count_off = pg + 16
        gen_start = gen_count_off + 4
        if (struct.unpack_from('<i', prefix, gen_count_off)[0] != len(ds.generations)
                or gen_start + len(ds.generations) * 12 + 8 != ds.compression_flags_offset):
            raise ValueError(f'Unexpected Generations layout in {source_path.name}')
        for g in range(len(ds.generations)):
            struct.pack_into('<i', prefix, gen_start + g * 12 + 8, source_net_object_count)

    # 6. Stream directly to a staged file beside source_path while computing SHA-256 in one pass.
    stage_path = source_path.with_name(source_path.name + '.rs-map-' + uuid.uuid4().hex)
    digest = hashlib.sha256()
    try:
        with stage_path.open('wb') as handle:
            for block in (bytes(prefix), new_enc_hdr, gap_bytes):
                handle.write(block)
                digest.update(block)
            for payload in chunk_payloads:
                handle.write(payload)
                digest.update(payload)
            handle.flush()

        # 7. Fast header verification: target AES key, last_block_size, stock header invariants,
        #    GUID, NetObjectCount, 34 boost FNames, and all forced-export sub-packages!
        vs, vmeta, venc, vkey, vplain, _, vpkg = _parse_header_only(stage_path, provider)
        if vkey != source_key:
            raise ValueError(f'Alias key verification failed for {source_path.name}')
        if vmeta.last_block_size != dmeta.last_block_size:
            raise ValueError(f'Alias header metadata changed for {source_path.name}')
        vchunks, ves = editor.parse_rl_compressed_chunks(
            vplain, vmeta.compressed_chunks_offset,
            package_size=stage_path.stat().st_size,
            expected_uncompressed_offset=vs.depends_offset,
            return_entry_size=True,
        )
        vct_len = 4 + len(vchunks) * ves
        vraw_enc = vs.total_header_size - vmeta.garbage_size - vs.name_offset
        vgap = vchunks[0].compressed_offset - (vs.name_offset + len(venc))
        if vs.total_header_size != vchunks[0].compressed_offset:
            raise ValueError(f'Alias total_header_size != c0_comp for {source_path.name}')
        if vraw_enc != vmeta.compressed_chunks_offset + vct_len:
            raise ValueError(f'Alias raw_enc != cco+ct_len for {source_path.name}')
        if vmeta.last_block_size != (vgap % 16):
            raise ValueError(f'Alias last_block_size != gap%16 for {source_path.name}')
        if read_guid(stage_path) != source_guid:
            raise ValueError(f'Alias GUID verification failed for {source_path.name}')
        if vs.generations and source_net_object_count > 0 and vs.generations[-1][2] != source_net_object_count:
            raise ValueError(f'Alias NetObjectCount verification failed for {source_path.name}')
        expected_paths = {k: v[1] for k, v in source_actors.items()}
        actual_paths = {k: v[1] for k, v in _arena_boost_actors(vpkg).items()}
        if actual_paths != expected_paths:
            raise ValueError(f'Alias boost-pad verification failed for {source_path.name}')
        vforced = _arena_forced_packages(vpkg)
        for low_name, (_src_name, src_exp) in source_forced_packages.items():
            if low_name not in vforced:
                raise ValueError(f'Alias missing forced-export package {low_name} for {source_path.name}')
            _, vexp = vforced[low_name]
            if vexp.package_guid != src_exp.package_guid or list(vexp.net_objects) != list(src_exp.net_objects):
                raise ValueError(f'Alias forced-export package mismatch ({low_name}) for {source_path.name}')

        return stage_path, digest.hexdigest()
    except Exception:
        stage_path.unlink(missing_ok=True)
        raise


_STOCK_ARENAS_CACHE: dict[str, set[str]] | None = None


def verified_stock_arenas(name: str) -> set[str]:
    global _STOCK_ARENAS_CACHE
    if _STOCK_ARENAS_CACHE is None:
        loaded: dict[str, set[str]] = {}
        try:
            path = Path(__file__).with_name('MatchMapStockArenas.json')
            raw = json.loads(path.read_text(encoding='utf-8-sig'))
            if isinstance(raw, dict):
                for pkg, hashes in raw.items():
                    if isinstance(hashes, list):
                        loaded[pkg.lower()] = {str(h).lower() for h in hashes if isinstance(h, str)}
        except (OSError, ValueError):
            pass
        _STOCK_ARENAS_CACHE = loaded
    return _STOCK_ARENAS_CACHE.get(name.lower(), set())


def restore(state: Path, token: str | None = None, game: Path | None = None) -> list[str]:
    avatar.closed()
    journal = state / 'session.json'
    if not journal.exists():
        return []
    records = json.loads(journal.read_text(encoding='utf-8'))
    if token is not None and records.get('token') != token:
        return []
    cooked = Path(records['cooked']).resolve()
    if cooked.name.lower() != 'cookedpcconsole' or cooked.parent.name.lower() != 'tagame':
        raise ValueError('Invalid match-map recovery location')
    if game is not None and cooked != (game / 'TAGame' / 'CookedPCConsole').resolve():
        raise ValueError('Match-map recovery target does not match game folder')

    retired: list[str] = []
    backups = state / 'backups'
    for name, record in sorted(records.get('files', {}).items()):
        live = cooked / name
        if not live.is_file():
            raise avatar.RecoveryError(
                'A match map package is missing during recovery: ' + name,
                'recovery_check', name, 'missing', session='NativeMatchMap')
        current = avatar.digest(live)
        if current == record['original']:
            continue
        if current != record['applied']:
            # A Rocket League update or launcher verification replaced this arena
            # with a verified stock package. Leave the clean stock file untouched
            # (and keep the old backup) instead of blocking launch with RS-E01.
            if current in verified_stock_arenas(name):
                continue
            raise avatar.RecoveryError(
                'A match map changed outside RocketSwap while active: ' + name,
                'recovery_check', name, current, session='NativeMatchMap',
                expected_sha256=record['applied'])
        backup = backups / (record['original'] + '.upk')
        if not backup.is_file():
            raise avatar.RecoveryError(
                'Match map recovery backup is missing: ' + name,
                'recovery_backup_check', name, current, session='NativeMatchMap', backup='missing')
        actual_backup = avatar.digest(backup)
        if actual_backup != record['original']:
            raise avatar.RecoveryError(
                'Match map recovery backup failed verification: ' + name,
                'recovery_backup_check', name, current, session='NativeMatchMap',
                backup_sha256=actual_backup)
        avatar.closed()
        if avatar.digest(live) != current:
            raise avatar.RecoveryError(
                'A map package changed during match-map recovery: ' + name,
                'recovery_write', name, avatar.digest(live), session='NativeMatchMap')
        avatar.atomic(live, backup.read_bytes())
        actual_live = avatar.digest(live)
        if actual_live != record['original']:
            raise avatar.RecoveryError(
                'Restored match map failed verification: ' + name,
                'recovery_verify', name, actual_live, session='NativeMatchMap')

    for name, applied in sorted(records.get('created', {}).items()):
        # Files Map Merge added (they are not game files): remove them when
        # they are still exactly what RocketSwap wrote.
        live = cooked / name
        if not live.is_file():
            continue
        current = avatar.digest(live)
        if current != applied:
            raise avatar.RecoveryError(
                'A Map Merge file changed outside RocketSwap while active: ' + name,
                'recovery_check', name, current, session='NativeMatchMap', expected_sha256=applied)
        avatar.closed()
        live.unlink()

    journal.unlink(missing_ok=True)
    return retired


def _merge_config(args) -> dict:
    """Map Merge settings (Profiles/map-merge.json next to the Match Map ones)."""
    if not args.config:
        return {}
    path = args.config.with_name('map-merge.json')
    try:
        config = json.loads(path.read_text(encoding='utf-8')) if path.is_file() else {}
    except (OSError, ValueError):
        return {}
    return config if isinstance(config, dict) and config.get('enabled', False) else {}


def _valid_arena_name(name: str) -> bool:
    return bool(name) and '/' not in name and '\\' not in name and '..' not in name and \
        name.lower().endswith('_p.upk')


def _prepare_merge(state: Path, cooked: Path, keys_file: Path, field_name: str, background_name: str):
    """Build (or reuse) the merged field donor and the background sublevel."""
    import map_merge
    found = {entry.name.lower(): entry for entry in cooked.iterdir() if entry.is_file()}
    field_path = found.get(field_name.lower())
    background_path = found.get(background_name.lower())
    if field_path is None or background_path is None:
        raise ValueError('The arenas chosen for Map Merge were not found: ' + field_name + ', ' + background_name)
    field_sha = avatar.digest(field_path)
    background_sha = avatar.digest(background_path)
    folder = state / 'merge-cache' / f'{field_sha[:16]}_{background_sha[:16]}_{map_merge.CACHE_VERSION}'
    donor = folder / field_path.name
    background = folder / (map_merge.BACKGROUND_PACKAGE + '.upk')
    if not (donor.is_file() and background.is_file()):
        shutil.rmtree(state / 'merge-cache', ignore_errors=True)
        state.mkdir(parents=True, exist_ok=True)
        work = Path(tempfile.mkdtemp(prefix='map-merge-build-', dir=state))
        try:
            map_merge.build(field_path, background_path, keys_file, work,
                            work / 'out' / donor.name, work / 'out' / background.name)
            folder.parent.mkdir(parents=True, exist_ok=True)
            os.replace(work / 'out', folder)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    return donor, background


def prepare(args) -> str:
    began = time.monotonic()
    avatar.closed()
    state: Path = args.state
    if (state / 'session.json').exists():
        avatar.restore_coordinated(state, game=args.game)
    config = json.loads(args.config.read_text(encoding='utf-8')) if args.config and args.config.exists() else {}
    merge = _merge_config(args)
    if merge:
        # Map Merge replaces the Match Map donor with a merged field package.
        field_name = str(merge.get('field', '')).strip()
        background_name = str(merge.get('background', '')).strip()
        if not (_valid_arena_name(field_name) and _valid_arena_name(background_name)):
            raise ValueError('Choose a valid field arena and background arena for Map Merge.')
        donor_name = ''
    elif not config.get('enabled', False):
        return 'Match map override is disabled.'
    else:
        donor_name = str(config.get('donor', '')).strip()
        if not _valid_arena_name(donor_name):
            raise ValueError('Choose a valid standard Soccar arena for Match Map Override.')

    cooked = args.game / 'TAGame' / 'CookedPCConsole'
    if not cooked.is_dir():
        raise ValueError('Rocket League CookedPCConsole folder was not found.')

    legacy_cache = state / 'cache'
    if legacy_cache.is_dir():
        shutil.rmtree(legacy_cache, ignore_errors=True)

    donor_path = None
    candidates: list[Path] = []
    for entry in sorted(cooked.iterdir(), key=lambda p: p.name.lower()):
        if not entry.is_file() or entry.is_symlink():
            continue
        if donor_name and entry.name.lower() == donor_name.lower():
            donor_path = entry
            continue
        if _is_candidate_map(entry.name):
            candidates.append(entry)

    keys_file = args.keys if args.keys.is_file() else args.keys / 'keys.txt'
    merge_background = None
    if merge:
        donor_path, merge_background = _prepare_merge(state, cooked, keys_file, field_name, background_name)
    if donor_path is None:
        raise ValueError(f'The selected arena package was not found: {donor_name}')

    provider = editor.DecryptionProvider(str(keys_file))
    donor_sha = avatar.digest(donor_path)
    (state / 'backups').mkdir(parents=True, exist_ok=True)

    work = Path(tempfile.mkdtemp(prefix='match-map-prepare-', dir=state))
    staged_files: list[tuple[Path, Path, str, str]] = []
    alias_cache_dir = state / 'alias-cache' / f'{donor_sha[:16]}_{CACHE_VERSION}'
    alias_index_path = alias_cache_dir / 'index.json'
    cached_index: dict[str, dict] = {}
    if alias_index_path.is_file():
        try:
            loaded = json.loads(alias_index_path.read_text(encoding='utf-8'))
            if isinstance(loaded, dict) and loaded.get('donorSha') == donor_sha:
                cached_index = dict(loaded.get('maps', {}))
        except (OSError, ValueError, TypeError):
            cached_index = {}

    try:
        donor_info = None
        donor_archetypes: set = set()
        donor_lock = threading.Lock()
        memo_lock = threading.Lock()
        compressed_memo: dict = {}

        def _ensure_donor_info():
            nonlocal donor_info, donor_archetypes
            if donor_info is not None:
                return donor_info
            with donor_lock:
                if donor_info is None:
                    donor_info = _analyze_donor(donor_path, donor_sha, keys_file, provider, state, work)
                    donor_archetypes = set(donor_info['actors'])
                return donor_info

        def _process_candidate(target: Path):
            orig_sha = avatar.digest(target)
            entry = cached_index.get(target.name)
            if isinstance(entry, dict) and entry.get('origSha') == orig_sha:
                if entry.get('skipped'):
                    return ('skipped', target.name, entry)
                cached_file = alias_cache_dir / str(entry.get('file', ''))
                if cached_file.is_file():
                    try:
                        st = cached_file.stat()
                        if st.st_size == entry.get('size') and st.st_mtime_ns == entry.get('mtimeNs'):
                            backup = state / 'backups' / (orig_sha + '.upk')
                            if not backup.is_file():
                                avatar.atomic(backup, target.read_bytes())
                                if avatar.digest(backup) != orig_sha:
                                    raise ValueError('Match map backup failed verification: ' + target.name)
                            stage_path = target.with_name(target.name + '.rs-map-' + uuid.uuid4().hex)
                            try:
                                os.link(cached_file, stage_path)
                            except OSError:
                                shutil.copyfile(cached_file, stage_path)
                            return ('cached', (target, stage_path, orig_sha, str(entry['appliedSha'])), entry)
                    except OSError:
                        pass

            dinfo = _ensure_donor_info()
            try:
                ss, smeta, _senc, skey, splain, _sprefix, spkg = _parse_header_only(target, provider)
            except Exception:
                return ('skipped', target.name, {'origSha': orig_sha, 'skipped': True})
            source_actors = _arena_boost_actors(spkg)
            if len(source_actors) != 34 or set(source_actors) != donor_archetypes:
                return ('skipped', target.name, {'origSha': orig_sha, 'skipped': True})
            source_banks = _arena_audio_banks(spkg)
            source_guid = read_guid(target)
            source_net_count = ss.generations[-1][2] if ss.generations else 0
            source_rep = _arena_replicated_actors(spkg)
            source_rep_netindices = _read_source_replicated_netindices(
                target, ss, smeta, splain, spkg, source_rep)
            source_forced_pkgs = _arena_forced_packages(spkg)

            backup = state / 'backups' / (orig_sha + '.upk')
            if not backup.is_file():
                avatar.atomic(backup, target.read_bytes())
                if avatar.digest(backup) != orig_sha:
                    raise ValueError('Match map backup failed verification: ' + target.name)

            stage_path, applied_sha = _write_fast_source_key_alias(
                dinfo, target, source_guid, skey, source_net_count,
                source_actors, source_banks, source_rep_netindices,
                source_forced_pkgs, compressed_memo, provider, memo_lock=memo_lock)

            new_entry = {'origSha': orig_sha, 'appliedSha': applied_sha}
            try:
                alias_cache_dir.mkdir(parents=True, exist_ok=True)
                cache_name = f'{target.name}.{orig_sha[:16]}.upk'
                cached_file = alias_cache_dir / cache_name
                tmp_cache = alias_cache_dir / f'{cache_name}.{uuid.uuid4().hex}.tmp'
                try:
                    try:
                        os.link(stage_path, tmp_cache)
                    except OSError:
                        shutil.copyfile(stage_path, tmp_cache)
                    os.replace(tmp_cache, cached_file)
                    st = cached_file.stat()
                    new_entry.update(file=cache_name, size=st.st_size, mtimeNs=st.st_mtime_ns)
                finally:
                    tmp_cache.unlink(missing_ok=True)
            except OSError:
                pass
            return ('built', (target, stage_path, orig_sha, applied_sha), new_entry)

        skipped_count = 0
        cached_count = 0
        updated_index = dict(cached_index)
        index_dirty = False
        io_workers = min(8, os.cpu_count() or 4)
        with ThreadPoolExecutor(max_workers=io_workers) as pool:
            for kind, payload, meta_entry in pool.map(_process_candidate, candidates):
                if kind == 'skipped':
                    skipped_count += 1
                    if updated_index.get(payload) != meta_entry:
                        updated_index[payload] = meta_entry
                        index_dirty = True
                else:
                    staged_files.append(payload)
                    if kind == 'cached':
                        cached_count += 1
                    else:
                        updated_index[payload[0].name] = meta_entry
                        index_dirty = True

        if index_dirty:
            try:
                alias_cache_dir.mkdir(parents=True, exist_ok=True)
                avatar.atomic(alias_index_path, json.dumps({
                    'donorSha': donor_sha,
                    'maps': updated_index,
                }).encode('utf-8'))
            except OSError:
                pass

        if not staged_files:
            raise ValueError('No compatible standard Soccar arenas were found to override.')

        created: list[tuple[Path, Path, str]] = []
        if merge_background is not None:
            live = cooked / merge_background.name
            stage_path = cooked / (merge_background.name + '.rs-map-' + uuid.uuid4().hex)
            shutil.copyfile(merge_background, stage_path)
            created.append((live, stage_path, avatar.digest(stage_path)))

        records: dict = {
            'kind': 'matchMap',
            'cooked': str(cooked.resolve()),
            'donor': donor_path.name,
            'token': uuid.uuid4().hex,
            'files': {live.name: {'original': orig_sha, 'applied': applied_sha}
                      for live, _stage, orig_sha, applied_sha in staged_files},
            'created': {live.name: sha for live, _stage, sha in created},
        }
        if merge:
            records['merge'] = {'field': field_name, 'background': background_name}

        ready = state / ('ready-' + uuid.uuid4().hex)
        command = ([sys.executable] if getattr(sys, 'frozen', False) else
                   [sys.executable, str(Path(avatar.__file__).resolve())])
        command += ['--match-map', '--watch', '--state', str(state),
                    '--parent', str(args.parent), '--ready', str(ready),
                    '--token', records['token']]
        process = subprocess.Popen(
            command, creationflags=0x08000000,
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(200):
            if ready.exists():
                break
            if process.poll() is not None:
                raise ValueError('Match map recovery watcher could not start')
            time.sleep(0.05)
        else:
            process.terminate()
            raise ValueError('Match map recovery watcher did not become ready')
        records['watcher'] = process.pid
        avatar.atomic(state / 'session.json', json.dumps(records).encode('utf-8'))

        try:
            avatar.closed()
            for live, stage_path, _orig_sha, _applied_sha in staged_files:
                os.replace(stage_path, live)
            for live, stage_path, _sha in created:
                os.replace(stage_path, live)
        except Exception:
            for _live, stage_path, _orig_sha, _applied_sha in staged_files:
                stage_path.unlink(missing_ok=True)
            for _live, stage_path, _sha in created:
                stage_path.unlink(missing_ok=True)
            avatar.restore_coordinated(state, game=args.game)
            raise

        avatar.atomic(state / 'preparation-timing.json', json.dumps(dict(
            seconds=round(time.monotonic() - began, 3),
            donor=donor_path.name,
            totalMaps=len(staged_files),
            cachedMaps=cached_count,
            skippedMaps=skipped_count,
            recompressedChunks=len(compressed_memo),
        )).encode('utf-8'))
        if merge:
            return (f'Map Merge prepared ({len(staged_files)} arenas -> {field_name} field, '
                    f'{background_name} background).')
        return f'Match map override prepared ({len(staged_files)} arenas -> {donor_path.name}).'
    except Exception:
        for _live, stage_path, _orig_sha, _applied_sha in staged_files:
            stage_path.unlink(missing_ok=True)
        for _live, stage_path, _sha in locals().get('created', ()):
            stage_path.unlink(missing_ok=True)
        raise
    finally:
        shutil.rmtree(work, ignore_errors=True)
