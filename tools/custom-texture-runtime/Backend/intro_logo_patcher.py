#!/usr/bin/env python3
from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import sys
import tempfile
import time
import uuid
from datetime import datetime, timezone
from io import BytesIO
from pathlib import Path
from urllib.parse import urlsplit

from PIL import Image  # noqa


DEFAULT_DYNAMIC_LOGO_URL = ""
MANIFEST_FILE_NAME = "intro_logo_manifest.json"
MANIFEST_SCHEMA = "rocketswap.intro-logo.prepare/v1"
MANIFEST_SCHEMA_VERSION = 1
WEB_CACHE_CRC_SEED = 0x6EEFBED4
IO_RETRY_ATTEMPTS = 7
IO_RETRY_BASE_DELAY_SECONDS = 0.25
BATTLECARS_CONFIG_PATH_RE = re.compile(
    r"^/v2/Config/BattleCars/(?P<generation>[0-9]+)/(?P<environment>[^/]+)/"
    r"(?P<platform>[^/]+)/(?P<locale>[^/]+)/?$",
    re.IGNORECASE,
)
BATTLECARS_URL_RE = re.compile(
    r"https://config\.psynet\.gg(?P<path>/v2/Config/BattleCars/[^)\s]+)",
    re.IGNORECASE,
)
LOG_OPEN_RE = re.compile(r"Log:\s*Log file open,\s*(?P<timestamp>[^\r\n]+)", re.IGNORECASE)
SLASH_LOG_TIMESTAMP_RE = re.compile(
    r"^(?P<first>[0-9]{1,2})/(?P<second>[0-9]{1,2})/(?P<year>[0-9]{2}|[0-9]{4}) "
    r"(?P<hour>[0-9]{1,2}):(?P<minute>[0-9]{2}):(?P<second_of_minute>[0-9]{2})"
    r"(?:\.(?P<fraction>[0-9]+))?$"
)
BACKUP_LOG_CLOSE_TIMESTAMP_RE = re.compile(
    r"^Launch-backup-(?P<year>[0-9]{4})\.(?P<month>[0-9]{2})\.(?P<day>[0-9]{2})-"
    r"(?P<hour>[0-9]{2})\.(?P<minute>[0-9]{2})\.(?P<second>[0-9]{2})\.log$",
    re.IGNORECASE,
)
WEB_REQUEST_SEND_RE = re.compile(
    r"WebRequest_[^\s]+\s+SEND:\s+(?P<url>https?://\S+)",
    re.IGNORECASE,
)
COMPLETED_LOG_MARKER = "log: log file closed"
# Rocket League buffers Launch.log writes, so the intro-logo web requests it
# emits at game-time ~12s can take noticeably longer than that to be flushed to
# disk on a cold boot (slow storage, shader/EAC/Epic init, large first-run I/O).
# This is the per-backend-call poll window; the launcher (Form1.cs
# VerifyActiveIntroLogoSelectionAsync) retries the RUNNING session up to 3 times
# on top, so the effective budget is ~3x this. 120 * 0.25s = 30s per call
# (~90s total) gives a slow, heavily-buffered cold boot room to flush the
# intro-logo request to disk instead of killing Rocket League before it can
# prove branding. It returns as soon as the evidence appears, so a healthy
# launch is not slowed; only a genuinely stuck launch waits out the budget.
RUNNING_LOG_SNAPSHOT_ATTEMPTS = 120
RUNNING_LOG_SNAPSHOT_DELAY_SECONDS = 0.25
MAX_PLAUSIBLE_LAUNCH_SESSION_SECONDS = 14 * 24 * 60 * 60
DOTNET_UNIX_EPOCH_TICKS = 621355968000000000
DOTNET_MAX_TICKS = 3155378975999999999
DOTNET_TICKS_PER_SECOND = 10_000_000
PROCESS_LOG_ROUNDING_TOLERANCE_SECONDS = 2.0
MAX_PROCESS_TO_LOG_OPEN_SECONDS = 15 * 60.0
UNSCOPED_PLATFORM = "Unscoped"
SUPPORTED_PLATFORMS = ("Epic", "Steam")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
NON_RUNNING_DIAGNOSTIC_SELECTION_FIELDS = frozenset({"launchLog", "launchLogs"})
NON_RUNNING_ROTATABLE_IDENTITY_FIELDS = frozenset({
    "battleCarsConfig",
    "battleCarsConfigFile",
    "battleCarsConfigs",
    "battleCarsGeneration",
    "launchBattleCarsConfig",
    "launchBattleCarsGeneration",
})


class IntroLogoPreparationError(RuntimeError):
    """A launch-blocking preparation failure with a user-facing explanation."""


class IntroLogoRunningNotReadyError(IntroLogoPreparationError):
    """The open launch log is not ready yet; callers may retry for a bounded interval."""


def _make_web_cache_crc_table() -> tuple[int, ...]:
    table: list[int] = []
    polynomial = 0x04C11DB7
    for index in range(256):
        value = index << 24
        for _ in range(8):
            if value & 0x80000000:
                value = ((value << 1) ^ polynomial) & 0xFFFFFFFF
            else:
                value = (value << 1) & 0xFFFFFFFF
        table.append(value)
    return tuple(table)


WEB_CACHE_CRC_TABLE = _make_web_cache_crc_table()


def log(message: str) -> None:
    print(message, flush=True)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def retry_os_operation(operation):
    last_error: OSError | None = None
    for attempt in range(1, IO_RETRY_ATTEMPTS + 1):
        try:
            return operation()
        except OSError as exc:
            last_error = exc
            if attempt < IO_RETRY_ATTEMPTS:
                time.sleep(IO_RETRY_BASE_DELAY_SECONDS * attempt)
    assert last_error is not None
    raise last_error


def web_cache_crc(data: bytes, seed: int = WEB_CACHE_CRC_SEED) -> int:
    crc = (~seed) & 0xFFFFFFFF
    for byte in data:
        table_index = (byte ^ (crc >> 24)) & 0xFF
        crc = (((crc << 8) & 0xFFFFFFFF) ^ WEB_CACHE_CRC_TABLE[table_index]) & 0xFFFFFFFF
    return (~crc) & 0xFFFFFFFF


def refresh_web_cache_header(data: bytearray) -> None:
    if len(data) < 12:
        raise ValueError("Cached WebCache entry is too short.")
    struct.pack_into("<I", data, 0, len(data) - 8)
    struct.pack_into("<I", data, 8, len(data) - 12)
    struct.pack_into("<I", data, 4, web_cache_crc(bytes(data[8:])))


def require_cooked_directory(path_text: str) -> Path:
    cooked_dir = Path(path_text)
    try:
        cooked_status = retry_os_operation(cooked_dir.stat)
    except FileNotFoundError:
        raise IntroLogoPreparationError(
            f"Rocket League CookedPCConsole folder was not found at '{cooked_dir}'. "
            "Re-select the Rocket League installation in Settings, then try again."
        )
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Rocket League CookedPCConsole folder at '{cooked_dir}' could not be inspected: "
            f"{type(exc).__name__}: {exc}. Check drive, security, or cloud-sync access, then try again."
        ) from exc
    if not stat.S_ISDIR(cooked_status.st_mode):
        raise IntroLogoPreparationError(
            f"Rocket League CookedPCConsole folder was not found at '{cooked_dir}'. "
            "Re-select the Rocket League installation in Settings, then try again."
        )
    return cooked_dir


def validate_source_image(image_path: Path) -> bytes:
    try:
        image_status = retry_os_operation(image_path.stat)
    except FileNotFoundError:
        raise IntroLogoPreparationError(
            f"The required Rocket Swap branding image is missing at '{image_path}'. "
            "Repair or reinstall Rocket Swap, then try again."
        )
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"The required Rocket Swap branding image at '{image_path}' could not be inspected: "
            f"{type(exc).__name__}: {exc}. Allow Rocket Swap through security software, then try again."
        ) from exc
    if not stat.S_ISREG(image_status.st_mode):
        raise IntroLogoPreparationError(
            f"The required Rocket Swap branding image is missing at '{image_path}'. "
            "Repair or reinstall Rocket Swap, then try again."
        )

    try:
        image_data = retry_os_operation(image_path.read_bytes)
        with Image.open(BytesIO(image_data)) as image:
            image.verify()
    except Exception as exc:
        raise IntroLogoPreparationError(
            f"The required Rocket Swap branding image at '{image_path}' could not be read as a valid image: "
            f"{type(exc).__name__}: {exc}. Repair or reinstall Rocket Swap, then try again."
        ) from exc

    return image_data


def make_canvas(source_image: Path, output_image: Path, width: int, height: int) -> None:
    output_image.parent.mkdir(parents=True, exist_ok=True)
    source_data = retry_os_operation(source_image.read_bytes)
    with Image.open(BytesIO(source_data)) as raw:
        src = raw.convert("RGBA")
        bbox = src.getchannel("A").getbbox()
        if bbox:
            src = src.crop(bbox)

        canvas = Image.new("RGBA", (width, height), (0, 0, 0, 0))

        max_width = int(width * 0.78)
        max_height = int(height * 0.78)
        scale = min(max_width / src.width, max_height / src.height)
        next_size = (
            max(1, int(src.width * scale)),
            max(1, int(src.height * scale)),
        )
        resampling = getattr(Image, "Resampling", Image).LANCZOS
        fitted = src.resize(next_size, resampling)
        left = (width - next_size[0]) // 2
        top = (height - next_size[1]) // 2
        canvas.alpha_composite(fitted, (left, top))
        canvas.save(output_image)


def make_canvas_bytes(source_image: Path, width: int, height: int) -> bytes:
    with tempfile.TemporaryDirectory(prefix="rs_intro_canvas_") as tmp:
        output = Path(tmp) / "logo.png"
        make_canvas(source_image, output, width, height)
        return output.read_bytes()


def decode_web_cache_name(path: Path) -> str:
    name = path.name
    padded = name + ("=" * ((4 - len(name) % 4) % 4))
    try:
        decoded_bytes = base64.b64decode(
            padded.encode("ascii"),
            altchars=b"-_",
            validate=True,
        )
        return decoded_bytes.decode("utf-8", errors="strict").replace("\\", "/")
    except (UnicodeError, ValueError, base64.binascii.Error):
        return ""


def is_intro_logo_cache_candidate(decoded_name: str) -> bool:
    lowered = decoded_name.strip().replace("\\", "/").lower()
    resource_path = lowered.split("#", 1)[0].split("?", 1)[0]
    if not resource_path.endswith(".png"):
        return False

    # Psyonix changes separators between live-event image names (for example,
    # EventScreen-Logo and Event-Screen_Logo). Normalizing punctuation keeps
    # discovery compatible without matching unrelated PNG cache entries.
    normalized = re.sub(r"[^a-z0-9]+", "", resource_path)
    # The cache keeps only the end of each URL, so a season logo such as
    # .../LogoImages/S25/S25_MainMenuLogo_x.png can arrive without "LogoImages".
    return ("logoimages" in normalized or "mainmenulogo" in normalized or
            ("event" in normalized and "logo" in normalized))


def find_embedded_png(data: bytes) -> tuple[int, int] | None:
    sig_offset = data.find(b"\x89PNG\r\n\x1a\n")
    if sig_offset < 0 or sig_offset < 55:
        return None

    declared_size_offset = sig_offset - 4
    payload_size = struct.unpack_from("<I", data, declared_size_offset)[0]
    if payload_size <= 0 or sig_offset + payload_size > len(data):
        iend = data.find(b"IEND", sig_offset)
        if iend < 0:
            return None
        payload_size = iend + 8 - sig_offset
    return sig_offset, payload_size


def png_dimensions(png_data: bytes) -> tuple[int, int]:
    if not png_data.startswith(b"\x89PNG\r\n\x1a\n") or len(png_data) < 24:
        raise ValueError("Cached logo payload is not a PNG image.")
    return struct.unpack(">II", png_data[16:24])


def rebuild_web_cache_image(data: bytes, source_image: Path) -> bytes:
    embedded = find_embedded_png(data)
    if embedded is None:
        raise ValueError("Cached logo PNG payload was not found.")

    payload_offset, old_payload_size = embedded
    width, height = png_dimensions(data[payload_offset:payload_offset + old_payload_size])
    replacement = make_canvas_bytes(source_image, width, height)
    replacement_size = len(replacement)

    out = bytearray()
    out += data[:payload_offset]
    out += replacement
    out += data[payload_offset + old_payload_size:]

    declared_size_offset = payload_offset - 4
    property_size_offset = payload_offset - 12
    struct.pack_into("<I", out, declared_size_offset, replacement_size)
    struct.pack_into("<I", out, property_size_offset, replacement_size + 4)
    refresh_web_cache_header(out)
    return bytes(out)


def validate_rebuilt_web_cache_image(data: bytes,
                                     expected_width: int,
                                     expected_height: int) -> None:
    if len(data) < 12:
        raise ValueError("Rebuilt WebCache entry is too short.")
    if struct.unpack_from("<I", data, 0)[0] != len(data) - 8:
        raise ValueError("Rebuilt WebCache outer length is invalid.")
    if struct.unpack_from("<I", data, 8)[0] != len(data) - 12:
        raise ValueError("Rebuilt WebCache payload length is invalid.")
    if struct.unpack_from("<I", data, 4)[0] != web_cache_crc(data[8:]):
        raise ValueError("Rebuilt WebCache outer CRC is invalid.")

    embedded = find_embedded_png(data)
    if embedded is None:
        raise ValueError("Rebuilt WebCache PNG payload was not found.")
    payload_offset, payload_size = embedded
    if struct.unpack_from("<I", data, payload_offset - 4)[0] != payload_size:
        raise ValueError("Rebuilt WebCache Data length is invalid.")
    if struct.unpack_from("<I", data, payload_offset - 12)[0] != payload_size + 4:
        raise ValueError("Rebuilt WebCache Data property length is invalid.")

    png_data = data[payload_offset:payload_offset + payload_size]
    if png_dimensions(png_data) != (expected_width, expected_height):
        raise ValueError("Rebuilt WebCache PNG dimensions changed.")
    with Image.open(BytesIO(png_data)) as image:
        image.verify()


def _directory_entries(path: Path, label: str) -> tuple[Path, ...]:
    try:
        return retry_os_operation(lambda: tuple(path.iterdir()))
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Could not inspect {label} '{path}': {type(exc).__name__}: {exc}. "
            "Close Rocket League and allow Rocket Swap access to your Documents folder, then try again."
        ) from exc


def _list_web_cache_files(
        web_cache_dir: Path,
        best_effort: bool = False,
        skipped_candidates: list[dict[str, object]] | None = None,
        ) -> tuple[list[Path], int]:
    try:
        web_cache_status = retry_os_operation(web_cache_dir.stat)
    except FileNotFoundError:
        raise IntroLogoPreparationError(
            f"Rocket League's WebCache is not initialized at '{web_cache_dir}'. "
            "Launch Rocket League normally, wait for the main menu and online content to load, "
            "close Rocket League, then try again."
        )
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Rocket League's WebCache at '{web_cache_dir}' could not be inspected: "
            f"{type(exc).__name__}: {exc}. Allow Rocket Swap access to Documents and wait for cloud sync, "
            "then try again."
        ) from exc
    if not stat.S_ISDIR(web_cache_status.st_mode):
        raise IntroLogoPreparationError(
            f"Rocket League's WebCache is not initialized at '{web_cache_dir}'. "
            "Launch Rocket League normally, wait for the main menu and online content to load, "
            "close Rocket League, then try again."
        )

    cache_files: list[Path] = []
    scanned_file_count = 0
    for cache_file in _directory_entries(web_cache_dir, "Rocket League WebCache"):
        if cache_file.name.startswith("."):
            continue
        try:
            status = cache_file.stat() if best_effort else retry_os_operation(cache_file.stat)
            is_file = stat.S_ISREG(status.st_mode)
        except OSError as exc:
            if best_effort:
                decoded_name = decode_web_cache_name(cache_file)
                if is_intro_logo_cache_candidate(decoded_name):
                    reason = (
                        f"Could not inspect WebCache entry '{cache_file}': "
                        f"{type(exc).__name__}: {exc}."
                    )
                    if skipped_candidates is not None:
                        skipped_candidates.append({
                            "name": cache_file.name,
                            "decodedName": decoded_name,
                            "reason": reason,
                        })
                    log(
                        f"Intro Logo: Skipping inaccessible cache entry "
                        f"'{decoded_name or cache_file.name}': {type(exc).__name__}: {exc}"
                    )
                continue
            raise IntroLogoPreparationError(
                f"Could not inspect WebCache entry '{cache_file}': {type(exc).__name__}: {exc}. "
                "Close Rocket League and check security or cloud-sync access, then try again."
            ) from exc
        if not is_file:
            continue

        scanned_file_count += 1
        cache_files.append(cache_file)

    return cache_files, scanned_file_count


def _read_fstring(data: bytes, offset: int) -> tuple[str, int]:
    if offset < 0 or offset + 4 > len(data):
        raise ValueError("WebCache property string is truncated.")
    length = struct.unpack_from("<i", data, offset)[0]
    offset += 4
    if length == 0:
        return "", offset
    if length > 0:
        end = offset + length
        if end > len(data):
            raise ValueError("WebCache property string is truncated.")
        raw = data[offset:end]
        if raw.endswith(b"\x00"):
            raw = raw[:-1]
        return raw.decode("windows-1252", errors="strict"), end

    byte_count = -length * 2
    end = offset + byte_count
    if end > len(data):
        raise ValueError("WebCache wide property string is truncated.")
    raw = data[offset:end]
    if raw.endswith(b"\x00\x00"):
        raw = raw[:-2]
    return raw.decode("utf-16-le", errors="strict"), end


def extract_web_cache_data_payload(data: bytes) -> bytes:
    if len(data) < 16:
        raise ValueError("WebCache entry is too short.")
    offset = 16
    while offset < len(data):
        name, offset = _read_fstring(data, offset)
        if not name or name == "None":
            break
        property_type, offset = _read_fstring(data, offset)
        if offset + 8 > len(data):
            raise ValueError("WebCache property header is truncated.")
        property_size = struct.unpack_from("<i", data, offset)[0]
        offset += 8  # property size and array index
        if property_size < 0 or offset + property_size > len(data):
            raise ValueError(f"WebCache property '{name}' has an invalid size.")
        if name == "Data" and property_type == "ArrayProperty":
            if property_size < 4:
                raise ValueError("WebCache Data property is too short.")
            payload_size = struct.unpack_from("<i", data, offset)[0]
            if payload_size < 0 or payload_size > property_size - 4:
                raise ValueError("WebCache Data array has an invalid size.")
            return data[offset + 4:offset + 4 + payload_size]
        offset += property_size
    raise ValueError("WebCache Data property was not found.")


def is_intro_logo_url(url: str) -> bool:
    try:
        parsed = urlsplit(str(url or "").strip())
    except ValueError:
        return False
    if parsed.scheme.lower() not in ("http", "https") or not parsed.netloc:
        return False
    return is_intro_logo_cache_candidate(parsed.path)


def web_cache_names_for_url(url: str) -> tuple[str, ...]:
    encoded = base64.urlsafe_b64encode(url.encode("utf-8")).decode("ascii")
    names = [encoded]
    shortened = encoded[-64:]
    if shortened != encoded:
        names.append(shortened)
    return tuple(names)


def normalize_platform(platform: str | None, allow_unscoped: bool = True) -> str:
    value = str(platform or "").strip()
    if not value:
        if allow_unscoped:
            return UNSCOPED_PLATFORM
        raise IntroLogoPreparationError(
            "Rocket League launcher platform was not provided. Select Epic Games, Heroic, or Steam, then try again."
        )
    if allow_unscoped and value.lower() == UNSCOPED_PLATFORM.lower():
        return UNSCOPED_PLATFORM
    aliases = {
        "epic": "Epic",
        "epicgames": "Epic",
        "heroic": "Epic",
        "steam": "Steam",
    }
    normalized = aliases.get(value.lower())
    if normalized is None:
        raise IntroLogoPreparationError(
            f"Unsupported Rocket League launcher platform '{value}'. Select Epic Games, Heroic, or Steam, then "
            "try again."
        )
    return normalized


def parse_battlecars_config_path(decoded_name: str) -> dict[str, object] | None:
    try:
        path = urlsplit(str(decoded_name or "").strip()).path
    except ValueError:
        return None
    match = BATTLECARS_CONFIG_PATH_RE.fullmatch(path)
    if match is None:
        return None
    try:
        config_platform = normalize_platform(match.group("platform"), allow_unscoped=False)
    except IntroLogoPreparationError:
        return None
    return {
        "path": path.rstrip("/"),
        "generation": int(match.group("generation")),
        "environment": match.group("environment"),
        "platform": config_platform,
        "locale": match.group("locale"),
    }


def _default_log_dir_for_web_cache(web_cache_dir: Path) -> Path:
    if web_cache_dir.parent.name.lower() == "cache":
        return web_cache_dir.parent.parent / "Logs"
    return web_cache_dir.parent / "Logs"


def _timestamp_epoch(year: int, month: int, day: int,
                     hour: int, minute: int, second: int) -> int:
    if year < 100:
        year += 2000 if year <= 68 else 1900
    parsed = datetime(year, month, day, hour, minute, second, tzinfo=timezone.utc)
    return int(parsed.timestamp())


def _parse_log_timestamp_candidates(value: str) -> dict[str, int]:
    text = str(value or "").strip()
    slash_match = SLASH_LOG_TIMESTAMP_RE.fullmatch(text)
    if slash_match is not None:
        values = {name: int(slash_match.group(name)) for name in (
            "first", "second", "year", "hour", "minute", "second_of_minute"
        )}
        candidates: dict[str, int] = {}
        for order, month, day in (
                ("mdy", values["first"], values["second"]),
                ("dmy", values["second"], values["first"])):
            try:
                candidates[order] = _timestamp_epoch(
                    values["year"], month, day,
                    values["hour"], values["minute"], values["second_of_minute"],
                )
            except ValueError:
                continue
        return candidates

    for format_text in ("%Y-%m-%d %H:%M:%S.%f", "%Y-%m-%d %H:%M:%S"):
        try:
            parsed = datetime.strptime(text, format_text)
            return {"iso": int(parsed.replace(tzinfo=timezone.utc).timestamp())}
        except ValueError:
            continue
    return {}


def _parse_log_open_timestamp(value: str) -> int:
    candidates = set(_parse_log_timestamp_candidates(value).values())
    return next(iter(candidates)) if len(candidates) == 1 else 0


def _backup_log_close_timestamp(log_path: Path) -> int:
    match = BACKUP_LOG_CLOSE_TIMESTAMP_RE.fullmatch(log_path.name)
    if match is None:
        return 0
    try:
        return _timestamp_epoch(*(int(match.group(name)) for name in (
            "year", "month", "day", "hour", "minute", "second"
        )))
    except ValueError:
        return 0


def _decode_launch_log_bytes(data: bytes) -> str:
    # Rocket League logs are not guaranteed to remain UTF-8. In particular,
    # Windows archives can contain cp1252 player/profile text while the protocol
    # markers, URLs, and timestamps we inspect are ASCII. Latin-1 is a lossless
    # one-byte view that preserves that ASCII evidence without dropping bytes or
    # depending on the current machine locale. Engine/user payloads can contain
    # arbitrary non-NUL C0 bytes, so only NUL is rejected here: it is strong
    # binary/UTF-16-like evidence and cannot occur in the ASCII protocol lines.
    for offset, value in enumerate(data):
        if value == 0x00:
            raise ValueError(
                f"launch log contains NUL/binary data at byte offset {offset}"
            )
    return data.decode("latin-1")


def _parse_launch_log_record(log_path: Path, text: str) -> dict[str, object]:
    open_match = LOG_OPEN_RE.search(text)
    opened_at = open_match.group("timestamp").strip() if open_match else ""
    opened_timestamp_candidates = _parse_log_timestamp_candidates(opened_at)
    logo_urls: list[str] = []
    seen_urls: set[str] = set()
    for match in WEB_REQUEST_SEND_RE.finditer(text):
        url = match.group("url").strip()
        if is_intro_logo_url(url) and url not in seen_urls:
            seen_urls.add(url)
            logo_urls.append(url)

    config_matches = list(BATTLECARS_URL_RE.finditer(text))
    battlecars_path = ""
    if config_matches:
        battlecars_path = config_matches[-1].group("path").rstrip("/")
    config_metadata = parse_battlecars_config_path(battlecars_path)
    return {
        "path": log_path,
        "openedAt": opened_at,
        "openedTimestamp": _parse_log_open_timestamp(opened_at),
        "openedTimestampCandidates": opened_timestamp_candidates,
        "logoUrls": logo_urls,
        "battleCarsPath": battlecars_path,
        "battleCarsGeneration": int(config_metadata["generation"]) if config_metadata else 0,
        "battleCarsEnvironment": str(config_metadata["environment"]) if config_metadata else "",
        "battleCarsPlatform": str(config_metadata["platform"]) if config_metadata else "",
        "battleCarsLocale": str(config_metadata["locale"]) if config_metadata else "",
    }


def _resolve_completed_launch_log_timestamps(
        records: list[dict[str, object]],
        latest_rotation_timestamp: int = 0) -> None:
    established_orders: set[str] = set()
    for record in records:
        candidates = record.get("openedTimestampCandidates")
        if not isinstance(candidates, dict):
            continue
        slash_orders = {order for order in ("mdy", "dmy") if order in candidates}
        if len(slash_orders) == 1:
            established_orders.update(slash_orders)
    established_order = next(iter(established_orders)) if len(established_orders) == 1 else ""

    # Rocket League rotates the previous canonical Launch.log to a timestamped
    # Launch-backup-* file immediately before opening the new Launch.log. The
    # caller supplies the newest canonical rotation from every validated regular
    # launch-log entry, including an incomplete prior session, so stale completed
    # backups can never outvote a newer crash rotation. The filename uses an
    # unambiguous year-month-day order even when the new log's regional slash date
    # is ambiguous. Only Launch.log itself may consume this narrowly bounded
    # evidence; arbitrary log names, mtimes, missing current headers, and
    # conflicting candidates remain untrusted.

    for record in records:
        candidates = record.get("openedTimestampCandidates")
        if not isinstance(candidates, dict):
            record["openedTimestamp"] = 0
            continue
        distinct_timestamps = set(int(value) for value in candidates.values())
        if len(distinct_timestamps) == 1:
            record["openedTimestamp"] = next(iter(distinct_timestamps))
            continue
        if not distinct_timestamps:
            record["openedTimestamp"] = 0
            continue

        resolved_by_order = int(candidates.get(established_order) or 0) if established_order else 0
        close_timestamp = _backup_log_close_timestamp(Path(str(record["path"])))
        resolved_by_filename = 0
        if close_timestamp:
            plausible = {
                timestamp for timestamp in distinct_timestamps
                if 0 <= close_timestamp - timestamp <= MAX_PLAUSIBLE_LAUNCH_SESSION_SECONDS
            }
            if len(plausible) == 1:
                resolved_by_filename = next(iter(plausible))
            else:
                record["openedTimestamp"] = 0
                record["timestampResolutionError"] = (
                    "canonical backup close timestamp does not identify one plausible prior open timestamp"
                )
                continue

        resolved_by_rotation = 0
        if (Path(str(record["path"])).name.casefold() == "launch.log" and
                latest_rotation_timestamp > 0):
            plausible = {
                timestamp for timestamp in distinct_timestamps
                if 0 <= timestamp - latest_rotation_timestamp <= MAX_PROCESS_TO_LOG_OPEN_SECONDS
            }
            if len(plausible) == 1:
                resolved_by_rotation = next(iter(plausible))

        resolutions = {
            value for value in (resolved_by_order, resolved_by_filename, resolved_by_rotation)
            if value
        }
        if len(resolutions) == 1:
            record["openedTimestamp"] = next(iter(resolutions))
        else:
            record["openedTimestamp"] = 0
            record["timestampResolutionError"] = (
                "date order is unresolved" if not resolutions else
                "date-order evidence conflicts with the canonical backup or rotation timestamp"
            )


def _resolve_current_launch_log_timestamp(record: dict[str, object], file_mtime: float) -> None:
    if int(record.get("openedTimestamp") or 0) > 0:
        return
    candidates = record.get("openedTimestampCandidates")
    if not isinstance(candidates, dict):
        return
    plausible = {
        int(timestamp) for timestamp in candidates.values()
        if abs(float(timestamp) - file_mtime) <= MAX_PLAUSIBLE_LAUNCH_SESSION_SECONDS
    }
    if len(plausible) == 1:
        record["openedTimestamp"] = next(iter(plausible))


def _parse_process_start_utc_ticks(value: object) -> float:
    text = str(value or "").strip()
    if not text or re.fullmatch(r"[0-9]+", text) is None:
        raise IntroLogoPreparationError(
            "Running intro-logo verification requires decimal --process-start-utc-ticks from the exact "
            "RocketLeague process snapshot."
        )
    ticks = int(text)
    if ticks < DOTNET_UNIX_EPOCH_TICKS or ticks > DOTNET_MAX_TICKS:
        raise IntroLogoPreparationError(
            "Running intro-logo verification received an out-of-range --process-start-utc-ticks value."
        )
    return (ticks - DOTNET_UNIX_EPOCH_TICKS) / DOTNET_TICKS_PER_SECOND


def _local_wall_timestamp_utc_candidates(wall_timestamp: int) -> tuple[float, ...]:
    wall = datetime.fromtimestamp(wall_timestamp, timezone.utc)
    components = (wall.year, wall.month, wall.day, wall.hour, wall.minute, wall.second)
    candidates: set[float] = set()
    for is_dst in (-1, 0, 1):
        try:
            candidate = float(time.mktime((*components, -1, -1, is_dst)))
            round_trip = time.localtime(candidate)
        except (OverflowError, OSError, ValueError):
            continue
        if tuple(round_trip[:6]) == components:
            candidates.add(candidate)
    return tuple(sorted(candidates))


def _current_log_process_boundary_error(record: dict[str, object],
                                        process_start_unix: float) -> str:
    # Do not use Launch.log's filesystem mtime as session provenance. Cloud-backed
    # Documents folders and some Windows filesystems can expose a stale mtime even
    # after Rocket League has replaced/written current-session content. The log's
    # embedded "Log file open" wall timestamp is the authoritative evidence here:
    # it is converted through every valid local UTC/DST interpretation and must
    # uniquely fall on the exact RocketLeague process boundary below. A genuinely
    # stale, unclosed Launch.log therefore remains rejected without trusting
    # provider-controlled file metadata.
    opened_timestamp = int(record.get("openedTimestamp") or 0)
    opened_utc_candidates = _local_wall_timestamp_utc_candidates(opened_timestamp)
    matching_candidates = [
        candidate for candidate in opened_utc_candidates
        if process_start_unix - PROCESS_LOG_ROUNDING_TOLERANCE_SECONDS <= candidate <=
        process_start_unix + MAX_PROCESS_TO_LOG_OPEN_SECONDS
    ]
    if len(matching_candidates) != 1:
        return (
            "Current Launch.log open timestamp does not uniquely belong to the exact RocketLeague process start."
        )
    return ""


def _completed_launch_logs(log_dir: Path) -> list[dict[str, object]]:
    try:
        log_status = retry_os_operation(log_dir.stat)
    except FileNotFoundError:
        return []
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Could not inspect Rocket League's Logs folder '{log_dir}': {type(exc).__name__}: {exc}. "
            "Close Rocket League and check security or cloud-sync access, then try again."
        ) from exc
    if not stat.S_ISDIR(log_status.st_mode):
        raise IntroLogoPreparationError(
            f"Rocket League's Logs path '{log_dir}' is not a folder. Repair or relaunch Rocket League, then try again."
        )

    log_paths = [
        path for path in _directory_entries(log_dir, "Rocket League Logs")
        if path.name.lower().startswith("launch") and path.suffix.lower() == ".log"
    ]

    logs: list[Path] = []
    for log_path in log_paths:
        try:
            log_file_status = retry_os_operation(log_path.stat)
            if not stat.S_ISREG(log_file_status.st_mode):
                raise OSError("path is not a regular file")
        except OSError as exc:
            raise IntroLogoPreparationError(
                f"Could not inspect Rocket League launch log '{log_path}': {type(exc).__name__}: {exc}. "
                "Close Rocket League and check security or cloud-sync access, then try again."
            ) from exc
        logs.append(log_path)
    logs.sort(key=lambda path: (path.name.casefold(), str(path).casefold()))
    latest_rotation_timestamp = max(
        (_backup_log_close_timestamp(log_path) for log_path in logs),
        default=0,
    )

    completed_logs: list[dict[str, object]] = []
    for log_path in logs:
        try:
            raw = retry_os_operation(log_path.read_bytes)
        except OSError as exc:
            if log_path.name.casefold() != "launch.log":
                # Cloud-backed Documents folders can leave old Rocket League log
                # archives as placeholders that enumerate and stat successfully
                # but fail when opened (OneDrive commonly reports EINVAL). These
                # files are only historical evidence, so skip the individual
                # archive after retries instead of blocking the next launch. Keep
                # the canonical Launch.log strict because it is the newest local
                # session record and may be the only authoritative log evidence.
                log(
                    f"Intro Logo: Skipping inaccessible Rocket League launch log "
                    f"'{log_path.name}': {type(exc).__name__}: {exc}."
                )
                continue
            raise IntroLogoPreparationError(
                f"Could not read Rocket League launch log '{log_path}': {type(exc).__name__}: {exc}. "
                "Close Rocket League and check security or cloud-sync access, then try again."
            ) from exc
        try:
            text = _decode_launch_log_bytes(raw)
        except (UnicodeError, ValueError) as exc:
            # A completed/backup launch log that is not clean readable text
            # (partial writes, cloud-sync corruption, or non-UTF-8/UTF-16 binary
            # content) is never the active session, so it must not block the
            # launch. Mirror the tolerant reference reader: skip this single
            # corrupt history file instead of aborting the whole intro-logo
            # preparation. The active session's own Launch.log is still decoded
            # strictly in _stable_current_launch_log, so this cannot let a
            # corrupted running session through.
            log(
                f"Intro Logo: Skipping unreadable Rocket League launch log "
                f"'{log_path.name}': {type(exc).__name__}: {exc}."
            )
            continue
        if COMPLETED_LOG_MARKER not in text.lower():
            continue
        completed_logs.append(_parse_launch_log_record(log_path, text))
    _resolve_completed_launch_log_timestamps(completed_logs, latest_rotation_timestamp)
    return completed_logs


def _stable_current_launch_log(log_dir: Path,
                               platform: str,
                               process_start_unix: float) -> dict[str, object]:
    normalized_platform = normalize_platform(platform, allow_unscoped=False)
    current_log = log_dir / "Launch.log"
    last_not_ready = f"Current Rocket League launch log '{current_log}' has not appeared yet."

    for attempt in range(RUNNING_LOG_SNAPSHOT_ATTEMPTS):
        try:
            before = current_log.stat()
            if not stat.S_ISREG(before.st_mode):
                raise IntroLogoPreparationError(
                    f"Current Rocket League launch log path '{current_log}' is not a regular file."
                )
            first = current_log.read_bytes()
            middle = current_log.stat()
            second = current_log.read_bytes()
            after = current_log.stat()
        except IntroLogoPreparationError:
            raise
        except (FileNotFoundError, OSError) as exc:
            last_not_ready = (
                f"Current Rocket League launch log '{current_log}' is not readable yet: "
                f"{type(exc).__name__}: {exc}."
            )
        else:
            stable_status = (
                before.st_size == middle.st_size == after.st_size == len(first) == len(second) and
                before.st_mtime_ns == middle.st_mtime_ns == after.st_mtime_ns and
                first == second
            )
            if not stable_status:
                last_not_ready = (
                    f"Current Rocket League launch log '{current_log}' is still changing and did not provide a "
                    "stable readable snapshot yet."
                )
            else:
                try:
                    text = _decode_launch_log_bytes(second)
                except (UnicodeError, ValueError) as exc:
                    last_not_ready = (
                        f"Current Rocket League launch log '{current_log}' does not contain readable text evidence "
                        f"yet: "
                        f"{type(exc).__name__}: {exc}."
                    )
                    text = ""
                if not text:
                    last_not_ready = (
                        f"Current Rocket League launch log '{current_log}' is empty or undecodable and has not "
                        "provided a stable readable session snapshot yet."
                    )
                elif COMPLETED_LOG_MARKER in text.lower():
                    last_not_ready = (
                        f"Current Rocket League launch log '{current_log}' is still the closed previous session; "
                        "the new open session has not appeared yet."
                    )
                else:
                    record = _parse_launch_log_record(current_log, text)
                    _resolve_current_launch_log_timestamp(record, after.st_mtime)
                    identity = _launch_log_identity(record)
                    if int(record.get("openedTimestamp") or 0) <= 0:
                        last_not_ready = (
                            "Current Rocket League launch log has not emitted a valid 'Log file open' timestamp yet."
                        )
                    elif (process_boundary_error := _current_log_process_boundary_error(
                            record, process_start_unix)):
                        last_not_ready = process_boundary_error
                    elif identity is None:
                        last_not_ready = (
                            "Current Rocket League launch log has not emitted a complete BattleCars configuration "
                            "identity yet."
                        )
                    elif identity[1] != "prod":
                        raise IntroLogoPreparationError(
                            "Current Rocket League launch log identifies a non-Prod BattleCars environment; "
                            "the running session cannot use the prepared branding."
                        )
                    elif identity[2] != normalized_platform:
                        raise IntroLogoPreparationError(
                            f"Current Rocket League launch log identifies platform '{identity[2]}', not "
                            f"'{normalized_platform}'."
                        )
                    elif not record["logoUrls"]:
                        last_not_ready = (
                            "Current Rocket League launch log has not emitted any supported intro-logo requests yet."
                        )
                    else:
                        return record

        if attempt + 1 < RUNNING_LOG_SNAPSHOT_ATTEMPTS:
            time.sleep(RUNNING_LOG_SNAPSHOT_DELAY_SECONDS)

    raise IntroLogoRunningNotReadyError(last_not_ready)


def _load_battlecars_json(cache_file: Path) -> dict[str, object]:
    raw = retry_os_operation(cache_file.read_bytes)
    payload = extract_web_cache_data_payload(raw)
    parsed = json.loads(payload.decode("utf-8-sig"))
    if not isinstance(parsed, dict):
        raise ValueError("BattleCars Data JSON is not an object.")
    return parsed


def _is_truthy(value: object) -> bool:
    if isinstance(value, bool):
        return value
    if isinstance(value, (int, float)):
        return value != 0
    return str(value or "").strip().lower() in ("1", "true", "yes", "on")


def _event_is_active(event: dict[str, object], now_epoch: float) -> bool:
    try:
        end = float(event["EndTime"]) if event.get("EndTime") is not None else None
    except (TypeError, ValueError, OverflowError):
        return False
    if end is not None and now_epoch >= end:
        return False
    return True


def _active_urls_from_battlecars(config: dict[str, object],
                                  now_epoch: float) -> list[tuple[str, str]]:
    selected: list[tuple[str, str]] = []
    dynamic = config.get("DynamicLogosConfig")
    if isinstance(dynamic, dict) and _is_truthy(dynamic.get("bUseDynamicLogos")):
        url = str(dynamic.get("LogoURL") or "").strip()
        if is_intro_logo_url(url):
            selected.append((url, "battlecars.dynamic"))

    special_events = config.get("SpecialEventsConfig")
    events = special_events.get("ActiveEvents") if isinstance(special_events, dict) else None
    if isinstance(events, list):
        for event in events:
            if not isinstance(event, dict) or not _event_is_active(event, now_epoch):
                continue
            url = str(event.get("BackgroundLogoURL") or "").strip()
            if is_intro_logo_url(url):
                selected.append((url, "battlecars.active-event"))
    return selected


def _battlecars_identity(metadata: dict[str, object]) -> tuple[int, str, str, str]:
    return (
        int(metadata["generation"]),
        str(metadata["environment"]).casefold(),
        str(metadata["platform"]),
        str(metadata["locale"]).casefold(),
    )


def _launch_log_identity(log_record: dict[str, object]) -> tuple[int, str, str, str] | None:
    if not log_record.get("battleCarsPath") or not log_record.get("battleCarsPlatform"):
        return None
    return (
        int(log_record.get("battleCarsGeneration") or 0),
        str(log_record.get("battleCarsEnvironment") or "").casefold(),
        str(log_record.get("battleCarsPlatform") or ""),
        str(log_record.get("battleCarsLocale") or "").casefold(),
    )


def _selection_battlecars_identities(
        selection: dict[str, object]) -> set[tuple[int, str, str, str]]:
    config_items = selection.get("battleCarsConfigs")
    if isinstance(config_items, list):
        identities: set[tuple[int, str, str, str]] = set()
        for item in config_items:
            if not isinstance(item, dict):
                continue
            metadata = parse_battlecars_config_path(str(item.get("config") or ""))
            if metadata is not None:
                identities.add(_battlecars_identity(metadata))
        return identities

    metadata = parse_battlecars_config_path(str(selection.get("battleCarsConfig") or ""))
    return {_battlecars_identity(metadata)} if metadata is not None else set()


def _selection_battlecars_scopes(
        selection: dict[str, object]) -> set[tuple[str, str, str]]:
    return {
        (environment, platform, locale)
        for _generation, environment, platform, locale in _selection_battlecars_identities(selection)
    }


def _running_sources_are_covered(current_sources: set[str],
                                 prepared_sources: set[str],
                                 allow_live_log_provenance: bool) -> bool:
    missing_sources = current_sources - prepared_sources
    if not missing_sources:
        return True
    return (
        allow_live_log_provenance and
        missing_sources == {"launch-log"} and
        any(source.startswith("battlecars.") for source in prepared_sources)
    )


def select_required_web_cache_candidates(
        web_cache_dir: Path,
        platform: str | None = None,
        current_launch_log: dict[str, object] | None = None
        ) -> tuple[list[dict[str, object]], int, dict[str, object]]:
    normalized_platform = normalize_platform(platform, allow_unscoped=True)
    if current_launch_log is not None and normalized_platform == UNSCOPED_PLATFORM:
        raise IntroLogoPreparationError(
            "A current Rocket League launch log can only be verified with an explicit launcher platform."
        )
    cache_files, scanned_file_count = _list_web_cache_files(web_cache_dir)
    files_by_name = {path.name.lower(): path for path in cache_files}
    completed_logs = ([current_launch_log] if current_launch_log is not None else
                      _completed_launch_logs(_default_log_dir_for_web_cache(web_cache_dir)))
    battlecars_candidates: list[dict[str, object]] = []
    for cache_file in cache_files:
        decoded_name = decode_web_cache_name(cache_file)
        config_metadata = parse_battlecars_config_path(decoded_name)
        if config_metadata is None:
            continue
        if str(config_metadata["environment"]).casefold() != "prod":
            continue
        config_platform = str(config_metadata["platform"])
        if normalized_platform != UNSCOPED_PLATFORM and config_platform != normalized_platform:
            continue
        try:
            cache_status = retry_os_operation(cache_file.stat)
        except OSError as exc:
            raise IntroLogoPreparationError(
                f"Could not inspect Rocket League's BattleCars configuration '{cache_file}': "
                f"{type(exc).__name__}: {exc}. Close Rocket League and check security or cloud-sync access, "
                "then try again."
            ) from exc
        battlecars_candidates.append({
            "path": cache_file,
            "decodedName": decoded_name,
            "metadata": config_metadata,
            "mtimeNs": cache_status.st_mtime_ns,
            "size": cache_status.st_size,
        })

    session_logs: list[dict[str, object]] = []
    for log_record in completed_logs:
        identity = _launch_log_identity(log_record)
        if (normalized_platform == UNSCOPED_PLATFORM and identity is None and
                int(log_record.get("openedTimestamp") or 0) <= 0):
            raise IntroLogoPreparationError(
                f"Rocket League's completed launch log '{Path(str(log_record['path'])).name}' has no valid "
                "'Log file open' timestamp, so its unscoped intro-logo requests cannot be trusted safely. Launch "
                "Rocket League normally, wait for the main menu, close it cleanly, then try again."
            )
        if identity is None or identity[1] != "prod":
            continue
        if normalized_platform != UNSCOPED_PLATFORM and identity[2] != normalized_platform:
            continue
        if int(log_record.get("openedTimestamp") or 0) <= 0:
            raise IntroLogoPreparationError(
                f"Rocket League's completed launch log '{Path(str(log_record['path'])).name}' has no valid "
                "'Log file open' timestamp, so the active BattleCars configuration cannot be selected safely. "
                "Launch Rocket League normally, wait for the main menu, close it cleanly, then try again."
            )
        session_logs.append(log_record)

    selected_identities: set[tuple[int, str, str, str]] = set()
    if session_logs:
        newest_opened_timestamp = max(int(item["openedTimestamp"]) for item in session_logs)
        newest_identities = {
            identity for item in session_logs
            if int(item["openedTimestamp"]) == newest_opened_timestamp and
            (identity := _launch_log_identity(item)) is not None
        }
        selected_identities.update(newest_identities)

    candidates_by_identity: dict[tuple[int, str, str, str], list[dict[str, object]]] = {}
    for config_candidate in battlecars_candidates:
        metadata = config_candidate["metadata"]
        assert isinstance(metadata, dict)
        candidates_by_identity.setdefault(_battlecars_identity(metadata), []).append(config_candidate)

    if not selected_identities and candidates_by_identity:
        # A clean historical launch is useful for narrowing the preparation set,
        # but it is not necessary for safety. When history is absent or cannot
        # distinguish cached generations/locales, brand every available Prod
        # identity for the selected platform. Running-session verification later
        # proves that Rocket League used one member of this prepared identity set
        # and that all URLs/files requested by that exact session were covered.
        selected_identities.update(candidates_by_identity)

    selected_config_path: Path | None = None
    selected_config_name = ""
    selected_config_metadata: dict[str, object] | None = None
    config_status = "not-found"
    config_urls: list[tuple[str, str]] = []
    selected_configs: list[dict[str, object]] = []
    for selected_identity in sorted(selected_identities):
        selected_config_candidates = candidates_by_identity.get(selected_identity, [])
        if not selected_config_candidates:
            continue
        # Filesystem metadata is only a deterministic tie-breaker among files
        # that encode the exact same opaque BattleCars identity. It never
        # decides between generations, locales, platforms, or environments.
        selected_config_candidates.sort(key=lambda item: (
            -int(item["mtimeNs"]),
            -int(item["size"]),
            str(item["path"]).casefold(),
        ))
        selected_config = selected_config_candidates[0]
        cache_file = selected_config["path"]
        decoded_name = selected_config["decodedName"]
        config_metadata = selected_config["metadata"]
        assert isinstance(cache_file, Path)
        assert isinstance(decoded_name, str)
        assert isinstance(config_metadata, dict)
        try:
            config = _load_battlecars_json(cache_file)
        except (OSError, UnicodeError, ValueError, struct.error) as exc:
            raise IntroLogoPreparationError(
                f"Rocket League's selected BattleCars configuration '{decoded_name or cache_file.name}' could not "
                f"be read: {type(exc).__name__}: {exc}. Launch Rocket League normally, wait for the main menu "
                "and online content to load, close Rocket League, then try again."
            ) from exc
        selected_configs.append({
            "config": decoded_name,
            "configFile": cache_file.name,
            "generation": int(config_metadata["generation"]),
            "environment": str(config_metadata["environment"]),
            "platform": str(config_metadata["platform"]),
            "locale": str(config_metadata["locale"]),
        })
        config_urls.extend(_active_urls_from_battlecars(config, time.time()))

    if selected_configs:
        primary_config = selected_configs[0]
        selected_config_path = web_cache_dir / str(primary_config["configFile"])
        selected_config_name = str(primary_config["config"])
        selected_config_metadata = {
            "generation": int(primary_config["generation"]),
            "environment": str(primary_config["environment"]),
            "platform": str(primary_config["platform"]),
            "locale": str(primary_config["locale"]),
        }
        config_status = "loaded"

    trusted_logs: list[dict[str, object]] = []
    if normalized_platform == UNSCOPED_PLATFORM:
        # An unscoped prepare is only a startup warm-up. Conservatively retain
        # every timestamped completed log request because no launch platform is
        # known yet. The selected config identity still comes from the newest
        # trustworthy Prod session above.
        trusted_logs = [
            log_record for log_record in completed_logs
            if int(log_record.get("openedTimestamp") or 0) > 0 and
            (not log_record.get("battleCarsPath") or _launch_log_identity(log_record) is not None)
        ]
    elif selected_identities:
        trusted_logs = [
            log_record for log_record in completed_logs
            if int(log_record.get("openedTimestamp") or 0) > 0 and
            _launch_log_identity(log_record) in selected_identities
        ]

    launch_logs = [
        {
            "name": Path(str(log_record["path"])).name,
            "openedAt": str(log_record.get("openedAt") or ""),
            "battleCarsConfig": str(log_record.get("battleCarsPath") or ""),
            "battleCarsGeneration": int(log_record.get("battleCarsGeneration") or 0),
            "battleCarsEnvironment": str(log_record.get("battleCarsEnvironment") or ""),
            "battleCarsPlatform": str(log_record.get("battleCarsPlatform") or ""),
            "battleCarsLocale": str(log_record.get("battleCarsLocale") or ""),
            "logoUrls": sorted({
                str(raw_url) for raw_url in log_record.get("logoUrls") or []
                if is_intro_logo_url(str(raw_url))
            }),
        }
        for log_record in trusted_logs
    ]
    launch_logs.sort(
        key=lambda item: (
            str(item["name"]).casefold(),
            str(item["battleCarsConfig"]).casefold(),
        )
    )
    log_logo_urls = sorted({
        url for launch_log in launch_logs for url in launch_log["logoUrls"]
    })

    urls_to_sources: dict[str, set[str]] = {}
    for url, source in config_urls:
        urls_to_sources.setdefault(url, set()).add(source)
    for url in log_logo_urls:
        urls_to_sources.setdefault(url, set()).add("launch-log")

    if not urls_to_sources:
        raise IntroLogoPreparationError(
            "Rocket League's current intro-logo URLs could not be determined from its newest BattleCars "
            f"configuration for {normalized_platform} or trusted completed launch logs. Launch Rocket League "
            "normally, wait for the main menu and online content to load, close Rocket League, then try again."
        )

    candidates_by_name: dict[str, dict[str, object]] = {}
    missing_urls: list[str] = []
    for url, sources in sorted(urls_to_sources.items(), key=lambda item: item[0].lower()):
        mapped_files: list[Path] = []
        for candidate_name in web_cache_names_for_url(url):
            mapped = files_by_name.get(candidate_name.lower())
            if mapped is not None and mapped not in mapped_files:
                mapped_files.append(mapped)
        if not mapped_files:
            missing_urls.append(url)
            continue
        for cache_file in mapped_files:
            entry = candidates_by_name.setdefault(
                cache_file.name.lower(),
                {
                    "path": cache_file,
                    "decodedName": decode_web_cache_name(cache_file),
                    "selectedUrls": set(),
                    "selectionSources": set(),
                },
            )
            entry["selectedUrls"].add(url)
            entry["selectionSources"].update(sources)

    if missing_urls:
        formatted = "; ".join(missing_urls)
        raise IntroLogoPreparationError(
            "Rocket League's active intro-logo cache is incomplete. Missing required cached URL(s): "
            f"{formatted}. Launch Rocket League normally, wait for the main menu and online content to load, "
            "close Rocket League, then try again."
        )

    candidates: list[dict[str, object]] = []
    for entry in candidates_by_name.values():
        entry["selectedUrls"] = sorted(entry["selectedUrls"])
        entry["selectionSources"] = sorted(entry["selectionSources"])
        candidates.append(entry)
    candidates.sort(key=lambda entry: str(entry["path"]).lower())

    all_sources = sorted({source for sources in urls_to_sources.values() for source in sources})
    required_urls = [
        {"url": url, "sources": sorted(sources)}
        for url, sources in sorted(urls_to_sources.items(), key=lambda item: item[0].lower())
    ]
    primary_launch_log = launch_logs[0] if launch_logs else {}
    return candidates, scanned_file_count, {
        "mode": "active-metadata",
        "platform": normalized_platform,
        "sources": all_sources,
        "battleCarsConfig": selected_config_name,
        "battleCarsConfigFile": selected_config_path.name if selected_config_path else "",
        "battleCarsConfigStatus": config_status,
        "battleCarsGeneration": int(selected_config_metadata["generation"]) if selected_config_metadata else 0,
        "battleCarsEnvironment": str(selected_config_metadata["environment"]) if selected_config_metadata else "",
        "battleCarsPlatform": str(selected_config_metadata["platform"]) if selected_config_metadata else "",
        "battleCarsLocale": str(selected_config_metadata["locale"]) if selected_config_metadata else "",
        "battleCarsConfigs": selected_configs,
        "launchLog": str(primary_launch_log.get("name") or ""),
        "launchBattleCarsConfig": str(primary_launch_log.get("battleCarsConfig") or ""),
        "launchBattleCarsGeneration": int(primary_launch_log.get("battleCarsGeneration") or 0),
        "launchBattleCarsEnvironment": str(primary_launch_log.get("battleCarsEnvironment") or ""),
        "launchBattleCarsPlatform": str(primary_launch_log.get("battleCarsPlatform") or ""),
        "launchBattleCarsLocale": str(primary_launch_log.get("battleCarsLocale") or ""),
        "launchLogs": launch_logs,
        "requiredUrls": required_urls,
    }


def select_universal_web_cache_candidates(
        web_cache_dir: Path,
        platform: str | None = None,
        ) -> tuple[list[dict[str, object]], int, dict[str, object]]:
    """Discover every independently usable cached intro-logo entry.

    Universal mode deliberately does not depend on Launch.log, BattleCars
    generations, locale names, event dates, or the launcher process identity.
    Those signals have all varied between otherwise healthy Rocket League
    installations.  The live cache entry itself is the compatibility boundary:
    entries that decode to an intro-logo resource are attempted independently,
    while malformed or locked entries are reported and skipped by the staging
    layer.
    """
    normalized_platform = normalize_platform(platform, allow_unscoped=True)
    inaccessible_candidates: list[dict[str, object]] = []
    cache_files, scanned_file_count = _list_web_cache_files(
        web_cache_dir,
        best_effort=True,
        skipped_candidates=inaccessible_candidates,
    )
    candidates: list[dict[str, object]] = []
    for cache_file in cache_files:
        decoded_name = decode_web_cache_name(cache_file)
        if not is_intro_logo_cache_candidate(decoded_name):
            continue
        candidates.append({
            "path": cache_file,
            "decodedName": decoded_name,
            "selectedUrls": [],
            "selectionSources": ["web-cache-scan"],
        })

    candidates.sort(key=lambda entry: str(entry["path"]).casefold())
    if not candidates:
        inaccessible_detail = ""
        if inaccessible_candidates:
            inaccessible_detail = (
                f" {len(inaccessible_candidates)} possible intro-logo entr"
                f"{'y was' if len(inaccessible_candidates) == 1 else 'ies were'} inaccessible; "
                f"first error: {inaccessible_candidates[0]['reason']}"
            )
        raise IntroLogoPreparationError(
            f"No compatible intro-logo PNG entries were found in Rocket League's WebCache at '{web_cache_dir}'. "
            "Rocket Swap will skip intro branding for this launch; opening Rocket League normally once may "
            f"initialize the cache for a future launch.{inaccessible_detail}"
        )

    return candidates, scanned_file_count, {
        "mode": "universal-cache",
        "platform": normalized_platform,
        "sources": ["web-cache-scan"],
        "requiredUrls": [],
        "discoveredCandidateCount": len(candidates) + len(inaccessible_candidates),
        "skippedCandidates": inaccessible_candidates,
    }


def _write_and_verify(path: Path, data: bytes, purpose: str) -> None:
    try:
        def write_and_read_back() -> bytes:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            return path.read_bytes()

        written = retry_os_operation(write_and_read_back)
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Could not write {purpose} '{path}': {type(exc).__name__}: {exc}. "
            "Check available disk space and allow Rocket Swap through antivirus or folder protection, then try again."
        ) from exc
    if len(written) != len(data) or sha256_bytes(written) != sha256_bytes(data):
        raise IntroLogoPreparationError(
            f"Verification failed after writing {purpose} '{path}'. Check the drive for errors or security software "
            "interference, then try again."
        )


def stage_web_cache_logos(web_cache_dir: Path,
                          source_image: Path,
                          staged_backup_dir: Path,
                          staged_output_dir: Path,
                          platform: str | None = None,
                          universal: bool = False) -> tuple[list[dict[str, object]], int, dict[str, object]]:
    selector = select_universal_web_cache_candidates if universal else select_required_web_cache_candidates
    candidates, scanned_file_count, selection = selector(web_cache_dir, platform)
    selected_configs = selection.get("battleCarsConfigs")
    if isinstance(selected_configs, list) and len(selected_configs) > 1:
        log(
            f"Intro Logo: Multiple {selection['platform']} BattleCars identities are cached; "
            f"preparing a safe branded union of {len(selected_configs)} identities."
        )
    staged_files: list[dict[str, object]] = []

    for candidate in candidates:
        cache_file = candidate["path"]
        decoded_name = str(candidate["decodedName"])
        label = decoded_name or cache_file.name
        try:
            live_data = retry_os_operation(cache_file.read_bytes)
        except OSError as exc:
            failure = IntroLogoPreparationError(
                f"Could not read required WebCache logo '{label}' at '{cache_file}': "
                f"{type(exc).__name__}: {exc}. Close Rocket League and check security or cloud-sync access, "
                "then try again."
            )
            if not universal:
                raise failure from exc
            reason = str(failure)
            selection["skippedCandidates"].append({
                "name": cache_file.name,
                "decodedName": decoded_name,
                "reason": reason,
            })
            log(f"Intro Logo: Skipping incompatible cache entry '{label}': {type(exc).__name__}: {exc}")
            continue

        try:
            original_embedded = find_embedded_png(live_data)
            if original_embedded is None:
                raise ValueError("Cached logo PNG payload was not found.")
            original_offset, original_size = original_embedded
            original_width, original_height = png_dimensions(
                live_data[original_offset:original_offset + original_size]
            )
            patched_data = rebuild_web_cache_image(live_data, source_image)
            validate_rebuilt_web_cache_image(
                patched_data,
                original_width,
                original_height,
            )
            _write_and_verify(staged_backup_dir / cache_file.name, live_data, "the current WebCache backup")
            _write_and_verify(staged_output_dir / cache_file.name, patched_data, "the prepared branded WebCache file")
        except Exception as exc:
            failure = IntroLogoPreparationError(
                f"Could not rebuild required WebCache logo '{label}' from '{cache_file.name}': "
                f"{type(exc).__name__}: {exc}. Launch Rocket League normally to refresh its online content, "
                "close it, then try again. If this continues, Rocket League's WebCache format may have changed."
            )
            if not universal:
                raise failure from exc
            for staged_path in (
                    staged_backup_dir / cache_file.name,
                    staged_output_dir / cache_file.name):
                try:
                    staged_path.unlink(missing_ok=True)
                except OSError:
                    pass
            reason = str(failure)
            selection["skippedCandidates"].append({
                "name": cache_file.name,
                "decodedName": decoded_name,
                "reason": reason,
            })
            log(f"Intro Logo: Skipping incompatible cache entry '{label}': {type(exc).__name__}: {exc}")
            continue

        staged_files.append({
            "name": cache_file.name,
            "decodedName": decoded_name,
            "selectedUrls": list(candidate["selectedUrls"]),
            "selectionSources": list(candidate["selectionSources"]),
            "inputSha256": sha256_bytes(live_data),
            "inputSize": len(live_data),
            "outputSha256": sha256_bytes(patched_data),
            "outputSize": len(patched_data),
        })

    if universal:
        selection["preparedCandidateCount"] = len(staged_files)
    return staged_files, scanned_file_count, selection


def verify_web_cache_snapshot(web_cache_dir: Path,
                              staged_files: list[dict[str, object]],
                              platform: str | None = None,
                              universal: bool = False) -> None:
    expected = {str(entry["name"]): entry for entry in staged_files}
    if universal:
        candidates = [{
            "path": web_cache_dir / name,
            "decodedName": str(entry.get("decodedName") or name),
        } for name, entry in expected.items()]
    else:
        candidates, _, _ = select_required_web_cache_candidates(web_cache_dir, platform)
        actual_names = {candidate["path"].name for candidate in candidates}
        if actual_names != set(expected):
            raise IntroLogoPreparationError(
                "Rocket League's required logo cache set changed during preparation. Close Rocket League and any "
                "cloud-sync activity, then try again."
            )

    for candidate in candidates:
        cache_file = candidate["path"]
        decoded_name = str(candidate["decodedName"])
        entry = expected[cache_file.name]
        label = decoded_name or cache_file.name
        try:
            current_data = retry_os_operation(cache_file.read_bytes)
        except OSError as exc:
            raise IntroLogoPreparationError(
                f"Could not re-check required WebCache logo '{label}': {type(exc).__name__}: {exc}. "
                "Close Rocket League and check security or cloud-sync access, then try again."
            ) from exc
        if (len(current_data) != int(entry["inputSize"]) or
                sha256_bytes(current_data) != str(entry["inputSha256"])):
            raise IntroLogoPreparationError(
                f"Required WebCache logo '{label}' changed during preparation. Close Rocket League, "
                "wait for online content or cloud sync to settle, then try again."
            )


def _json_object_without_duplicate_keys(pairs: list[tuple[str, object]]) -> dict[str, object]:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON property '{key}'")
        result[key] = value
    return result


def _reject_json_constant(value: str):
    raise ValueError(f"invalid JSON number '{value}'")


def _manifest_integer(value: object, label: str, minimum: int = 0) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
        raise ValueError(f"{label} must be an integer greater than or equal to {minimum}")
    return value


def _manifest_string_list(value: object,
                          label: str,
                          require_nonempty: bool = True) -> list[str]:
    if not isinstance(value, list):
        raise ValueError(f"{label} must be an array")
    strings: list[str] = []
    for item in value:
        if not isinstance(item, str) or not item:
            raise ValueError(f"{label} must contain only non-empty strings")
        strings.append(item)
    if require_nonempty and not strings:
        raise ValueError(f"{label} must not be empty")
    if len(set(strings)) != len(strings):
        raise ValueError(f"{label} must not contain duplicates")
    return strings


def load_prepare_manifest(manifest_path: Path) -> dict[str, object]:
    try:
        manifest_status = retry_os_operation(manifest_path.stat)
        if not stat.S_ISREG(manifest_status.st_mode):
            raise OSError("path is not a regular file")
        raw = retry_os_operation(manifest_path.read_bytes)
        manifest = json.loads(
            raw.decode("utf-8"),
            object_pairs_hook=_json_object_without_duplicate_keys,
            parse_constant=_reject_json_constant,
        )
    except (OSError, UnicodeError, ValueError) as exc:
        raise IntroLogoPreparationError(
            f"The intro-logo preparation manifest '{manifest_path}' could not be read: "
            f"{type(exc).__name__}: {exc}. Prepare the required intro logo again before launching."
        ) from exc

    try:
        if not isinstance(manifest, dict):
            raise ValueError("manifest root must be an object")
        if manifest.get("schema") != MANIFEST_SCHEMA:
            raise ValueError(f"schema must be '{MANIFEST_SCHEMA}'")
        if _manifest_integer(manifest.get("schemaVersion"), "schemaVersion", 1) != MANIFEST_SCHEMA_VERSION:
            raise ValueError(f"schemaVersion must be {MANIFEST_SCHEMA_VERSION}")
        run_id = manifest.get("runId")
        if not isinstance(run_id, str) or RUN_ID_RE.fullmatch(run_id) is None:
            raise ValueError("runId must be 32 lowercase hexadecimal characters")
        if not isinstance(manifest.get("createdUtc"), str) or not manifest["createdUtc"]:
            raise ValueError("createdUtc must be a non-empty string")
        if not isinstance(manifest.get("webCachePath"), str) or not manifest["webCachePath"]:
            raise ValueError("webCachePath must be a non-empty string")
        if not isinstance(manifest.get("logoUrl"), str) or not manifest["logoUrl"]:
            raise ValueError("logoUrl must be a non-empty string")

        selection = manifest.get("selection")
        if not isinstance(selection, dict):
            raise ValueError("selection must be an object")
        if selection.get("mode") != "active-metadata":
            raise ValueError("selection.mode must be 'active-metadata'")
        selection_sources = _manifest_string_list(selection.get("sources"), "selection.sources")
        for field in (
                "platform", "battleCarsConfig", "battleCarsConfigFile", "battleCarsConfigStatus",
                "battleCarsEnvironment", "battleCarsPlatform", "battleCarsLocale", "launchLog",
                "launchBattleCarsConfig", "launchBattleCarsEnvironment", "launchBattleCarsPlatform",
                "launchBattleCarsLocale"):
            if not isinstance(selection.get(field), str):
                raise ValueError(f"selection.{field} must be a string")
        selection_platform = selection["platform"]
        if selection_platform not in (*SUPPORTED_PLATFORMS, UNSCOPED_PLATFORM):
            raise ValueError("selection.platform is invalid")
        config_status = selection["battleCarsConfigStatus"]
        if config_status not in ("loaded", "not-found"):
            raise ValueError("selection.battleCarsConfigStatus is invalid")
        config_generation = _manifest_integer(
            selection.get("battleCarsGeneration"),
            "selection.battleCarsGeneration",
        )
        config_metadata = parse_battlecars_config_path(selection["battleCarsConfig"])
        if config_status == "loaded":
            if not selection["battleCarsConfigFile"] or config_metadata is None:
                raise ValueError("selection BattleCars configuration identity is invalid")
            if (config_generation != config_metadata["generation"] or
                    selection["battleCarsEnvironment"] != config_metadata["environment"] or
                    selection["battleCarsPlatform"] != config_metadata["platform"] or
                    selection["battleCarsLocale"] != config_metadata["locale"]):
                raise ValueError("selection BattleCars configuration metadata is inconsistent")
            if selection["battleCarsEnvironment"].casefold() != "prod":
                raise ValueError("selection BattleCars environment must be Prod")
            if (selection_platform != UNSCOPED_PLATFORM and
                    selection["battleCarsPlatform"] != selection_platform):
                raise ValueError("selection BattleCars platform is inconsistent")
        elif (selection["battleCarsConfig"] or selection["battleCarsConfigFile"] or config_generation or
              selection["battleCarsEnvironment"] or selection["battleCarsPlatform"] or
              selection["battleCarsLocale"]):
            raise ValueError("selection contains a BattleCars identity with not-found status")

        config_items = selection.get("battleCarsConfigs")
        if config_items is not None:
            if not isinstance(config_items, list):
                raise ValueError("selection.battleCarsConfigs must be an array")
            config_identities: set[tuple[int, str, str, str]] = set()
            for index, config_item in enumerate(config_items):
                if not isinstance(config_item, dict):
                    raise ValueError(f"selection.battleCarsConfigs[{index}] must be an object")
                for field in ("config", "configFile", "environment", "platform", "locale"):
                    if not isinstance(config_item.get(field), str) or not config_item[field]:
                        raise ValueError(
                            f"selection.battleCarsConfigs[{index}].{field} must be a non-empty string"
                        )
                if ("/" in config_item["configFile"] or "\\" in config_item["configFile"] or
                        config_item["configFile"] in (".", "..")):
                    raise ValueError(f"selection.battleCarsConfigs[{index}].configFile is invalid")
                if decode_web_cache_name(Path(config_item["configFile"])) != config_item["config"]:
                    raise ValueError(
                        f"selection.battleCarsConfigs[{index}].configFile does not encode its configuration"
                    )
                item_generation = _manifest_integer(
                    config_item.get("generation"),
                    f"selection.battleCarsConfigs[{index}].generation",
                )
                item_metadata = parse_battlecars_config_path(config_item["config"])
                if item_metadata is None:
                    raise ValueError(f"selection.battleCarsConfigs[{index}].config is invalid")
                item_identity = _battlecars_identity(item_metadata)
                if item_identity in config_identities:
                    raise ValueError("selection.battleCarsConfigs contains a duplicate identity")
                config_identities.add(item_identity)
                if (item_generation != item_metadata["generation"] or
                        config_item["environment"] != item_metadata["environment"] or
                        config_item["platform"] != item_metadata["platform"] or
                        config_item["locale"] != item_metadata["locale"]):
                    raise ValueError(
                        f"selection.battleCarsConfigs[{index}] configuration metadata is inconsistent"
                    )
                if (config_item["environment"].casefold() != "prod" or
                        (selection_platform != UNSCOPED_PLATFORM and
                         config_item["platform"] != selection_platform)):
                    raise ValueError(f"selection.battleCarsConfigs[{index}] is outside the launch scope")
            if config_status == "loaded":
                if not config_identities or config_metadata is None:
                    raise ValueError("selection.battleCarsConfigs is empty for a loaded selection")
                if _battlecars_identity(config_metadata) not in config_identities:
                    raise ValueError(
                        "selection primary BattleCars configuration is not in selection.battleCarsConfigs"
                    )
            elif config_identities:
                raise ValueError("selection contains BattleCars configurations with not-found status")

        launch_generation = _manifest_integer(
            selection.get("launchBattleCarsGeneration"),
            "selection.launchBattleCarsGeneration",
        )
        launch_config_path = selection["launchBattleCarsConfig"]
        launch_metadata = parse_battlecars_config_path(launch_config_path)
        if not selection["launchLog"]:
            if (launch_config_path or launch_generation or selection["launchBattleCarsEnvironment"] or
                    selection["launchBattleCarsPlatform"] or selection["launchBattleCarsLocale"]):
                raise ValueError("selection launch-log configuration metadata is inconsistent")
        elif not launch_config_path:
            if (launch_generation or selection["launchBattleCarsEnvironment"] or
                    selection["launchBattleCarsPlatform"] or selection["launchBattleCarsLocale"]):
                raise ValueError("selection pathless launch-log metadata is inconsistent")
        elif launch_metadata is not None:
            if (launch_generation != launch_metadata["generation"] or
                    selection["launchBattleCarsEnvironment"] != launch_metadata["environment"] or
                    selection["launchBattleCarsPlatform"] != launch_metadata["platform"] or
                    selection["launchBattleCarsLocale"] != launch_metadata["locale"]):
                raise ValueError("selection launch-log BattleCars metadata is inconsistent")
            if (selection_platform != UNSCOPED_PLATFORM and
                    selection["launchBattleCarsPlatform"] != selection_platform):
                raise ValueError("selection launch-log platform is inconsistent")
        elif (launch_generation or selection["launchBattleCarsEnvironment"] or
              selection["launchBattleCarsPlatform"] or selection["launchBattleCarsLocale"]):
            raise ValueError("selection unrecognized launch-log BattleCars metadata is inconsistent")

        launch_log_items = selection.get("launchLogs")
        if not isinstance(launch_log_items, list):
            raise ValueError("selection.launchLogs must be an array")
        seen_launch_log_names: set[str] = set()
        launch_log_identities: set[tuple[int, str, str, str]] = set()
        provenance_logo_urls: set[str] = set()
        for index, launch_log in enumerate(launch_log_items):
            if not isinstance(launch_log, dict):
                raise ValueError(f"selection.launchLogs[{index}] must be an object")
            for field in (
                    "name", "openedAt", "battleCarsConfig", "battleCarsEnvironment", "battleCarsPlatform",
                    "battleCarsLocale"):
                if not isinstance(launch_log.get(field), str):
                    raise ValueError(f"selection.launchLogs[{index}].{field} must be a string")
            log_name = launch_log["name"]
            if (not log_name or "/" in log_name or "\\" in log_name or
                    log_name.casefold() in seen_launch_log_names):
                raise ValueError(f"selection.launchLogs[{index}].name is invalid or duplicated")
            seen_launch_log_names.add(log_name.casefold())
            if not _parse_log_timestamp_candidates(launch_log["openedAt"]):
                raise ValueError(f"selection.launchLogs[{index}].openedAt is invalid")
            log_generation = _manifest_integer(
                launch_log.get("battleCarsGeneration"),
                f"selection.launchLogs[{index}].battleCarsGeneration",
            )
            log_config_path = launch_log["battleCarsConfig"]
            log_metadata = parse_battlecars_config_path(log_config_path)
            if log_metadata is not None:
                launch_log_identities.add(_battlecars_identity(log_metadata))
                if (log_generation != log_metadata["generation"] or
                        launch_log["battleCarsEnvironment"] != log_metadata["environment"] or
                        launch_log["battleCarsPlatform"] != log_metadata["platform"] or
                        launch_log["battleCarsLocale"] != log_metadata["locale"]):
                    raise ValueError(f"selection.launchLogs[{index}] BattleCars identity is inconsistent")
                if selection_platform != UNSCOPED_PLATFORM:
                    if (launch_log["battleCarsEnvironment"].casefold() != "prod" or
                            launch_log["battleCarsPlatform"] != selection_platform):
                        raise ValueError(f"selection.launchLogs[{index}] is outside the launch scope")
            elif (log_config_path or log_generation or launch_log["battleCarsEnvironment"] or
                  launch_log["battleCarsPlatform"] or launch_log["battleCarsLocale"]):
                raise ValueError(f"selection.launchLogs[{index}] has an invalid BattleCars identity")
            elif selection_platform != UNSCOPED_PLATFORM:
                raise ValueError(f"selection.launchLogs[{index}] is pathless for a scoped launch")
            logo_urls = _manifest_string_list(
                launch_log.get("logoUrls"),
                f"selection.launchLogs[{index}].logoUrls",
                require_nonempty=False,
            )
            if any(not is_intro_logo_url(url) for url in logo_urls):
                raise ValueError(f"selection.launchLogs[{index}].logoUrls contains an unsupported URL")
            provenance_logo_urls.update(logo_urls)

        if selection_platform != UNSCOPED_PLATFORM and len(launch_log_identities) > 1:
            raise ValueError("selection.launchLogs contains more than one scoped BattleCars identity")
        if (selection_platform != UNSCOPED_PLATFORM and config_metadata is not None and
                launch_log_identities and launch_log_identities != {_battlecars_identity(config_metadata)}):
            raise ValueError("selection.launchLogs does not match the selected BattleCars configuration")

        primary_launch_log = launch_log_items[0] if launch_log_items else {}
        expected_primary = {
            "launchLog": str(primary_launch_log.get("name") or ""),
            "launchBattleCarsConfig": str(primary_launch_log.get("battleCarsConfig") or ""),
            "launchBattleCarsGeneration": int(primary_launch_log.get("battleCarsGeneration") or 0),
            "launchBattleCarsEnvironment": str(primary_launch_log.get("battleCarsEnvironment") or ""),
            "launchBattleCarsPlatform": str(primary_launch_log.get("battleCarsPlatform") or ""),
            "launchBattleCarsLocale": str(primary_launch_log.get("battleCarsLocale") or ""),
        }
        if any(selection[field] != value for field, value in expected_primary.items()):
            raise ValueError("selection primary launch-log metadata does not match selection.launchLogs")

        required_url_items = selection.get("requiredUrls")
        if not isinstance(required_url_items, list) or not required_url_items:
            raise ValueError("selection.requiredUrls must be a non-empty array")
        required_urls: dict[str, set[str]] = {}
        for index, item in enumerate(required_url_items):
            if not isinstance(item, dict):
                raise ValueError(f"selection.requiredUrls[{index}] must be an object")
            url = item.get("url")
            if not isinstance(url, str) or not is_intro_logo_url(url):
                raise ValueError(f"selection.requiredUrls[{index}].url is not a supported intro-logo URL")
            if url in required_urls:
                raise ValueError("selection.requiredUrls must not contain duplicate URLs")
            sources = _manifest_string_list(
                item.get("sources"),
                f"selection.requiredUrls[{index}].sources",
            )
            if not set(sources).issubset(selection_sources):
                raise ValueError(f"selection.requiredUrls[{index}].sources is inconsistent")
            required_urls[url] = set(sources)
        if set(selection_sources) != {source for sources in required_urls.values() for source in sources}:
            raise ValueError("selection.sources does not match selection.requiredUrls")
        launch_required_urls = {
            url for url, sources in required_urls.items() if "launch-log" in sources
        }
        if provenance_logo_urls != launch_required_urls:
            raise ValueError("selection.launchLogs does not match launch-log required URLs")

        files = manifest.get("files")
        if not isinstance(files, list) or not files:
            raise ValueError("files must be a non-empty array")
        candidate_count = _manifest_integer(manifest.get("candidateCount"), "candidateCount", 1)
        prepared_count = _manifest_integer(manifest.get("preparedCount"), "preparedCount", 1)
        _manifest_integer(manifest.get("scannedFileCount"), "scannedFileCount", candidate_count)
        if candidate_count != len(files) or prepared_count != len(files):
            raise ValueError("candidateCount and preparedCount must exactly match files")

        source_logo = manifest.get("sourceLogo")
        if not isinstance(source_logo, dict):
            raise ValueError("sourceLogo must be an object")
        if not isinstance(source_logo.get("sha256"), str) or SHA256_RE.fullmatch(source_logo["sha256"]) is None:
            raise ValueError("sourceLogo.sha256 must be a lowercase SHA-256 digest")
        _manifest_integer(source_logo.get("size"), "sourceLogo.size", 1)

        seen_names: set[str] = set()
        file_url_sources: dict[str, set[str]] = {}
        for index, entry in enumerate(files):
            if not isinstance(entry, dict):
                raise ValueError(f"files[{index}] must be an object")
            name = entry.get("name")
            if (not isinstance(name, str) or not name or name in (".", "..") or
                    "/" in name or "\\" in name or name.lower() in seen_names):
                raise ValueError(f"files[{index}].name is invalid or duplicated")
            seen_names.add(name.lower())
            if not isinstance(entry.get("decodedName"), str):
                raise ValueError(f"files[{index}].decodedName must be a string")
            selected_urls = _manifest_string_list(entry.get("selectedUrls"), f"files[{index}].selectedUrls")
            file_sources = _manifest_string_list(
                entry.get("selectionSources"),
                f"files[{index}].selectionSources",
            )
            expected_file_sources: set[str] = set()
            for url in selected_urls:
                if url not in required_urls:
                    raise ValueError(f"files[{index}].selectedUrls contains an unrequired URL")
                expected_file_sources.update(required_urls[url])
                file_url_sources.setdefault(url, set()).update(file_sources)
            if set(file_sources) != expected_file_sources:
                raise ValueError(f"files[{index}].selectionSources is inconsistent")
            for hash_field in ("inputSha256", "outputSha256"):
                digest = entry.get(hash_field)
                if not isinstance(digest, str) or SHA256_RE.fullmatch(digest) is None:
                    raise ValueError(f"files[{index}].{hash_field} must be a lowercase SHA-256 digest")
            _manifest_integer(entry.get("inputSize"), f"files[{index}].inputSize", 1)
            _manifest_integer(entry.get("outputSize"), f"files[{index}].outputSize", 1)
        if set(file_url_sources) != set(required_urls):
            raise ValueError("files do not cover every required intro-logo URL")
    except (KeyError, TypeError, ValueError) as exc:
        raise IntroLogoPreparationError(
            f"The intro-logo preparation manifest '{manifest_path}' is invalid: {exc}. "
            "Prepare the required intro logo again before launching."
        ) from exc

    return manifest


def verify_active(web_cache_dir: Path,
                  manifest_path: Path,
                  platform: str,
                  running: bool = False,
                  process_start_utc_ticks: object = None) -> dict[str, object]:
    normalized_platform = normalize_platform(platform, allow_unscoped=False)
    if running:
        process_start_unix = _parse_process_start_utc_ticks(process_start_utc_ticks)
    else:
        if process_start_utc_ticks not in (None, ""):
            raise IntroLogoPreparationError(
                "--process-start-utc-ticks is only valid with running intro-logo verification."
            )
        process_start_unix = 0.0
    manifest = load_prepare_manifest(manifest_path)
    manifest_selection = manifest["selection"]
    assert isinstance(manifest_selection, dict)
    if manifest_selection.get("platform") != normalized_platform:
        raise IntroLogoPreparationError(
            f"The intro-logo manifest was prepared for {manifest_selection.get('platform') or 'an unknown platform'}, "
            f"not {normalized_platform}. Prepare the required intro logo again for the selected launcher before "
            "launching."
        )
    try:
        supplied_web_cache = retry_os_operation(lambda: web_cache_dir.resolve(strict=True))
        manifest_web_cache = retry_os_operation(
            lambda: Path(str(manifest["webCachePath"])).resolve(strict=True)
        )
    except (OSError, RuntimeError) as exc:
        raise IntroLogoPreparationError(
            f"The prepared or supplied Rocket League WebCache path could not be resolved: "
            f"{type(exc).__name__}: {exc}. Prepare the required intro logo again before launching."
        ) from exc
    if os.path.normcase(str(supplied_web_cache)) != os.path.normcase(str(manifest_web_cache)):
        raise IntroLogoPreparationError(
            "The intro-logo manifest was prepared for a different Rocket League WebCache path. Prepare the "
            "required intro logo again for the selected installation before launching."
        )

    current_log: dict[str, object] | None = None
    if running:
        current_log = _stable_current_launch_log(
            _default_log_dir_for_web_cache(web_cache_dir),
            normalized_platform,
            process_start_unix,
        )
        prepared_scopes = _selection_battlecars_scopes(manifest_selection)
        if manifest_selection.get("battleCarsConfigStatus") != "loaded" or not prepared_scopes:
            raise IntroLogoPreparationError(
                "The prepared manifest has no BattleCars configuration identities for the running session."
            )
        current_identity = _launch_log_identity(current_log)
        if current_identity is None or current_identity[1:] not in prepared_scopes:
            raise IntroLogoPreparationError(
                "Current Rocket League launch log BattleCars environment/platform/locale scope does not exactly "
                "match the prepared branded scope set."
            )
        prepared_urls = {
            str(item["url"]) for item in manifest_selection["requiredUrls"]
        }
        current_urls = {
            str(url) for url in current_log.get("logoUrls") or []
            if is_intro_logo_url(str(url))
        }
        unprepared_urls = sorted(current_urls - prepared_urls)
        if unprepared_urls:
            raise IntroLogoPreparationError(
                "Current Rocket League session requested intro-logo URL(s) that were not prepared: " +
                "; ".join(unprepared_urls) + ". Close Rocket League and prepare the required intro logo again."
            )

    current_candidates, _scanned_file_count, current_selection = select_required_web_cache_candidates(
        web_cache_dir,
        normalized_platform,
        current_log,
    )
    manifest_files = manifest["files"]
    assert isinstance(manifest_files, list)

    if running:
        if current_selection.get("battleCarsConfigStatus") != "loaded":
            raise IntroLogoPreparationError(
                "Current Rocket League session's exact BattleCars configuration is not loaded."
            )
        current_config_identity = (
            int(current_selection["battleCarsGeneration"]),
            str(current_selection["battleCarsEnvironment"]).casefold(),
            str(current_selection["battleCarsPlatform"]),
            str(current_selection["battleCarsLocale"]).casefold(),
        )
        if current_config_identity != current_identity or current_config_identity[1:] not in prepared_scopes:
            raise IntroLogoPreparationError(
                "Current Rocket League session's loaded BattleCars configuration does not match the exact current "
                "log identity or prepared branded identity set."
            )

        prepared_required_urls = {
            str(item["url"]): set(item["sources"])
            for item in manifest_selection["requiredUrls"]
        }
        allow_live_log_provenance = len(_selection_battlecars_identities(manifest_selection)) > 1
        for item in current_selection["requiredUrls"]:
            current_url = str(item["url"])
            current_sources = set(item["sources"])
            prepared_sources = prepared_required_urls.get(current_url)
            if (prepared_sources is None or
                    not _running_sources_are_covered(
                        current_sources,
                        prepared_sources,
                        allow_live_log_provenance,
                    )):
                raise IntroLogoPreparationError(
                    "Current Rocket League session requires an intro-logo URL or source provenance that was not "
                    "prepared. Close Rocket League and prepare the required intro logo again."
                )
        missing_selection_sources = (
            set(current_selection["sources"]) - set(manifest_selection["sources"])
        )
        if (missing_selection_sources and
                not (allow_live_log_provenance and missing_selection_sources == {"launch-log"})):
            raise IntroLogoPreparationError(
                "Current Rocket League session requires intro-logo source provenance that was not prepared. Close "
                "Rocket League and prepare the required intro logo again."
            )

        manifest_files_by_name = {
            str(entry["name"]).casefold(): entry for entry in manifest_files
        }
        for candidate in current_candidates:
            candidate_name = candidate["path"].name
            manifest_entry = manifest_files_by_name.get(candidate_name.casefold())
            if (manifest_entry is None or
                    not set(candidate["selectedUrls"]).issubset(set(manifest_entry["selectedUrls"])) or
                    not _running_sources_are_covered(
                        set(candidate["selectionSources"]),
                        set(manifest_entry["selectionSources"]),
                        allow_live_log_provenance,
                    )):
                raise IntroLogoPreparationError(
                    f"Current Rocket League session requires unprepared intro-logo cache file '{candidate_name}'. "
                    "Close Rocket League and prepare the required intro logo again."
                )
    else:
        # Completed Launch.log files rotate and accumulate independently of the
        # active logo selection. Their names, timestamps and history are useful
        # diagnostics, but the security-relevant provenance is already captured
        # by the exact BattleCars scope, required URL/source map and selected
        # cache files below. Compare every selection field except those two
        # diagnostic snapshots so harmless log rotation cannot block launch.
        current_security_selection = {
            field: value for field, value in current_selection.items()
            if field not in NON_RUNNING_DIAGNOSTIC_SELECTION_FIELDS
        }
        manifest_security_selection = {
            field: value for field, value in manifest_selection.items()
            if field not in NON_RUNNING_DIAGNOSTIC_SELECTION_FIELDS
        }
        if current_security_selection != manifest_security_selection:
            # Generation IDs and their encoded config paths/files can rotate
            # between otherwise identical Prod sessions. Permit only those
            # identity fields to differ, and only when both sides loaded a
            # config while every scope, URL and source field remains exact.
            ignored_rotation_fields = (
                NON_RUNNING_DIAGNOSTIC_SELECTION_FIELDS |
                NON_RUNNING_ROTATABLE_IDENTITY_FIELDS
            )
            current_rotated_selection = {
                field: value for field, value in current_selection.items()
                if field not in ignored_rotation_fields
            }
            manifest_rotated_selection = {
                field: value for field, value in manifest_selection.items()
                if field not in ignored_rotation_fields
            }
            safe_loaded_identity_rotation = (
                current_selection.get("battleCarsConfigStatus") == "loaded" and
                manifest_selection.get("battleCarsConfigStatus") == "loaded" and
                bool(_selection_battlecars_scopes(current_selection)) and
                _selection_battlecars_scopes(current_selection) ==
                _selection_battlecars_scopes(manifest_selection) and
                current_rotated_selection == manifest_rotated_selection
            )
            if not safe_loaded_identity_rotation:
                raise IntroLogoPreparationError(
                    "Rocket League's active intro-logo selection changed after preparation. Prepare the required "
                    "intro logo again before launching."
                )

        current_file_selection = [
            {
                "name": candidate["path"].name,
                "selectedUrls": list(candidate["selectedUrls"]),
                "selectionSources": list(candidate["selectionSources"]),
            }
            for candidate in current_candidates
        ]
        manifest_file_selection = [
            {
                "name": entry["name"],
                "selectedUrls": entry["selectedUrls"],
                "selectionSources": entry["selectionSources"],
            }
            for entry in manifest_files
        ]
        if current_file_selection != manifest_file_selection:
            raise IntroLogoPreparationError(
                "Rocket League's required intro-logo cache files changed after preparation. Prepare the required "
                "intro logo again before launching."
            )

    for entry in manifest_files:
        live_path = web_cache_dir / str(entry["name"])
        try:
            live_status = retry_os_operation(live_path.stat)
            if not stat.S_ISREG(live_status.st_mode):
                raise OSError("path is not a regular file")
            live_data = retry_os_operation(live_path.read_bytes)
        except OSError as exc:
            raise IntroLogoPreparationError(
                f"Required installed intro-logo cache file '{live_path.name}' could not be read: "
                f"{type(exc).__name__}: {exc}. Prepare the required intro logo again before launching."
            ) from exc
        if (len(live_data) != int(entry["outputSize"]) or
                sha256_bytes(live_data) != str(entry["outputSha256"])):
            raise IntroLogoPreparationError(
                f"Required installed intro-logo cache file '{live_path.name}' no longer matches the prepared "
                "branded output. Prepare the required intro logo again before launching."
            )

    return manifest


def _remove_directory_contents(path: Path) -> None:
    if not path.exists():
        return
    for child in _directory_entries(path, "staging folder"):
        if child.is_symlink() or child.is_file():
            retry_os_operation(lambda: child.unlink(missing_ok=True))
        elif child.is_dir():
            retry_os_operation(lambda: shutil.rmtree(child) if child.exists() else None)
        else:
            retry_os_operation(lambda: child.unlink(missing_ok=True))


def _clear_published_directories(output_dir: Path, backup_dir: Path) -> list[str]:
    errors: list[str] = []
    for path in (output_dir, backup_dir):
        try:
            _remove_directory_contents(path)
        except Exception as exc:
            errors.append(f"'{path}': {type(exc).__name__}: {exc}")
    return errors


def publish_staged_file(staged_path: Path,
                        destination_path: Path,
                        expected_sha256: str,
                        expected_size: int,
                        run_id: str) -> None:
    temp_path = destination_path.with_name(f".{destination_path.name}.{run_id}.tmp")
    try:
        def publish_and_read_back() -> bytes:
            destination_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(staged_path, temp_path)
            os.replace(temp_path, destination_path)
            return destination_path.read_bytes()

        published = retry_os_operation(publish_and_read_back)
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Could not publish prepared launch file '{destination_path}': {type(exc).__name__}: {exc}. "
            "Check available disk space and allow Rocket Swap through antivirus or folder protection, then try again."
        ) from exc
    finally:
        try:
            temp_path.unlink(missing_ok=True)
        except OSError:
            pass

    if len(published) != expected_size or sha256_bytes(published) != expected_sha256:
        raise IntroLogoPreparationError(
            f"Published launch file verification failed for '{destination_path}'. Check the drive for errors or "
            "security software interference, then try again."
        )


def write_manifest_atomic(output_dir: Path, manifest: dict[str, object], run_id: str) -> None:
    manifest_path = output_dir / MANIFEST_FILE_NAME
    temp_path = output_dir / f".{MANIFEST_FILE_NAME}.{run_id}.tmp"
    payload = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    try:
        def write_and_commit_manifest() -> bytes:
            with temp_path.open("wb") as stream:
                stream.write(payload)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(temp_path, manifest_path)
            return manifest_path.read_bytes()

        if retry_os_operation(write_and_commit_manifest) != payload:
            raise OSError("manifest read-back did not match the bytes written")
    except OSError as exc:
        raise IntroLogoPreparationError(
            f"Could not finalize the branded launch manifest '{manifest_path}': {type(exc).__name__}: {exc}. "
            "Check available disk space and allow Rocket Swap through antivirus or folder protection, then try again."
        ) from exc
    finally:
        try:
            temp_path.unlink(missing_ok=True)
        except OSError:
            pass


def prepare(cooked_dir: Path,
            image_path: Path,
            backup_dir: Path,
            output_dir: Path,
            work_dir: Path,
            web_cache_dir: Path | None = None,
            logo_url: str = DEFAULT_DYNAMIC_LOGO_URL,
            platform: str | None = None,
            universal: bool = False) -> dict[str, object]:
    run_id = uuid.uuid4().hex
    run_dir: Path | None = None
    try:
        cooked_dir = require_cooked_directory(str(cooked_dir))
        if web_cache_dir is None:
            raise IntroLogoPreparationError(
                "Rocket League's WebCache path was not provided. Re-select the Rocket League installation in "
                "Settings, then try again."
            )
        normalized_platform = normalize_platform(platform, allow_unscoped=True)

        source_image_data = validate_source_image(image_path)
        try:
            work_dir.mkdir(parents=True, exist_ok=True)
            output_dir.mkdir(parents=True, exist_ok=True)
            backup_dir.mkdir(parents=True, exist_ok=True)
            run_dir = Path(tempfile.mkdtemp(prefix=f"intro-logo-{run_id}-", dir=work_dir))
        except OSError as exc:
            raise IntroLogoPreparationError(
                f"Could not create the intro-logo staging folders: {type(exc).__name__}: {exc}. "
                "Check available disk space and allow Rocket Swap through antivirus or folder protection, "
                "then try again."
            ) from exc

        staged_backup_dir = run_dir / "Original"
        staged_output_dir = run_dir / "Modded"
        log("Intro Logo: Preparing optional branded start screen...")
        files, scanned_file_count, selection = stage_web_cache_logos(
            web_cache_dir,
            image_path,
            staged_backup_dir,
            staged_output_dir,
            normalized_platform,
            universal,
        )
        if not files:
            raise IntroLogoPreparationError(
                "Every discovered intro-logo cache entry was locked, malformed, or incompatible. "
                "Rocket Swap will skip intro branding for this launch."
            )

        verify_web_cache_snapshot(web_cache_dir, files, normalized_platform, universal)

        cleanup_errors = _clear_published_directories(output_dir, backup_dir)
        if cleanup_errors:
            raise IntroLogoPreparationError(
                "Could not clear previous intro-logo staging files: " + "; ".join(cleanup_errors) + ". "
                "Close Rocket League and allow Rocket Swap through antivirus or folder protection, then try again."
            )

        for entry in files:
            name = str(entry["name"])
            publish_staged_file(
                staged_backup_dir / name,
                backup_dir / name,
                str(entry["inputSha256"]),
                int(entry["inputSize"]),
                run_id,
            )
            publish_staged_file(
                staged_output_dir / name,
                output_dir / name,
                str(entry["outputSha256"]),
                int(entry["outputSize"]),
                run_id,
            )

        verify_web_cache_snapshot(web_cache_dir, files, normalized_platform, universal)

        manifest: dict[str, object] = {
            "schema": MANIFEST_SCHEMA,
            "schemaVersion": MANIFEST_SCHEMA_VERSION,
            "runId": run_id,
            "createdUtc": datetime.now(timezone.utc).isoformat().replace("+00:00", "Z"),
            "candidateCount": len(files),
            "preparedCount": len(files),
            "scannedFileCount": scanned_file_count,
            "webCachePath": str(web_cache_dir),
            "logoUrl": logo_url,
            "selection": selection,
            "sourceLogo": {
                "sha256": sha256_bytes(source_image_data),
                "size": len(source_image_data),
            },
            "files": files,
        }
        # The manifest is the commit marker. It is deliberately published only
        # after every backup and branded output has passed read-back validation.
        write_manifest_atomic(output_dir, manifest, run_id)
        skipped_count = len(selection.get("skippedCandidates") or [])
        skipped_detail = f", {skipped_count} incompatible entr{'y' if skipped_count == 1 else 'ies'} skipped" if skipped_count else ""
        log(f"Intro Logo: Optional branded start screen is ready ({len(files)} cache file(s){skipped_detail}).")
        return manifest
    except Exception as exc:
        cleanup_errors = _clear_published_directories(output_dir, backup_dir)
        if cleanup_errors:
            raise IntroLogoPreparationError(
                f"{exc} Cleanup also failed for: {'; '.join(cleanup_errors)}. "
                "Close Rocket League and remove folder protection for Rocket Swap, then try again."
            ) from exc
        if isinstance(exc, IntroLogoPreparationError):
            raise
        raise IntroLogoPreparationError(
            f"Unexpected intro-logo preparation failure: {type(exc).__name__}: {exc}. "
            "Close Rocket League and try again; if this continues, repair Rocket Swap."
        ) from exc
    finally:
        if run_dir is not None:
            shutil.rmtree(run_dir, ignore_errors=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Rocket Swap intro logo WebCache patcher")
    subparsers = parser.add_subparsers(dest="command", required=True)

    prepare_parser = subparsers.add_parser("prepare")
    prepare_parser.add_argument("--cooked", required=True)
    prepare_parser.add_argument("--image", required=True)
    prepare_parser.add_argument("--backup-dir", required=True)
    prepare_parser.add_argument("--output-dir", required=True)
    prepare_parser.add_argument("--work-dir", default="")
    prepare_parser.add_argument("--web-cache", default="")
    prepare_parser.add_argument("--logo-url", default=DEFAULT_DYNAMIC_LOGO_URL)
    prepare_parser.add_argument("--platform", default="")
    prepare_parser.add_argument("--universal-cache", action="store_true")

    verify_parser = subparsers.add_parser("verify-active")
    verify_parser.add_argument("--web-cache", required=True)
    verify_parser.add_argument("--manifest", required=True)
    verify_parser.add_argument("--platform", required=True)
    verify_parser.add_argument("--running", action="store_true")
    verify_parser.add_argument("--process-start-utc-ticks", default="")

    args = parser.parse_args()
    try:
        if args.command == "verify-active":
            verify_active(
                Path(args.web_cache),
                Path(args.manifest),
                args.platform,
                args.running,
                args.process_start_utc_ticks,
            )
            log("Intro Logo: Active branded start screen verification passed.")
            return 0
        cooked_dir = require_cooked_directory(args.cooked)
        backup_dir = Path(args.backup_dir)
        work_dir = Path(args.work_dir) if args.work_dir else Path(tempfile.mkdtemp(prefix="rs_intro_logo_"))
        web_cache_dir = Path(args.web_cache) if getattr(args, "web_cache", "") else None
        prepare(
            cooked_dir,
            Path(args.image),
            backup_dir,
            Path(args.output_dir),
            work_dir,
            web_cache_dir,
            args.logo_url,
            args.platform,
            args.universal_cache,
        )
        return 0
    except IntroLogoRunningNotReadyError as exc:
        print(f"Intro Logo: RUNNING_NOT_READY: {exc}", file=sys.stderr, flush=True)
        return 3
    except Exception as exc:
        print(f"Intro Logo: {exc}", file=sys.stderr, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
