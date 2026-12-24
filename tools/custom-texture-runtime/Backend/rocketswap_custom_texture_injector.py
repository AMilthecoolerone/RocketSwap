#!/usr/bin/env python3
import argparse
import hashlib
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple


def runtime_dir() -> Path:
    if getattr(sys, "frozen", False) or "__compiled__" in globals():
        return Path(sys.argv[0]).resolve().parent
    return Path(__file__).resolve().parent


SCRIPT_DIR = runtime_dir()
sys.path.insert(0, str(SCRIPT_DIR))

try:
    import rl_upk_editor as upk
except Exception as exc:
    print(json.dumps({
        "success": False,
        "message": f"Rocket Swap UPK backend missing: {exc}",
    }))
    sys.exit(2)


PACKAGE_FILE_TAG = 0x9E2A83C1
TFC_BLOCK_SIZE = 0x20000


BODY_TARGETS = {
    23: {
        "label": "Octane",
        "upk": "Startup.upk",
        "textures": {
            # Skin ID 0 resolves through the body's BlankSkin texture.  Patching
            # Pepe_Parts_RGB changes permanent body-part masks and does not make
            # a custom decal appear when the player has no decal equipped.
            "Diffuse": ("Pepe_Body_D", "PF_DXT5"),
            "Skin": ("Pepe_Body_BlankSkin", "PF_DXT5"),
            "Chassis.Diffuse": ("Chasis_Pepe_D", "PF_DXT1"),
        },
    },
    4284: {
        "label": "Fennec",
        "upk": "body_grain_SF.upk",
        "textures": {
            "Diffuse": ("Body_Grain_D", "PF_DXT5"),
            "Skin": ("Body_Grain_BlankSkin", "PF_DXT5"),
            "Chassis.Diffuse": ("Chassis_Grain_D", "PF_DXT1"),
        },
    },
    403: {
        "label": "Dominus",
        "upk": "Body_MuscleCar_SF.upk",
        "textures": {
            "Diffuse": ("MuscleCar_Body_D", "PF_DXT5"),
            "Skin": ("MuscleCar_BlankSkin", "PF_DXT5"),
            "Chassis.Diffuse": ("MuscleCar_Chassis_D", "PF_DXT1"),
        },
    },
    4770: {
        "label": "Dominus",
        "upk": "Body_MuscleCar_SF.upk",
        "textures": {
            "Diffuse": ("MuscleCar_Body_D", "PF_DXT5"),
            "Skin": ("MuscleCar_BlankSkin", "PF_DXT5"),
            "Chassis.Diffuse": ("MuscleCar_Chassis_D", "PF_DXT1"),
        },
    },
}

BALL_TEXTURE_NAME = "Ball_Default00_D"

# Packages that each cook their own copy of the shared ball Texture2D export.
# Rocket League duplicates Ball_Default00_D into ~70 gameinfo/arena packages, but
# every copy points at the SAME Textures2.tfc slots. We only need one of these to
# read the streamed-mip layout; overwriting the shared TFC slots updates the ball
# in every context at once (see apply_ball).
BALL_TARGETS = [
    ("GameInfo_Soccar_SF.upk", "Ball_Default00_D", "PF_DXT1"),
    ("Mutators_Balls_SF.upk", "Ball_Default00_D", "PF_DXT1"),
]

# Also update the inline tails cooked into the core gameplay & training packages.
# All streamed high-res mips (2048..128) live in Textures2.tfc and update every
# arena/mode at once; patching the 4 core inline owners avoids spending minutes
# recompressing 46 unused LTM/background packages.
BALL_OWNER_PACKAGES = [
    "GameInfo_Soccar_SF.upk",
    "Mutators_Balls_SF.upk",
    "gameinfo_trainingeditor_sf.upk",
    "gameinfo_tutorial_sf.upk",
]

BOOST_METER_TARGETS = {
    "Background": ("GFX_Hud_SF.upk", "BoostMeter_Background", "PF_DXT5"),
    "Fill": ("GFX_Hud_SF.upk", "BoostMeter_Fill", "PF_DXT5"),
    "Tintable": ("GFX_Hud_SF.upk", "BoostMeter_FillTintablePortion", "PF_DXT5"),
    "Glow": ("GFX_Hud_SF.upk", "BoostMeter_Glow", "PF_DXT5"),
}

# Rocket League's HUD package uses a Psyonix-specific append/redirect layout.
# These offsets are for the currently supported vanilla GFX_Hud_SF.upk
# (SHA-256 026ecd57...). Generic UPK rebuilding is rejected by the game.
BOOST_VANILLA_SHA256 = "026ecd571c0432c50266d24f51d214b28298aee6f63d4c7077cb6e6ea05c654f"
BOOST_CHUNK0_OFFSET = 25641
BOOST_HEADER_TRIGGER_OFFSET = 9257
BOOST_HEADER_TRIGGER = bytes.fromhex(
    "d9b1a439ed61221d344d7a8cc3268ac2e784c75b6ff6d0c61eb8e0e113d0b317"
)
BOOST_CHUNK5_TOTAL_BYTES = 555959
BOOST_CHUNK5_COMPRESSED_TOTAL = 555879
BOOST_TEXTURE_SLOTS = {
    "Background": (1682852, 1748388, 256, 256),
    "Fill": (1748765, 1814301, 256, 256),
    "Tintable": (1814678, 1880214, 256, 256),
    "Glow": (1880591, 1884687, 64, 64),
}

DEFAULT_WHEEL_PACKAGE = "wheel_basic_aw_SF.upk"


@dataclass
class MipInfo:
    flags_offset: int
    flags: int
    element_count: int
    element_count_offset: int
    disk_size: int
    disk_size_offset: int
    offset64: Optional[int]
    offset64_offset: Optional[int]
    data_offset: Optional[int]
    width: int
    height: int
    width_offset: int
    height_offset: int


@dataclass
class TextureInfo:
    export: object
    format_name: str
    tfc_name: str
    mips: List[MipInfo]


def result(success: bool, message: str, **extra) -> int:
    payload = {"success": success, "message": message}
    payload.update(extra)
    print(json.dumps(payload, ensure_ascii=False))
    return 0 if success else 1


def log(message: str) -> None:
    print(message, flush=True)


def expected_dxt_size(width: int, height: int, fmt: str) -> int:
    block_bytes = 8 if fmt == "PF_DXT1" else 16
    return max(1, (width + 3) // 4) * max(1, (height + 3) // 4) * block_bytes


def expected_texture_size(width: int, height: int, fmt: str) -> int:
    if fmt == "PF_A8R8G8B8":
        return width * height * 4
    return expected_dxt_size(width, height, fmt)


def parse_hex_color_bytes(value: str) -> Tuple[int, int, int, int]:
    text = str(value or "").strip()
    if text.startswith("#"):
        text = text[1:]
    if len(text) == 3:
        text = "".join(ch * 2 for ch in text)
    if len(text) == 6:
        text += "FF"
    if len(text) != 8:
        raise ValueError("Solid texture color must be #RRGGBB or #RRGGBBAA")
    return (
        int(text[0:2], 16),
        int(text[2:4], 16),
        int(text[4:6], 16),
        int(text[6:8], 16),
    )


def encode_solid_color_mip(color_hex: str, width: int, height: int, fmt: str) -> bytes:
    if fmt != "PF_A8R8G8B8":
        raise ValueError(f"Solid color texture patch only supports PF_A8R8G8B8, not {fmt}")
    red, green, blue, alpha = parse_hex_color_bytes(color_hex)
    return bytes((blue, green, red, alpha)) * (width * height)


def rgb565_to_rgb(value: int) -> Tuple[int, int, int]:
    red = (value >> 11) & 0x1F
    green = (value >> 5) & 0x3F
    blue = value & 0x1F
    return (
        (red << 3) | (red >> 2),
        (green << 2) | (green >> 4),
        (blue << 3) | (blue >> 2),
    )


def rgb_to_rgb565(red: int, green: int, blue: int) -> int:
    return ((red * 31 + 127) // 255 << 11) | ((green * 63 + 127) // 255 << 5) | ((blue * 31 + 127) // 255)


def tint_rgb(red: int, green: int, blue: int, target: Tuple[int, int, int, int]) -> Tuple[int, int, int]:
    luminance = (0.2126 * red + 0.7152 * green + 0.0722 * blue) / 255.0
    target_red, target_green, target_blue, _alpha = target
    if max(target_red, target_green, target_blue) < 48:
        detail = round(8 + (luminance * 28))
        return (
            min(255, round(target_red * 0.75) + detail),
            min(255, round(target_green * 0.75) + detail),
            min(255, round(target_blue * 0.75) + detail),
        )
    scale = 0.32 + (luminance * 0.88)
    return (
        min(255, round(target_red * scale)),
        min(255, round(target_green * scale)),
        min(255, round(target_blue * scale)),
    )


def tint_dxt_color_block(block: bytearray, color_offset: int, target: Tuple[int, int, int, int]) -> None:
    color0, color1 = struct.unpack_from("<HH", block, color_offset)
    old_four_color = color0 > color1
    tinted0 = rgb_to_rgb565(*tint_rgb(*rgb565_to_rgb(color0), target))
    tinted1 = rgb_to_rgb565(*tint_rgb(*rgb565_to_rgb(color1), target))
    if old_four_color and tinted0 <= tinted1:
        tinted0 = min(0xFFFF, tinted1 + 1)
    elif not old_four_color and tinted0 > tinted1:
        tinted0 = tinted1
    struct.pack_into("<HH", block, color_offset, tinted0, tinted1)


def tint_texture_mip(raw: bytes, fmt: str, color_hex: str) -> bytes:
    target = parse_hex_color_bytes(color_hex)
    if fmt == "PF_A8R8G8B8":
        if len(raw) % 4 != 0:
            raise ValueError("BGRA texture payload size is not divisible by four")
        output = bytearray(raw)
        for offset in range(0, len(output), 4):
            blue, green, red, alpha = output[offset:offset + 4]
            new_red, new_green, new_blue = tint_rgb(red, green, blue, target)
            output[offset:offset + 4] = bytes((new_blue, new_green, new_red, alpha))
        return bytes(output)

    if fmt == "PF_BC7":
        raise ValueError("PF_BC7 tinting requires texconv")

    block_size = 8 if fmt == "PF_DXT1" else 16
    color_offset = 0 if fmt == "PF_DXT1" else 8
    if len(raw) % block_size != 0:
        raise ValueError(f"{fmt} texture payload has an invalid block size")
    output = bytearray(raw)
    for offset in range(0, len(output), block_size):
        block = output[offset:offset + block_size]
        tint_dxt_color_block(block, color_offset, target)
        output[offset:offset + block_size] = block
    return bytes(output)


def encode_dds_mip_with_pillow(image_path: Path, width: int, height: int, fmt: str) -> bytes:
    from PIL import Image

    if fmt == "PF_BC7":
        raise ValueError("Pillow does not encode BC7 textures")
    pixel_format = "DXT1" if fmt == "PF_DXT1" else "DXT5"
    with Image.open(image_path) as image:
        resampling = getattr(Image, "Resampling", Image).LANCZOS
        # Masks contain independent RGB information underneath alpha.
        mip = Image.merge("RGBA", tuple(channel.resize((width, height), resampling)
                                      for channel in image.convert("RGBA").split()))
        buf = io.BytesIO()
        mip.save(buf, format="DDS", pixel_format=pixel_format)
    raw = buf.getvalue()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        raise ValueError(f"Pillow did not produce a valid {pixel_format} DDS")
    return raw[128:]


def encode_dds_mip_with_texconv(image_path: Path,
                                width: int,
                                height: int,
                                fmt: str,
                                work_dir: Path,
                                texconv_path: Path) -> bytes:
    if not texconv_path.exists():
        raise FileNotFoundError(f"texconv.exe not found: {texconv_path}")

    out_dir = work_dir / "texconv"
    out_dir.mkdir(parents=True, exist_ok=True)
    dds_fmt = {
        "PF_DXT1": "BC1_UNORM",
        "PF_DXT5": "BC3_UNORM",
        "PF_BC7": "BC7_UNORM",
    }.get(fmt)
    if not dds_fmt:
        raise ValueError(f"texconv encoding is not supported for {fmt}")
    cmd = [
        str(texconv_path),
        "-nologo",
        "-f", dds_fmt,
        "-m", "1",
        "-w", str(width),
        "-h", str(height),
        "-y",
        "-o", str(out_dir),
        str(image_path),
    ]
    proc = subprocess.run(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=480,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    if proc.returncode != 0:
        raise ValueError(f"texconv failed for {image_path.name}: {proc.stdout.strip()}")

    candidates = list(out_dir.glob(f"{image_path.stem}.dds")) + list(out_dir.glob(f"{image_path.stem}.DDS"))
    if not candidates:
        candidates = sorted(out_dir.glob("*.dds")) + sorted(out_dir.glob("*.DDS"))
    if not candidates:
        raise ValueError(f"texconv did not write a DDS for {image_path}")

    raw = candidates[0].read_bytes()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        raise ValueError(f"texconv output is not a valid DDS: {candidates[0]}")
    payload_offset = 148 if raw[84:88] == b"DX10" else 128
    return raw[payload_offset:]


def encode_dds_mip(image_path: Path,
                   width: int,
                   height: int,
                   fmt: str,
                   work_dir: Path,
                   texconv_path: Path) -> bytes:
    try:
        payload = encode_dds_mip_with_pillow(image_path, width, height, fmt)
    except Exception:
        payload = encode_dds_mip_with_texconv(image_path, width, height, fmt, work_dir, texconv_path)

    expected = expected_dxt_size(width, height, fmt)
    if len(payload) != expected:
        pixel_format = "DXT1" if fmt == "PF_DXT1" else "DXT5"
        raise ValueError(
            f"{pixel_format} payload size mismatch for {width}x{height}: "
            f"{len(payload)} != {expected}"
        )
    return payload


def build_bc7_dds(raw: bytes, width: int, height: int) -> bytes:
    header = bytearray(b"DDS ")
    header += struct.pack("<I", 124)
    header += struct.pack("<IIIIII", 0x00081007, height, width, len(raw), 0, 1)
    header += b"\x00" * (11 * 4)
    header += struct.pack("<II4sIIIII", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    header += struct.pack("<IIIII", 0x1000, 0, 0, 0, 0)
    header += struct.pack("<IIIII", 98, 3, 0, 1, 0)
    if len(header) != 148:
        raise ValueError(f"Invalid BC7 DDS header size: {len(header)}")
    return bytes(header) + raw


def tint_bc7_mip(raw: bytes,
                 width: int,
                 height: int,
                 color_hex: str,
                 work_dir: Path,
                 texconv_path: Path) -> bytes:
    if not texconv_path.exists():
        raise FileNotFoundError(f"texconv.exe not found: {texconv_path}")

    from PIL import Image, ImageOps

    target = parse_hex_color_bytes(color_hex)
    cache_key = hashlib.sha256(
        raw + f"|{width}|{height}|{color_hex}".encode("utf-8")
    ).hexdigest()
    task_dir = work_dir / "bc7_tint" / cache_key
    if task_dir.exists():
        shutil.rmtree(task_dir)
    task_dir.mkdir(parents=True, exist_ok=True)

    source_dds = task_dir / "source.dds"
    source_dds.write_bytes(build_bc7_dds(raw, width, height))
    decode_dir = task_dir / "decoded"
    decode_dir.mkdir(parents=True, exist_ok=True)
    decode_cmd = [
        str(texconv_path),
        "-nologo",
        "-ft", "png",
        "-y",
        "-o", str(decode_dir),
        str(source_dds),
    ]
    decoded = subprocess.run(
        decode_cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=480,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    if decoded.returncode != 0:
        raise ValueError(f"texconv could not decode BC7 texture: {decoded.stdout.strip()}")

    png_candidates = sorted(decode_dir.glob("*.png")) + sorted(decode_dir.glob("*.PNG"))
    if not png_candidates:
        raise ValueError("texconv did not produce a PNG while decoding BC7 texture")

    tinted_png = task_dir / "tinted.png"
    with Image.open(png_candidates[0]) as image:
        rgba = image.convert("RGBA")
        luminance = ImageOps.grayscale(rgba)
        alpha = rgba.getchannel("A")
        red, green, blue, _alpha = target
        if max(red, green, blue) < 48:
            channels = [
                luminance.point(
                    lambda value, channel=channel: min(
                        255,
                        round(channel * 0.75) + 8 + round(value * 28 / 255),
                    )
                )
                for channel in (red, green, blue)
            ]
        else:
            channels = [
                luminance.point(
                    lambda value, channel=channel: min(
                        255,
                        round(channel * (0.32 + (value / 255.0) * 0.88)),
                    )
                )
                for channel in (red, green, blue)
            ]
        Image.merge("RGBA", (*channels, alpha)).save(tinted_png, format="PNG")

    return encode_dds_mip_with_texconv(
        tinted_png,
        width,
        height,
        "PF_BC7",
        task_dir,
        texconv_path,
    )


def tint_texture_mip_with_tools(raw: bytes,
                                fmt: str,
                                width: int,
                                height: int,
                                color_hex: str,
                                work_dir: Path,
                                texconv_path: Path) -> bytes:
    if fmt == "PF_BC7":
        return tint_bc7_mip(raw, width, height, color_hex, work_dir, texconv_path)
    return tint_texture_mip(raw, fmt, color_hex)


def encode_bgra_mip(image_path: Path, width: int, height: int) -> bytes:
    from PIL import Image

    with Image.open(image_path) as image:
        resampling = getattr(Image, "Resampling", Image).LANCZOS
        mip = image.convert("RGBA").resize((width, height), resampling)
        rgba = mip.tobytes()

    out = bytearray(len(rgba))
    out[0::4] = rgba[2::4]
    out[1::4] = rgba[1::4]
    out[2::4] = rgba[0::4]
    out[3::4] = rgba[3::4]
    return bytes(out)


def image_dimensions(image_path: Path) -> Tuple[int, int]:
    from PIL import Image

    with Image.open(image_path) as image:
        return image.size


def encode_texture_mip(image_path: Path,
                       width: int,
                       height: int,
                       fmt: str,
                       work_dir: Path,
                       texconv_path: Path) -> bytes:
    try:
        stat = image_path.stat()
        cache_key = hashlib.sha256(
            f"v3|{image_path.resolve()}|{stat.st_size}|{stat.st_mtime_ns}|{width}|{height}|{fmt}".encode("utf-8")
        ).hexdigest()
        cache_dir = work_dir / "encoded_texture_cache"
        cache_path = cache_dir / f"{cache_key}.bin"
        expected = expected_texture_size(width, height, fmt)
        if cache_path.exists() and cache_path.stat().st_size == expected:
            return cache_path.read_bytes()
    except Exception:
        cache_path = None

    if fmt == "PF_A8R8G8B8":
        payload = encode_bgra_mip(image_path, width, height)
    else:
        payload = encode_dds_mip(image_path, width, height, fmt, work_dir, texconv_path)

    expected = expected_texture_size(width, height, fmt)
    if len(payload) != expected:
        raise ValueError(
            f"{fmt} payload size mismatch for {width}x{height}: "
            f"{len(payload)} != {expected}"
        )

    if cache_path is not None:
        try:
            cache_path.parent.mkdir(parents=True, exist_ok=True)
            tmp_path = cache_path.with_suffix(".tmp")
            tmp_path.write_bytes(payload)
            tmp_path.replace(cache_path)
        except Exception:
            pass

    return payload


def build_tfc_payload(raw_dxt: bytes) -> bytes:
    chunks: List[bytes] = []
    table: List[Tuple[int, int]] = []
    for pos in range(0, len(raw_dxt), TFC_BLOCK_SIZE):
        block = raw_dxt[pos:pos + TFC_BLOCK_SIZE]
        comp = zlib.compress(block, 9)
        chunks.append(comp)
        table.append((len(comp), len(block)))

    out = bytearray()
    out += struct.pack("<IIII", PACKAGE_FILE_TAG, TFC_BLOCK_SIZE,
                       sum(len(c) for c in chunks), len(raw_dxt))
    for comp_size, uncomp_size in table:
        out += struct.pack("<II", comp_size, uncomp_size)
    for comp in chunks:
        out += comp
    return bytes(out)


def clean_name(text: str) -> str:
    return str(text).split("\x00", 1)[0]


def int_value(value, fallback: int = 0) -> int:
    try:
        return int(value)
    except Exception:
        return fallback


def find_export(package, texture_name: str):
    if texture_name.startswith('#') and texture_name[1:].isdigit():
        index=int(texture_name[1:])
        if 0<index<=len(package.exports) and package.export_class_name(package.exports[index-1])=='Texture2D':
            return package.exports[index-1]
        raise ValueError('Invalid explicit texture export index.')
    name_matches = [
        exp for exp in package.exports
        if clean_name(package.resolve_name(exp.object_name)).lower() == texture_name.lower()
    ]
    if not name_matches:
        raise ValueError(f"Texture2D export not found: {texture_name}")

    for exp in name_matches:
        if clean_name(package.export_class_name(exp)) == "Texture2D":
            return exp

    classes = ", ".join(sorted({clean_name(package.export_class_name(exp)) for exp in name_matches}))
    raise ValueError(f"Export {texture_name} is {classes}, not Texture2D")


def property_map(package, export) -> Tuple[Dict[str, object], int]:
    raw = package.object_data(export)
    end, props, ended = upk._try_parse_property_stream(package, raw, 0)
    if not ended:
        best_start = 0
        best_end = 0
        best_props = []
        best_score = -1
        max_scan = min(max(0, len(raw) - 24), 1024)
        for start in range(1, max_scan + 1):
            candidate_end, candidate_props, candidate_ended = upk._try_parse_property_stream(package, raw, start)
            if not candidate_props or not candidate_ended:
                continue
            score = len(candidate_props) * 1000 + min(candidate_end - start, 512) - start
            if score > best_score:
                best_start = start
                best_end = candidate_end
                best_props = candidate_props
                best_score = score
                ended = True
        if best_props:
            _ = best_start
            end = best_end
            props = best_props
    if not ended:
        raise ValueError(f"Could not parse Texture2D properties for {package.resolve_name(export.object_name)}")
    return {prop.name: prop for prop in props}, end


def parse_texture(package, texture_name: str) -> TextureInfo:
    export = find_export(package, texture_name)
    props, end = property_map(package, export)
    fmt_prop = props.get("Format")
    tfc_prop = props.get("TextureFileCacheName")
    if not fmt_prop:
        raise ValueError(f"Texture2D metadata incomplete: {texture_name}")

    fmt = str(fmt_prop.value)
    if fmt not in ("PF_DXT1", "PF_DXT5", "PF_A8R8G8B8", "PF_BC7"):
        raise ValueError(f"Unsupported texture format for {texture_name}: {fmt}")

    # Inline textures do not carry TextureFileCacheName. Only external mips
    # need a cache name, so keeping this optional is essential for banners and
    # several attachment textures.
    tfc_name = str(tfc_prop.value).strip() if tfc_prop else ""
    raw = package.object_data(export)
    cursor = end + 12
    if cursor + 4 > len(raw):
        raise ValueError(f"Texture2D mip table missing: {texture_name}")

    mip_count = struct.unpack_from("<I", raw, cursor)[0]
    cursor += 4
    if mip_count <= 0 or mip_count > 32:
        raise ValueError(f"Invalid mip count for {texture_name}: {mip_count}")

    mips: List[MipInfo] = []
    for _ in range(mip_count):
        flags_offset = cursor
        flags, element_count, disk_size = struct.unpack_from("<III", raw, cursor)
        cursor += 12
        element_count_offset = flags_offset + 4
        disk_size_offset = flags_offset + 8
        external = (flags & 0x3) == 0x3
        offset64 = None
        offset64_offset = None
        data_offset = None
        if external:
            if not tfc_name:
                raise ValueError(f"Texture cache name missing for external texture {texture_name}")
            offset64_offset = cursor
            offset64 = struct.unpack_from("<Q", raw, cursor)[0]
            cursor += 8
        else:
            data_offset = cursor
            cursor += disk_size
        width_offset = cursor
        height_offset = cursor + 4
        width, height = struct.unpack_from("<II", raw, cursor)
        cursor += 8
        expected = expected_texture_size(width, height, fmt)
        if expected != element_count:
            raise ValueError(
                f"Mip size mismatch in {texture_name} {width}x{height}: "
                f"{element_count} != {expected}"
            )
        mips.append(MipInfo(
            flags_offset=flags_offset,
            flags=flags,
            element_count=element_count,
            element_count_offset=element_count_offset,
            disk_size=disk_size,
            disk_size_offset=disk_size_offset,
            offset64=offset64,
            offset64_offset=offset64_offset,
            data_offset=data_offset,
            width=width,
            height=height,
            width_offset=width_offset,
            height_offset=height_offset,
        ))
    return TextureInfo(export=export, format_name=fmt, tfc_name=tfc_name, mips=mips)


def range_record_path(backup_dir: Path, action: str) -> Path:
    return backup_dir / f"{action}_ranges.json"


def normalized_file_key(file_path: Path) -> str:
    try:
        resolved = file_path.resolve(strict=False)
    except Exception:
        resolved = file_path
    return os.path.normcase(str(resolved)).lower()


def iter_range_records(backup_root: Path):
    if not backup_root.exists():
        return
    for candidate in backup_root.rglob("*_ranges.json"):
        if "_vanilla" in (part.lower() for part in candidate.parts):
            continue
        yield candidate


def read_range_record(record_path: Path) -> Optional[dict]:
    try:
        value = json.loads(record_path.read_text(encoding="utf-8-sig"))
        return value if isinstance(value, dict) else None
    except Exception:
        return None


def matching_legacy_range_candidates(file_path: Path,
                                     offset: int,
                                     size: int,
                                     backup_root: Path) -> List[Tuple[float, str, bytes]]:
    target_key = normalized_file_key(file_path)
    candidates: List[Tuple[float, str, bytes]] = []
    for candidate_path in iter_range_records(backup_root):
        candidate_record = read_range_record(candidate_path)
        if not candidate_record:
            continue
        try:
            modified = candidate_path.stat().st_mtime
        except OSError:
            modified = 0.0
        for entry in candidate_record.get("ranges", []):
            try:
                entry_target = Path(entry.get("filePath") or entry["tfcPath"])
                if normalized_file_key(entry_target) != target_key:
                    continue
                if int(entry["offset"]) != int(offset) or int(entry["size"]) != int(size):
                    continue
                backup_file = Path(entry["backupFile"])
                data = backup_file.read_bytes()
                if len(data) != int(size):
                    continue
                candidates.append((modified, str(entry.get("patchedSha256") or "").lower(), data))
            except Exception:
                continue
    return candidates


def canonical_range_backup(file_path: Path,
                           offset: int,
                           size: int,
                           vanilla_backup_dir: Path) -> Tuple[Path, bytes]:
    vanilla_backup_dir.mkdir(parents=True, exist_ok=True)
    identity = f"{normalized_file_key(file_path)}|{int(offset)}|{int(size)}"
    backup_file = vanilla_backup_dir / (
        "range_" + hashlib.sha256(identity.encode("utf-8")).hexdigest() + ".bin"
    )
    if backup_file.exists():
        data = backup_file.read_bytes()
        if len(data) != int(size):
            raise ValueError(f"Canonical vanilla backup size mismatch: {backup_file}")
        return backup_file, data

    candidates = matching_legacy_range_candidates(
        file_path, offset, size, vanilla_backup_dir.parent
    )
    if candidates:
        patched_hashes = {patched for _modified, patched, _data in candidates if patched}
        base_candidates = [
            candidate
            for candidate in candidates
            if sha256_bytes(candidate[2]).lower() not in patched_hashes
        ]
        chosen = min(base_candidates or candidates, key=lambda candidate: candidate[0])
        data = chosen[2]
    else:
        data = read_file_range(file_path, offset, size)

    backup_file.write_bytes(data)
    return backup_file, data


def matching_legacy_file_sizes(file_path: Path, backup_root: Path) -> List[Tuple[float, int]]:
    target_key = normalized_file_key(file_path)
    candidates: List[Tuple[float, int]] = []
    for candidate_path in iter_range_records(backup_root):
        candidate_record = read_range_record(candidate_path)
        if not candidate_record:
            continue
        try:
            modified = candidate_path.stat().st_mtime
        except OSError:
            modified = 0.0
        for entry in candidate_record.get("truncates", []):
            try:
                if normalized_file_key(Path(entry["filePath"])) == target_key:
                    candidates.append((modified, int(entry["size"])))
            except Exception:
                continue
    return candidates


def canonical_file_size(file_path: Path, vanilla_backup_dir: Path) -> int:
    vanilla_backup_dir.mkdir(parents=True, exist_ok=True)
    identity = normalized_file_key(file_path)
    metadata_path = vanilla_backup_dir / (
        "size_" + hashlib.sha256(identity.encode("utf-8")).hexdigest() + ".json"
    )
    if metadata_path.exists():
        metadata = json.loads(metadata_path.read_text(encoding="utf-8-sig"))
        saved_size = int(metadata["size"])
        if saved_size < 0:
            raise ValueError(f"Canonical vanilla file size is invalid: {metadata_path}")
        return saved_size

    candidates = matching_legacy_file_sizes(file_path, vanilla_backup_dir.parent)
    saved_size = min(candidates, key=lambda candidate: candidate[0])[1] if candidates else int(file_path.stat().st_size)
    metadata_path.write_text(
        json.dumps({"filePath": str(file_path), "size": saved_size}, indent=2),
        encoding="utf-8",
    )
    return saved_size


def validate_restore_record_inputs(record_path: Path) -> None:
    if not record_path.exists():
        raise FileNotFoundError(f"Custom texture restore record not found: {record_path}")
    record = json.loads(record_path.read_text(encoding="utf-8-sig"))
    ranges = record.get("ranges", [])
    truncates = record.get("truncates", [])
    if not ranges and not truncates:
        raise ValueError(f"Custom texture restore record is empty: {record_path}")

    for entry in ranges:
        target_path = Path(entry.get("filePath") or entry["tfcPath"])
        backup_file = Path(entry["backupFile"])
        expected = int(entry["size"])
        if not target_path.exists():
            raise FileNotFoundError(f"Custom texture target is missing: {target_path}")
        if not backup_file.exists():
            raise FileNotFoundError(f"Custom texture backup is missing: {backup_file}")
        data = backup_file.read_bytes()
        if len(data) != expected:
            raise ValueError(f"Backup range size mismatch: {backup_file}")
        expected_hash = str(entry.get("originalSha256") or "")
        if expected_hash and sha256_bytes(data).lower() != expected_hash.lower():
            raise ValueError(f"Backup range hash mismatch: {backup_file}")

    for entry in truncates:
        target = Path(entry["filePath"])
        if not target.exists():
            raise FileNotFoundError(f"Custom texture target is missing: {target}")
        if int(entry["size"]) < 0:
            raise ValueError(f"Custom texture file-size backup is invalid: {record_path}")


def restore_range_record(record_path: Path,
                         vanilla_backup_dir: Optional[Path] = None,
                         require_record: bool = False) -> int:
    if not record_path.exists():
        if require_record:
            raise FileNotFoundError(f"Custom texture restore record not found: {record_path}")
        return 0

    record = json.loads(record_path.read_text(encoding="utf-8-sig"))
    ranges = record.get("ranges", [])
    truncates = record.get("truncates", [])
    if not ranges and not truncates:
        raise ValueError(f"Custom texture restore record is empty: {record_path}")

    cleanup_files = set()
    prepared_ranges = []
    for entry in ranges:
        target_path = Path(entry.get("filePath") or entry["tfcPath"])
        backup_file = Path(entry["backupFile"])
        offset = int(entry["offset"])
        expected = int(entry["size"])
        if not target_path.exists():
            raise FileNotFoundError(f"Custom texture target is missing: {target_path}")
        if not backup_file.exists():
            raise FileNotFoundError(f"Custom texture backup is missing: {backup_file}")
        data = backup_file.read_bytes()
        if len(data) != expected:
            raise ValueError(f"Backup range size mismatch: {backup_file}")

        original_backup_file = backup_file
        if vanilla_backup_dir is not None:
            backup_file, data = canonical_range_backup(
                target_path, offset, expected, vanilla_backup_dir
            )
            if original_backup_file != backup_file and not entry.get("sharedBackup"):
                cleanup_files.add(original_backup_file)
        expected_hash = str(entry.get("originalSha256") or "")
        if vanilla_backup_dir is None and expected_hash and sha256_bytes(data).lower() != expected_hash.lower():
            raise ValueError(f"Backup range hash mismatch: {backup_file}")
        prepared_ranges.append((target_path, backup_file, offset, expected, data))

    prepared_truncates = []
    for entry in truncates:
        target = Path(entry["filePath"])
        if not target.exists():
            raise FileNotFoundError(f"Custom texture target is missing: {target}")
        size = int(entry["size"])
        if vanilla_backup_dir is not None:
            size = canonical_file_size(target, vanilla_backup_dir)
        prepared_truncates.append((target, size))

    restored = 0
    for target_path, _backup_file, offset, _expected, data in reversed(prepared_ranges):
        with target_path.open("r+b") as fh:
            fh.seek(offset)
            fh.write(data)
        restored += 1

    for target, size in reversed(prepared_truncates):
        with target.open("r+b") as fh:
            fh.truncate(size)
        restored += 1

    truncate_sizes = {
        normalized_file_key(target): size
        for target, size in prepared_truncates
    }
    for target_path, backup_file, offset, expected, expected_data in prepared_ranges:
        truncated_size = truncate_sizes.get(normalized_file_key(target_path))
        if truncated_size is not None and offset + expected > truncated_size:
            continue
        actual = read_file_range(target_path, offset, expected)
        if actual != expected_data:
            raise ValueError(f"Vanilla restore verification failed: {target_path}")
        if sha256_bytes(actual) != sha256_bytes(backup_file.read_bytes()):
            raise ValueError(f"Vanilla restore hash verification failed: {target_path}")
    for target, size in prepared_truncates:
        if target.stat().st_size != size:
            raise ValueError(f"Vanilla file-size verification failed: {target}")

    for backup_file in cleanup_files:
        try:
            backup_file.unlink()
        except FileNotFoundError:
            pass
    record_path.unlink()
    return restored


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_file_range(file_path: Path, offset: int, size: int) -> bytes:
    with file_path.open("rb") as fh:
        fh.seek(offset)
        data = fh.read(size)
    if len(data) != size:
        raise ValueError(f"Could not read file range: {file_path}")
    return data


def record_file_range(file_path: Path,
                      offset: int,
                      size: int,
                      record: dict,
                      seen_ranges: set) -> dict:
    key = (str(file_path).lower(), int(offset), int(size))
    if key in seen_ranges:
        for entry in record["ranges"]:
            existing_path = str(entry.get("filePath") or entry.get("tfcPath") or "").lower()
            if existing_path == key[0] and int(entry["offset"]) == key[1] and int(entry["size"]) == key[2]:
                return entry
        raise ValueError(f"Duplicate backup range could not be found: {file_path}")

    idx = len(record["ranges"])
    vanilla_backup_value = record.get("vanillaBackupDir")
    if vanilla_backup_value:
        backup_file, original = canonical_range_backup(
            file_path, offset, size, Path(vanilla_backup_value)
        )
        shared_backup = True
    else:
        backup_file = Path(record["backupDir"]) / f"range_{idx:04d}.bin"
        original = read_file_range(file_path, offset, size)
        backup_file.write_bytes(original)
        shared_backup = False
    entry = {
        "filePath": str(file_path),
        "offset": int(offset),
        "size": int(size),
        "backupFile": str(backup_file),
        "originalSha256": sha256_bytes(original),
        "sharedBackup": shared_backup,
    }
    record["ranges"].append(entry)
    seen_ranges.add(key)
    return entry


def record_file_size(file_path: Path, record: dict, seen_truncates: set) -> None:
    key = str(file_path).lower()
    if key in seen_truncates:
        return
    vanilla_backup_value = record.get("vanillaBackupDir")
    original_size = (
        canonical_file_size(file_path, Path(vanilla_backup_value))
        if vanilla_backup_value
        else int(file_path.stat().st_size)
    )
    record.setdefault("truncates", []).append({
        "filePath": str(file_path),
        "size": original_size,
    })
    seen_truncates.add(key)


def append_tfc_payload_recorded(tfc_path: Path,
                                payload: bytes,
                                record: dict,
                                seen_truncates: set) -> int:
    tfc_path.parent.mkdir(parents=True, exist_ok=True)
    record_file_size(tfc_path, record, seen_truncates)
    with tfc_path.open("ab") as fh:
        offset = fh.tell()
        fh.write(payload)
    return offset


def write_tfc_payload_in_place(tfc_path: Path,
                               offset: int,
                               disk_size: int,
                               payload: bytes,
                               record: dict,
                               seen_ranges: set) -> None:
    if len(payload) > disk_size:
        raise ValueError(
            f"Encoded texture is too large for in-place TFC patch: "
            f"{len(payload)} > {disk_size}"
        )
    entry = record_file_range(tfc_path, offset, disk_size, record, seen_ranges)
    padded = payload + (b"\x00" * (disk_size - len(payload)))
    with tfc_path.open("r+b") as fh:
        fh.seek(offset)
        fh.write(padded)
    entry["patchedSha256"] = sha256_bytes(padded)


def queue_tfc_disk_size_patch(upk_patches: List[Tuple[int, bytes]],
                              info: TextureInfo,
                              mip: MipInfo,
                              payload_size: int) -> None:
    if payload_size == mip.disk_size:
        return
    upk_patches.append((
        info.export.serial_offset + mip.disk_size_offset,
        struct.pack("<I", payload_size),
    ))


def decompress_rl_chunk_payload(payload: bytes) -> bytes:
    bio = io.BytesIO(payload)
    tag, block_size, _total_comp, total_uncomp = struct.unpack("<IIII", bio.read(16))
    if tag != PACKAGE_FILE_TAG:
        raise ValueError("Invalid compressed UPK chunk tag")

    blocks: List[Tuple[int, int]] = []
    remaining = total_uncomp
    while remaining > 0:
        comp_size, uncomp_size = struct.unpack("<II", bio.read(8))
        blocks.append((comp_size, uncomp_size))
        remaining -= uncomp_size

    out = bytearray()
    for comp_size, uncomp_size in blocks:
        block = zlib.decompress(bio.read(comp_size))
        if len(block) != uncomp_size:
            raise ValueError("Compressed UPK chunk block size mismatch")
        out += block
    if len(out) != total_uncomp:
        raise ValueError("Compressed UPK chunk total size mismatch")
    del block_size
    return bytes(out)


def zlib_compress_best(data: bytes) -> bytes:
    best = None
    strategies = (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED)
    for strategy in strategies:
        for level in (9, 8, 7, 6):
            for mem_level in range(1, 10):
                comp = zlib.compressobj(level, zlib.DEFLATED, zlib.MAX_WBITS, mem_level, strategy)
                out = comp.compress(data) + comp.flush()
                if best is None or len(out) < len(best):
                    best = out
    return best if best is not None else zlib.compress(data, 9)


def compress_upk_chunk_payload_optimized(uncompressed: bytes) -> bytes:
    blocks: List[Tuple[bytes, int]] = []
    total_compressed = 0
    for pos in range(0, len(uncompressed), TFC_BLOCK_SIZE):
        piece = uncompressed[pos:pos + TFC_BLOCK_SIZE]
        comp = zlib_compress_best(piece)
        blocks.append((comp, len(piece)))
        total_compressed += len(comp)

    out = bytearray()
    out += struct.pack("<I", PACKAGE_FILE_TAG)
    out += struct.pack("<i", TFC_BLOCK_SIZE)
    out += struct.pack("<ii", total_compressed, len(uncompressed))
    for comp, uncomp_size in blocks:
        out += struct.pack("<ii", len(comp), uncomp_size)
    for comp, _ in blocks:
        out += comp
    return bytes(out)


def compress_upk_chunk_payload_fast(uncompressed: bytes, level: int = 6) -> bytes:
    blocks: List[Tuple[bytes, int]] = []
    total_compressed = 0
    for pos in range(0, len(uncompressed), TFC_BLOCK_SIZE):
        piece = uncompressed[pos:pos + TFC_BLOCK_SIZE]
        comp = zlib.compress(piece, level)
        blocks.append((comp, len(piece)))
        total_compressed += len(comp)

    out = bytearray()
    out += struct.pack("<I", PACKAGE_FILE_TAG)
    out += struct.pack("<i", TFC_BLOCK_SIZE)
    out += struct.pack("<ii", total_compressed, len(uncompressed))
    for comp, uncomp_size in blocks:
        out += struct.pack("<ii", len(comp), uncomp_size)
    for comp, _ in blocks:
        out += comp
    return bytes(out)


def encrypted_chunks_for(upk_path: Path, keys_path: Optional[Path]):
    provider = upk.DecryptionProvider(str(keys_path)) if keys_path and keys_path.exists() else upk.DecryptionProvider()
    summary, meta, encrypted_data, valid_key = upk.find_valid_key(upk_path, provider)
    plain_header = upk.DecryptionProvider.decrypt_ecb(valid_key, encrypted_data)
    return upk.parse_rl_compressed_chunks(
        plain_header,
        meta.compressed_chunks_offset,
        package_size=upk_path.stat().st_size,
        expected_uncompressed_offset=summary.depends_offset,
    )


def patch_upk_compressed_chunks_in_place(upk_path: Path,
                                         keys_path: Optional[Path],
                                         patches: List[Tuple[int, bytes]],
                                         record: dict,
                                         seen_ranges: set) -> None:
    if not patches:
        return

    chunks = encrypted_chunks_for(upk_path, keys_path)
    grouped: Dict[int, List[Tuple[int, bytes]]] = {}
    for absolute_offset, value in patches:
        owner = None
        for idx, chunk in enumerate(chunks):
            start = chunk.uncompressed_offset
            end = start + chunk.uncompressed_size
            if start <= absolute_offset and absolute_offset + len(value) <= end:
                owner = idx
                break
        if owner is None:
            raise ValueError(f"UPK metadata patch offset is outside compressed chunks: {absolute_offset}")
        grouped.setdefault(owner, []).append((absolute_offset, value))

    for idx, chunk_patches in grouped.items():
        chunk = chunks[idx]
        with upk_path.open("rb") as fh:
            fh.seek(chunk.compressed_offset)
            original_payload = fh.read(chunk.compressed_size)
        if len(original_payload) != chunk.compressed_size:
            raise ValueError(f"Could not read compressed UPK chunk: {upk_path}")

        plain = bytearray(decompress_rl_chunk_payload(original_payload))
        for absolute_offset, value in chunk_patches:
            local = absolute_offset - chunk.uncompressed_offset
            plain[local:local + len(value)] = value

        plain_bytes = bytes(plain)
        new_payload = compress_upk_chunk_payload_fast(plain_bytes, level=6)
        if len(new_payload) > chunk.compressed_size:
            new_payload = compress_upk_chunk_payload_fast(plain_bytes, level=9)
        if len(new_payload) > chunk.compressed_size:
            new_payload = compress_upk_chunk_payload_optimized(plain_bytes)
        if len(new_payload) > chunk.compressed_size:
            raise ValueError(
                f"Patched UPK chunk grew too much: {len(new_payload)} > {chunk.compressed_size}"
            )

        entry = record_file_range(upk_path, chunk.compressed_offset, chunk.compressed_size, record, seen_ranges)
        padded = new_payload + (b"\x00" * (chunk.compressed_size - len(new_payload)))
        with upk_path.open("r+b") as fh:
            fh.seek(chunk.compressed_offset)
            fh.write(padded)
        entry["patchedSha256"] = sha256_bytes(padded)


def replace_upk_with_rebuilt_package(upk_path: Path,
                                     source_path: Path,
                                     package,
                                     provider,
                                     patches: List[Tuple[int, bytes]],
                                     record: dict,
                                     seen_ranges: set,
                                     seen_truncates: set,
    work_dir: Path) -> None:
    if provider is None:
        raise ValueError("Patched UPK package cannot be rebuilt safely")

    modified = bytearray(package.file_bytes)
    for absolute_offset, value in patches:
        if absolute_offset < 0 or absolute_offset + len(value) > len(modified):
            raise ValueError(f"UPK metadata patch offset is outside package bounds: {absolute_offset}")
        modified[absolute_offset:absolute_offset + len(value)] = value

    rebuilt = upk.build_reencrypted_package(
        source_path,
        bytes(modified),
        provider,
        work_dir / f"{source_path.stem}_rocketswap_rebuilt.upk",
    )
    rebuilt_bytes = rebuilt.read_bytes()
    record_file_size(upk_path, record, seen_truncates)
    entry = record_file_range(upk_path, 0, upk_path.stat().st_size, record, seen_ranges)
    upk_path.write_bytes(rebuilt_bytes)
    entry["patchedSha256"] = sha256_bytes(upk_path.read_bytes())


def patch_upk_compressed_chunks(upk_path: Path,
                                source_path: Path,
                                package,
                                provider,
                                keys_path: Optional[Path],
                                patches: List[Tuple[int, bytes]],
                                record: dict,
                                seen_ranges: set,
                                seen_truncates: set,
                                work_dir: Path) -> None:
    del keys_path
    if not patches:
        return

    # Always rebuild after metadata or inline-texture edits. Writing a shorter
    # compressed stream into the previous allocation leaves a padded tail that
    # newer Rocket League loaders reject even though zlib can inflate it.
    replace_upk_with_rebuilt_package(
        upk_path, source_path, package, provider, patches,
        record, seen_ranges, seen_truncates, work_dir
    )


def resolve_with_optional_keys(input_path: Path, work_dir: Path, keys_path: Optional[Path]):
    if not keys_path:
        return upk.resolve_input_package(input_path, work_dir, SCRIPT_DIR)
    old_find = getattr(upk, "find_keys_path", None)
    if old_find is None:
        return upk.resolve_input_package(input_path, work_dir, SCRIPT_DIR)

    def forced(_script_dir, _selected_file):
        return keys_path

    upk.find_keys_path = forced
    try:
        return upk.resolve_input_package(input_path, work_dir, SCRIPT_DIR)
    finally:
        upk.find_keys_path = old_find


def build_targets(config: dict) -> Dict[str, Tuple[Path, str, str]]:
    body_id = int_value(config.get("bodyId"), -1)
    target = BODY_TARGETS.get(body_id)
    if not target:
        raise ValueError(f"Unsupported custom decal body id: {body_id}")

    out: Dict[str, Tuple[Path, str, str]] = {}
    diffuse_path = config.get("diffusePath") or config.get("skinPath") or ""
    skin_path = config.get("maskPath") or config.get("skinPath") or config.get("diffusePath") or ""
    # A No-Decal install must touch only the body's dedicated BlankSkin export.
    # Body diffuse/chassis exports are shared underneath named decals; changing
    # those made every Fennec decal inherit the custom artwork.  Named decal
    # packages remain completely independent when only BlankSkin is replaced.
    if config.get("blankSkinOnly"):
        images = {"Skin": skin_path or diffuse_path}
    else:
        images = {
            "Diffuse": diffuse_path,
            "Skin": skin_path,
            "Chassis.Diffuse": config.get("chassisDiffusePath") or "",
        }

    for role, image_path in images.items():
        if not image_path:
            continue
        texture = target["textures"].get(role)
        if not texture:
            continue
        p = Path(image_path)
        if p.exists() and p.is_file():
            out[role] = (p, texture[0], texture[1])

    if not out and not config.get("skinPackageTexturePath"):
        raise ValueError("The decal pack has no usable texture images")
    return out


def existing_image_path(value: object) -> Optional[Path]:
    p = Path(str(value or ""))
    return p if p.exists() and p.is_file() else None


def item_package_name(config: dict, item_id_key: str) -> str:
    package_name = str(config.get("packageName") or config.get("assetPackage") or "").strip()
    if package_name:
        return package_name

    item_id = int_value(config.get(item_id_key), 0)
    if item_id <= 0:
        return ""

    items_path = Path(config.get("itemsPath") or (SCRIPT_DIR / "items.json"))
    item = load_item_by_id(items_path, item_id)
    if item:
        return str(item.get("AssetPackage") or "").strip()
    return ""


def ranked_texture_names(package, mode: str) -> List[str]:
    candidates: List[Tuple[int, int, str]] = []
    role = mode.lower()
    is_normal = role.endswith("_normal")
    is_rgb = role.endswith("_rgb")
    is_body_skin = role in ("body_skin", "skin")
    is_wheel = role.startswith("wheel")
    is_tire = role.startswith("tire")

    for name in texture_export_names(package):
        low = name.lower()
        if any(term in low for term in ("guide", "gradient", "noise")):
            continue
        if "blank" in low and not is_body_skin:
            continue
        if not is_normal and not is_rgb and any(term in low for term in ("normal", "_n", "rgb", "mask")):
            continue
        if is_normal and not ("normal" in low or low.endswith("_n") or "_n_" in low):
            continue
        if is_normal and any(term in low for term in ("rgb", "mask")):
            continue
        if is_rgb and not ("rgb" in low or "mask" in low):
            continue
        if is_rgb and any(term in low for term in ("normal", "_n")):
            continue

        score = 0
        if is_normal:
            if "normal" in low:
                score += 110
            if low.endswith("_n") or "_n_" in low:
                score += 100
        elif is_rgb:
            if "rgb" in low:
                score += 110
            if "mask" in low:
                score += 75
        else:
            if low.endswith("_d") or "_d_" in low or "diffuse" in low:
                score += 100
            if "basecolor" in low or "paintable" in low:
                score += 80

        if is_body_skin:
            if "chassis" in low or "tire" in low or "wheel" in low or "rim" in low:
                continue
            if "blankskin" in low:
                score += 160
            if "skin" in low:
                score += 130
            if "body" in low:
                score += 45
        elif mode == "body":
            if "chassis" in low or "tire" in low or "wheel" in low or "rim" in low:
                continue
            if "body" in low:
                score += 70
            if "skin" in low or "decal" in low:
                score += 25
        elif mode == "chassis":
            if "chassis" in low:
                score += 120
            else:
                continue
        elif is_wheel:
            if "tire" in low or "tyre" in low:
                continue
            if "wheel" in low:
                score += 90
            if "rim" in low:
                score += 85
        elif is_tire:
            if "tire" in low or "tyre" in low:
                score += 120
            else:
                continue

        if score <= 0:
            continue

        try:
            info = parse_texture(package, name)
            top = info.mips[0]
            candidates.append((score, top.width * top.height, name))
        except Exception:
            continue

    candidates.sort(reverse=True)
    return [name for _score, _area, name in candidates]


def build_custom_body_jobs(config: dict,
                           cooked_dir: Path,
                           work_dir: Path,
                           keys_path: Optional[Path]) -> Tuple[Path, List[Tuple[Path, str, str]], str]:
    body_id = int_value(config.get("bodyId"), 23)
    explicit_package_name = str(config.get("packageName") or config.get("assetPackage") or "").strip()
    target = None if explicit_package_name else BODY_TARGETS.get(body_id)
    diffuse = existing_image_path(config.get("diffusePath") or config.get("skinPath"))
    skin = existing_image_path(config.get("skinPath") or config.get("diffusePath"))
    chassis = existing_image_path(config.get("chassisDiffusePath"))
    label = str(config.get("carBody") or (target.get("label") if target else f"Body ID {body_id}"))

    if target:
        jobs: List[Tuple[Path, str, str]] = []
        if diffuse:
            texture = target["textures"].get("Diffuse")
            if texture:
                jobs.append((diffuse, texture[0], texture[1]))
        if skin:
            texture = target["textures"].get("Skin")
            if texture:
                jobs.append((skin, texture[0], texture[1]))
        if chassis:
            texture = target["textures"].get("Chassis.Diffuse")
            if texture:
                jobs.append((chassis, texture[0], texture[1]))
        if not jobs:
            raise ValueError("Custom body pack has no usable texture images")
        return cooked_dir / target["upk"], jobs, label

    package_name = item_package_name(config, "bodyId")
    if not package_name:
        raise ValueError(f"Unsupported custom body id: {body_id}")

    package_path = cooked_dir / package_name
    if not package_path.exists():
        raise ValueError(f"Body package not found: {package_path}")

    explicit_jobs = []
    raw_texture_targets = config.get("textureTargets")
    if isinstance(raw_texture_targets, list):
        for target_config in raw_texture_targets:
            if not isinstance(target_config, dict):
                continue

            texture_name = str(target_config.get("textureName") or "").strip()
            if not texture_name:
                continue

            expected_format = str(target_config.get("format") or "auto").strip() or "auto"
            solid_color = str(target_config.get("colorHex") or target_config.get("solidColorHex") or "").strip()
            image = existing_image_path(target_config.get("imagePath") or target_config.get("path"))
            if solid_color:
                explicit_jobs.append((None, texture_name, expected_format, solid_color))
            elif image:
                explicit_jobs.append((image, texture_name, expected_format))

    if explicit_jobs:
        return package_path, explicit_jobs, label

    _decrypted_path, package, _provider, _keys, _was_encrypted = resolve_with_optional_keys(
        package_path, work_dir, keys_path
    )
    jobs = []
    if diffuse:
        for texture_name in ranked_texture_names(package, "body")[:1]:
            jobs.append((diffuse, texture_name, "auto"))
    if skin:
        for texture_name in ranked_texture_names(package, "body_skin")[:1]:
            if not any(existing[1] == texture_name for existing in jobs):
                jobs.append((skin, texture_name, "auto"))
    if chassis:
        for texture_name in ranked_texture_names(package, "chassis")[:1]:
            jobs.append((chassis, texture_name, "auto"))

    if not jobs:
        raise ValueError(f"No patchable body texture found in {package_name}")
    return package_path, jobs, label


def build_custom_wheel_jobs(config: dict,
                            cooked_dir: Path,
                            work_dir: Path,
                            keys_path: Optional[Path]) -> Tuple[Path, List[Tuple[Path, str, str]], str]:
    wheel_id = int_value(config.get("wheelId"), 0)
    package_name = item_package_name(config, "wheelId") or DEFAULT_WHEEL_PACKAGE
    package_path = cooked_dir / package_name
    if not package_path.exists():
        raise ValueError(f"Wheel package not found: {package_path}")

    rim = existing_image_path(config.get("rimPath") or config.get("diffusePath"))
    diffuse = existing_image_path(config.get("diffusePath") or config.get("rimPath"))
    rim_normal = existing_image_path(config.get("rimNormalPath"))
    rim_rgb = existing_image_path(config.get("rimRgbPath"))
    tire = existing_image_path(config.get("tirePath"))
    tire_normal = existing_image_path(config.get("tireNormalPath"))
    tire_rgb = existing_image_path(config.get("tireRgbPath"))
    image = rim or diffuse
    if not any((image, rim_normal, rim_rgb, tire, tire_normal, tire_rgb)):
        raise ValueError("Custom wheel pack has no usable texture images")

    _decrypted_path, package, _provider, _keys, _was_encrypted = resolve_with_optional_keys(
        package_path, work_dir, keys_path
    )
    jobs: List[Tuple[Path, str, str]] = []

    def add_ranked_job(image_path: Optional[Path], texture_mode: str) -> None:
        if not image_path:
            return
        for texture_name in ranked_texture_names(package, texture_mode)[:1]:
            jobs.append((image_path, texture_name, "auto"))

    if image:
        add_ranked_job(image, "wheel")
    add_ranked_job(rim_rgb, "wheel_rgb")
    add_ranked_job(rim_normal, "wheel_normal")
    add_ranked_job(tire, "tire")
    add_ranked_job(tire_rgb, "tire_rgb")
    add_ranked_job(tire_normal, "tire_normal")

    if not jobs:
        raise ValueError(f"No patchable wheel texture found in {package_name}")

    label = str(config.get("wheelName") or ("Default Wheels" if wheel_id <= 0 else f"Wheel ID {wheel_id}"))
    return package_path, jobs, label


def load_item_by_id(items_path: Path, item_id: int) -> Optional[dict]:
    if not items_path.exists():
        return None

    data = json.loads(items_path.read_text(encoding="utf-8-sig"))
    if isinstance(data, dict):
        if isinstance(data.get("Items"), list):
            items = data["Items"]
        elif isinstance(data.get("Products"), list):
            items = data["Products"]
        elif isinstance(data.get("items"), list):
            items = data["items"]
        else:
            items = [v for v in data.values() if isinstance(v, dict)]
    elif isinstance(data, list):
        items = data
    else:
        items = []

    for item in items:
        if isinstance(item, dict) and int(item.get("ID", -1)) == item_id:
            return item
    return None


def texture_export_names(package) -> List[str]:
    names: List[str] = []
    for exp in package.exports:
        if clean_name(package.export_class_name(exp)) == "Texture2D":
            names.append(clean_name(package.resolve_name(exp.object_name)))
    return names


def choose_skin_package_texture_names(package) -> List[str]:
    candidates: List[Tuple[int, int, str]] = []
    bad_terms = ("noise", "grad", "curvature", "chassis", "_n", "normal", "pbr", "mask", "guide", "blackalpha")
    for name in texture_export_names(package):
        low = name.lower()
        if any(term in low for term in bad_terms):
            continue
        score = 0
        if "basecolor" in low:
            score += 100
        if "body_paintable" in low or "paintable" in low:
            score += 50
        if "body" in low:
            score += 20
        if "decal" in low or "skin" in low:
            score += 10
        if "_bg" in low or low.endswith("bg") or "background" in low:
            score += 85
        if low.startswith("t_auto"):
            score += 35
        if score <= 0:
            continue
        try:
            info = parse_texture(package, name)
            top = info.mips[0]
            area = top.width * top.height
            if info.format_name == "PF_A8R8G8B8":
                score += 25
            candidates.append((score, area, name))
        except Exception:
            continue

    candidates.sort(reverse=True)
    return [candidates[0][2]] if candidates else []


def choose_skin_package_trim_texture_names(package) -> List[str]:
    candidates: List[Tuple[int, int, str]] = []
    bad_terms = ("guide", "blackalpha", "normal", "_n", "mask")
    for name in texture_export_names(package):
        low = name.lower()
        if any(term in low for term in bad_terms):
            continue
        score = 0
        if "trim" in low:
            score += 100
        if "logo" in low:
            score += 90
        if score <= 0:
            continue
        try:
            info = parse_texture(package, name)
            top = info.mips[0]
            candidates.append((score, top.width * top.height, name))
        except Exception:
            continue

    candidates.sort(reverse=True)
    return [candidates[0][2]] if candidates else []


def build_skin_package_jobs(config: dict,
                            cooked_dir: Path,
                            work_dir: Path,
                            keys_path: Optional[Path]) -> Tuple[Optional[Path], List[Tuple[Path, str, str]]]:
    image_path = Path(config.get("skinPackageTexturePath") or "")
    if not image_path.exists() or not image_path.is_file():
        return None, []

    skin_id = int_value(config.get("skinId"), 0)
    if skin_id <= 0:
        return None, []

    items_path = Path(config.get("itemsPath") or (SCRIPT_DIR / "items.json"))
    item = load_item_by_id(items_path, skin_id)
    if not item:
        raise ValueError(f"SkinID {skin_id} was not found in items.json")

    package_name = item.get("AssetPackage")
    if not package_name:
        raise ValueError(f"SkinID {skin_id} has no AssetPackage in items.json")

    package_path = cooked_dir / package_name
    if not package_path.exists():
        raise ValueError(f"Skin package not found: {package_path}")

    _decrypted_path, package, _provider, _keys, _was_encrypted = resolve_with_optional_keys(
        package_path, work_dir, keys_path
    )
    texture_names = choose_skin_package_texture_names(package)
    jobs = [(image_path, texture_name, "auto") for texture_name in texture_names]

    trim_path = Path(config.get("trimSheetPath") or "")
    if trim_path.exists() and trim_path.is_file():
        for texture_name in choose_skin_package_trim_texture_names(package):
            jobs.append((trim_path, texture_name, "auto"))

    if not jobs:
        raise ValueError(f"No patchable decal texture found in {package_name}")

    return package_path, jobs


def patch_one_upk(upk_path: Path,
                  source_path: Path,
                  cooked_dir: Path,
                  texture_jobs: List[Tuple],
                  work_dir: Path,
                  keys_path: Optional[Path],
                  record: dict,
                  seen_ranges: set,
                  seen_truncates: set,
                  texconv_path: Path,
                  preserve_image_dimensions: bool = False) -> Tuple[int, List[str]]:
    _decrypted_path, package, provider, _keys, _was_encrypted = resolve_with_optional_keys(
        source_path, work_dir, keys_path
    )
    patched_names: List[str] = []
    upk_patches: List[Tuple[int, bytes]] = []

    for job in texture_jobs:
        if len(job) >= 4:
            image_path, texture_name, expected_fmt, solid_color = job[:4]
        else:
            image_path, texture_name, expected_fmt = job[:3]
            solid_color = ""

        info = parse_texture(package, texture_name)
        if expected_fmt not in ("", "auto") and info.format_name != expected_fmt:
            raise ValueError(
                f"{texture_name} format changed: expected {expected_fmt}, found {info.format_name}"
            )
        has_solid_color = bool(str(solid_color or "").strip())
        can_resize_texture = (
            not has_solid_color and
            preserve_image_dimensions and
            info.mips and
            info.mips[0].offset64 is not None
        )
        source_size = image_dimensions(image_path) if can_resize_texture else None
        if preserve_image_dimensions and source_size:
            props, _end = property_map(package, info.export)
            source_width, source_height = source_size
            for prop_name in ("SizeX", "OriginalSizeX"):
                prop = props.get(prop_name)
                if prop and prop.size == 4:
                    upk_patches.append((info.export.serial_offset + prop.value_offset, struct.pack("<i", source_width)))
            for prop_name in ("SizeY", "OriginalSizeY"):
                prop = props.get(prop_name)
                if prop and prop.size == 4:
                    upk_patches.append((info.export.serial_offset + prop.value_offset, struct.pack("<i", source_height)))

        for mip_index, mip in enumerate(info.mips):
            width, height = mip.width, mip.height
            if preserve_image_dimensions and source_size and mip_index == 0:
                width, height = source_size

            if has_solid_color:
                raw_texture = encode_solid_color_mip(str(solid_color), width, height, info.format_name)
            else:
                raw_texture = encode_texture_mip(image_path, width, height, info.format_name, work_dir, texconv_path)
            if len(raw_texture) != mip.element_count:
                if not preserve_image_dimensions:
                    raise ValueError(f"Encoded mip size mismatch for {texture_name}")
                upk_patches.append((info.export.serial_offset + mip.element_count_offset, struct.pack("<I", len(raw_texture))))
                upk_patches.append((info.export.serial_offset + mip.width_offset, struct.pack("<I", width)))
                upk_patches.append((info.export.serial_offset + mip.height_offset, struct.pack("<I", height)))

            if mip.offset64 is None:
                if mip.data_offset is None:
                    raise ValueError(f"Inline mip data is missing for {texture_name}")
                if len(raw_texture) != mip.disk_size:
                    raise ValueError(
                        f"Inline mip size mismatch for {texture_name}: "
                        f"{len(raw_texture)} != {mip.disk_size}"
                    )
                upk_patches.append((info.export.serial_offset + mip.data_offset, raw_texture))
                continue

            tfc_path = cooked_dir / f"{info.tfc_name}.tfc"
            if not tfc_path.exists():
                raise ValueError(f"Texture cache not found: {tfc_path}")

            payload = build_tfc_payload(raw_texture)
            if len(payload) <= mip.disk_size:
                # Keep the streamed mip at its original on-disk slot size (the
                # remainder is zero-filled) and DO NOT shrink BulkDataSizeOnDisk.
                # Rocket League cooks the same Texture2D export into many packages
                # that all point at this one cache slot; if we shrank the size field
                # here it would only be updated in the package we are patching, and
                # every other package would still read the vanilla size against the
                # shrunken data and crash. Preserving the slot size keeps all copies
                # valid at once (this mirrors the RocketSwap reference's TfcCompress,
                # which always fills the slot).
                write_tfc_payload_in_place(tfc_path, mip.offset64, mip.disk_size, payload, record, seen_ranges)
            else:
                new_offset = append_tfc_payload_recorded(tfc_path, payload, record, seen_truncates)
                upk_patches.append((info.export.serial_offset + mip.disk_size_offset, struct.pack("<I", len(payload))))
                upk_patches.append((info.export.serial_offset + int(mip.offset64_offset), struct.pack("<Q", int(new_offset))))

        patched_names.append(texture_name)

    patch_upk_compressed_chunks(
        upk_path, source_path, package, provider, keys_path, upk_patches,
        record, seen_ranges, seen_truncates, work_dir
    )
    return len(patched_names), patched_names


def patch_textures_tfc_in_place(upk_path: Path,
                                cooked_dir: Path,
                                texture_jobs: List[Tuple],
                                work_dir: Path,
                                keys_path: Optional[Path],
                                record: dict,
                                seen_ranges: set,
                                texconv_path: Path) -> Tuple[int, List[str]]:
    """Replace streamed (TFC) texture mips in place WITHOUT rewriting the .upk.

    This mirrors the custom-ball path: every streamed mip is overwritten inside
    its original texture-cache slot, zero-filled back to the vanilla slot size so
    the package's untouched BulkDataSizeOnDisk/offset stay valid. The owning
    package is never re-serialized, which is what keeps launch-critical packages
    such as Startup.upk loadable (the full compressed-chunk rewrite produced a
    package Rocket League rejected at load, crashing the game). The smallest,
    inline mips are left vanilla on purpose. Raises if a mip cannot fit its slot
    (so the caller rolls back cleanly instead of corrupting the cache)."""
    _decrypted_path, package, _provider, _keys, _was_encrypted = resolve_with_optional_keys(
        upk_path, work_dir, keys_path
    )
    patched_names: List[str] = []
    skipped: List[str] = []
    for job in texture_jobs:
        image_path, texture_name, expected_fmt = job[0], job[1], job[2]
        info = parse_texture(package, texture_name)
        if expected_fmt not in ("", "auto") and info.format_name != expected_fmt:
            raise ValueError(
                f"{texture_name} format changed: expected {expected_fmt}, found {info.format_name}"
            )
        wrote_any = False
        for mip in info.mips:
            if mip.offset64 is None:
                continue  # inline mip tail stays vanilla, like the ball path
            tfc_path = cooked_dir / f"{info.tfc_name}.tfc"
            if not tfc_path.exists():
                raise ValueError(f"Texture cache not found: {tfc_path}")
            raw_texture = encode_texture_mip(
                image_path, mip.width, mip.height, info.format_name, work_dir, texconv_path
            )
            if len(raw_texture) != mip.element_count:
                raise ValueError(f"Encoded mip size mismatch for {texture_name}")
            payload = build_tfc_payload(raw_texture)
            if len(payload) > mip.disk_size:
                payload = compress_upk_chunk_payload_optimized(raw_texture)
            if len(payload) > mip.disk_size:
                # This image does not fit the vanilla cache slot. Growing it would
                # mean appending to the .tfc and repointing the package, which
                # requires re-serializing the (launch-critical) .upk — the very
                # thing that crashed the game. Leave this mip vanilla instead. Some
                # slots (e.g. a body's near-empty BlankSkin) are tiny by design; the
                # body diffuse still carries the decal.
                skipped.append(f"{texture_name}@{mip.width}x{mip.height}")
                continue
            write_tfc_payload_in_place(
                tfc_path, mip.offset64, mip.disk_size, payload, record, seen_ranges
            )
            wrote_any = True
        if wrote_any:
            patched_names.append(texture_name)
    if not patched_names:
        raise ValueError(
            "The decal image does not fit any body texture cache slot without "
            "growing the package. Use a flatter/less detailed decal."
        )
    if skipped:
        raise ValueError(
            "This No Decal texture cannot be applied safely: its visible cache "
            "mips do not fit the vanilla slots (" + ", ".join(skipped) + "). "
            "RocketSwap refused to rewrite Startup.upk because that crashes the game."
        )
    return len(patched_names), patched_names


def compress_boost_chunk(payload: bytes) -> bytes:
    block_size = 262144
    blocks = [zlib.compress(payload[i:i + block_size], 9)
              for i in range(0, len(payload), block_size)]
    out = bytearray(struct.pack("<Iiii", PACKAGE_FILE_TAG, block_size,
                                sum(map(len, blocks)), len(payload)))
    for index, block in enumerate(blocks):
        out += struct.pack("<ii", len(block), min(block_size, len(payload) - index * block_size))
    for block in blocks:
        out += block
    return bytes(out)


def read_boost_chunk0(raw: bytes) -> bytes:
    offset = BOOST_CHUNK0_OFFSET
    if len(raw) < offset + 16:
        raise ValueError("GFX_Hud_SF.upk is truncated")
    magic, block_size, _compressed_total, uncompressed_total = struct.unpack_from("<Iiii", raw, offset)
    if magic != PACKAGE_FILE_TAG or block_size <= 0 or uncompressed_total <= 0:
        raise ValueError("GFX_Hud_SF.upk has an unsupported chunk layout")
    block_count = (uncompressed_total + block_size - 1) // block_size
    table = offset + 16
    data_offset = table + block_count * 8
    output = bytearray()
    cursor = data_offset
    for index in range(block_count):
        compressed_size, expected_size = struct.unpack_from("<ii", raw, table + index * 8)
        output += zlib.decompress(raw[cursor:cursor + compressed_size])
        cursor += compressed_size
        if len(output) > uncompressed_total or expected_size <= 0:
            raise ValueError("GFX_Hud_SF.upk has invalid chunk metadata")
    if len(output) != uncompressed_total:
        raise ValueError("GFX_Hud_SF.upk chunk decompressed to the wrong size")
    return bytes(output)


def patch_tinted_item_package(upk_path: Path,
                              cooked_dir: Path,
                              texture_targets: List[dict],
                              work_dir: Path,
                              keys_path: Optional[Path],
                              record: dict,
                              seen_ranges: set,
                              seen_truncates: set,
                              texconv_path: Path) -> Tuple[int, List[str]]:
    source_path = upk_path
    _decrypted_path, package, provider, _keys, _was_encrypted = resolve_with_optional_keys(
        source_path, work_dir, keys_path
    )
    upk_patches: List[Tuple[int, bytes]] = []
    patched_names: List[str] = []
    target_errors: List[str] = []

    for target in texture_targets:
        texture_name = str(target.get("textureName") or "").strip()
        color_hex = str(target.get("tintColorHex") or target.get("colorHex") or "").strip()
        expected_format = str(target.get("format") or "auto").strip() or "auto"
        if not texture_name or not color_hex:
            continue
        try:
            info = parse_texture(package, texture_name)
            if expected_format not in ("", "auto") and info.format_name != expected_format:
                raise ValueError(
                    f"{texture_name} format changed: expected {expected_format}, found {info.format_name}"
                )

            for mip in info.mips:
                if mip.offset64 is None:
                    if mip.data_offset is None:
                        raise ValueError(f"Inline mip data is missing for {texture_name}")
                    object_data = package.object_data(info.export)
                    raw_texture = bytes(object_data[mip.data_offset:mip.data_offset + mip.disk_size])
                    if len(raw_texture) != mip.element_count:
                        raise ValueError(f"Inline mip size mismatch for {texture_name}")
                    tinted = tint_texture_mip_with_tools(
                        raw_texture,
                        info.format_name,
                        mip.width,
                        mip.height,
                        color_hex,
                        work_dir,
                        texconv_path,
                    )
                    upk_patches.append((info.export.serial_offset + mip.data_offset, tinted))
                    continue

                tfc_path = cooked_dir / f"{info.tfc_name}.tfc"
                if not tfc_path.exists():
                    raise ValueError(f"Texture cache not found: {tfc_path}")
                payload = read_file_range(tfc_path, mip.offset64, mip.disk_size)
                raw_texture = decompress_rl_chunk_payload(payload)
                if len(raw_texture) != mip.element_count:
                    raise ValueError(f"Texture cache mip size mismatch for {texture_name}")
                tinted = tint_texture_mip_with_tools(
                    raw_texture,
                    info.format_name,
                    mip.width,
                    mip.height,
                    color_hex,
                    work_dir,
                    texconv_path,
                )
                new_payload = build_tfc_payload(tinted)
                if len(new_payload) > mip.disk_size:
                    new_payload = compress_upk_chunk_payload_optimized(tinted)
                if len(new_payload) > mip.disk_size:
                    raise ValueError(
                        f"Tinted texture does not fit its original cache range: "
                        f"{texture_name} ({len(new_payload)} > {mip.disk_size})"
                    )
                write_tfc_payload_in_place(
                    tfc_path, mip.offset64, mip.disk_size, new_payload, record, seen_ranges
                )
                queue_tfc_disk_size_patch(upk_patches, info, mip, len(new_payload))
            patched_names.append(texture_name)
        except Exception as exc:
            target_errors.append(f"{texture_name}: {exc}")
            continue

    if not patched_names:
        details = "; ".join(target_errors)
        raise ValueError(
            "No usable item paint texture targets were found"
            + (f": {details}" if details else "")
        )
    patch_upk_compressed_chunks(
        upk_path, source_path, package, provider, keys_path, upk_patches,
        record, seen_ranges, seen_truncates, work_dir,
    )
    return len(patched_names), patched_names


def rollback_record(record_path: Path, record: dict) -> None:
    if record.get("ranges") or record.get("truncates"):
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    vanilla_value = record.get("vanillaBackupDir")
    restore_range_record(
        record_path,
        Path(vanilla_value) if vanilla_value else None,
    )


def common_paths(config: dict) -> Tuple[Path, Path, Path, Optional[Path], Path]:
    cooked_dir = Path(config["cookedDir"])
    backup_dir = Path(config["backupDir"])
    work_dir = Path(config["workDir"])
    keys_path = Path(config["keysPath"]) if config.get("keysPath") else None
    texconv_path = Path(config.get("texconvPath") or (SCRIPT_DIR / "texconv.exe"))
    backup_dir.mkdir(parents=True, exist_ok=True)
    work_dir.mkdir(parents=True, exist_ok=True)
    return cooked_dir, backup_dir, work_dir, keys_path, texconv_path


def configured_vanilla_backup_dir(config: dict) -> Optional[Path]:
    value = config.get("vanillaBackupDir")
    if not value:
        return None
    path = Path(value)
    path.mkdir(parents=True, exist_ok=True)
    return path


def new_range_record(backup_dir: Path, config: dict) -> dict:
    record = {
        "schemaVersion": 2,
        "backupDir": str(backup_dir),
        "ranges": [],
        "truncates": [],
    }
    vanilla_backup_dir = configured_vanilla_backup_dir(config)
    if vanilla_backup_dir is not None:
        record["vanillaBackupDir"] = str(vanilla_backup_dir)
    return record


def restore_config_record(config: dict, backup_dir: Path, action: str, label: str) -> int:
    record_path = range_record_path(backup_dir, action)
    if not record_path.exists():
        if (backup_dir / "active-pack.txt").exists():
            return result(False, f"{label} restore data is missing. Original textures cannot be verified. Verify game files in your launcher before clearing this pack.")
        # Older builds could leave active-pack.txt behind after their range
        # record was removed. There is nothing left that can be restored, so
        # clear that stale applied state instead of preventing Revert/Remove.
        return result(
            True,
            f"{label} had no remaining restore data; cleared the stale applied state.",
            restored=0,
        )
    try:
        restored = restore_range_record(
            record_path,
            configured_vanilla_backup_dir(config),
            require_record=True,
        )
    except Exception as exc:
        return result(False, f"{label} restore failed: {exc}")
    if restored <= 0:
        return result(False, f"{label} restore failed: no texture ranges were restored")
    return result(True, f"{label} restored ({restored} texture ranges).")


def restore_records(config: dict) -> int:
    raw_paths = config.get("recordPaths") or []
    paths: List[Path] = []
    seen = set()
    for value in raw_paths:
        path = Path(str(value))
        key = normalized_file_key(path)
        if key in seen:
            continue
        seen.add(key)
        paths.append(path)
    paths.sort(key=lambda path: path.stat().st_mtime if path.exists() else 0.0, reverse=True)

    if not paths:
        return result(True, "No pending custom texture restore records were found.", restored=0)

    vanilla_backup_dir = configured_vanilla_backup_dir(config)
    restored = 0
    try:
        for path in paths:
            validate_restore_record_inputs(path)
        for path in paths:
            restored += restore_range_record(
                path,
                vanilla_backup_dir,
                require_record=True,
            )
    except Exception as exc:
        return result(False, f"Custom texture recovery failed: {exc}", restored=restored)
    if restored <= 0:
        return result(False, "Custom texture recovery did not restore any ranges", restored=0)
    return result(True, f"Custom texture recovery restored {restored} range(s).", restored=restored)


def apply_item_paint(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "item_paint")
    vanilla_backup_dir = configured_vanilla_backup_dir(config)
    restore_range_record(record_path, vanilla_backup_dir)
    if config.get("restoreLegacyBodyPaint"):
        restore_range_record(range_record_path(backup_dir, "custom_body"), vanilla_backup_dir)

    package_name = Path(str(config.get("packageName") or "").strip()).name
    if not package_name:
        return result(False, "Item paint package name is missing")
    package_path = cooked_dir / package_name
    if not package_path.exists():
        return result(False, f"Item paint package not found: {package_path}")
    texture_targets = [row for row in (config.get("textureTargets") or []) if isinstance(row, dict)]
    if not texture_targets:
        return result(False, "Item paint texture targets are missing")

    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    try:
        count, names = patch_tinted_item_package(
            package_path, cooked_dir, texture_targets, work_dir, keys_path,
            record, seen_ranges, seen_truncates, texconv_path,
        )
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))
    return result(True, f"Item texture paint applied ({count} texture target(s)).", textures=names)


def restore_item_paint(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    record_paths = [range_record_path(backup_dir, "item_paint")]
    legacy_path = range_record_path(backup_dir, "custom_body")
    if config.get("restoreLegacyBodyPaint") and legacy_path.exists():
        record_paths.append(legacy_path)
    existing_paths = [path for path in record_paths if path.exists()]
    if not existing_paths:
        return result(False, "Item texture paint restore failed: no restore record was found")
    vanilla_backup_dir = configured_vanilla_backup_dir(config)
    restored = 0
    try:
        for path in sorted(existing_paths, key=lambda value: value.stat().st_mtime, reverse=True):
            restored += restore_range_record(path, vanilla_backup_dir, require_record=True)
    except Exception as exc:
        return result(False, f"Item texture paint restore failed: {exc}")
    return result(True, f"Item texture paint restored ({restored} texture ranges).")


def apply_decal(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "custom_decal")
    restore_range_record(record_path, configured_vanilla_backup_dir(config))

    raw_targets = config.get("decalTargets") or config.get("targets")
    if isinstance(raw_targets, list) and raw_targets:
        target_configs = []
        for target in raw_targets:
            if not isinstance(target, dict):
                continue
            merged = dict(config)
            merged.pop("decalTargets", None)
            merged.pop("targets", None)
            merged.update(target)
            target_configs.append(merged)
    else:
        target_configs = [config]

    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    count = 0
    names: List[str] = []
    patched_bodies: List[str] = []
    try:
        for target_config in target_configs:
            body_id = int_value(target_config.get("bodyId"), -1)
            target_meta = BODY_TARGETS.get(body_id)
            body_label = target_config.get("carBody") or (target_meta.get("label") if target_meta else "Universal Decal") or str(body_id)
            dynamic_package_path = None
            if target_meta:
                jobs = list(build_targets(target_config).values())
            else:
                try:
                    dynamic_package_path, jobs, dynamic_label = build_custom_body_jobs(
                        target_config, cooked_dir, work_dir, keys_path
                    )
                    if not target_config.get("carBody"):
                        body_label = dynamic_label
                except Exception:
                    jobs = []
            if not jobs and not target_config.get("skinPackageTexturePath"):
                raise ValueError(f"Unsupported custom decal body id: {body_id}")

            patched_skin_package = False
            skin_package_error = None
            if target_config.get("skinPackageTexturePath") and int_value(target_config.get("skinId"), 0) > 0:
                try:
                    skin_package_path, skin_jobs = build_skin_package_jobs(target_config, cooked_dir, work_dir, keys_path)
                    if skin_package_path and skin_jobs:
                        skin_count, skin_names = patch_one_upk(
                            skin_package_path, skin_package_path, cooked_dir, skin_jobs,
                            work_dir, keys_path, record, seen_ranges, seen_truncates, texconv_path
                        )
                        count += skin_count
                        names.extend(f"{body_label}:{name}" for name in skin_names)
                        patched_skin_package = True
                except Exception as exc:
                    skin_package_error = exc
                    if not jobs:
                        raise

            if jobs and not patched_skin_package:
                upk_path = dynamic_package_path if dynamic_package_path else cooked_dir / target_meta["upk"]
                if not upk_path.exists():
                    return result(False, f"Target UPK not found: {upk_path}")
                if skin_package_error:
                    log(f"Skin package patch unavailable; using body texture fallback: {skin_package_error}")

                # Startup.upk is launch-critical and Rocket League rejects a
                # fully rebuilt copy even when its structure parses correctly.
                # Only overwrite payloads that fit their existing TFC slots;
                # never append/repoint and never rewrite the owning package.
                # Never rebuild a live body package here. Rocket League rejects
                # the generic reconstructed name table. Detailed BlankSkin work
                # is handled by RocketSwap.Textures' surgical chunk writer.
                body_count, body_names = patch_textures_tfc_in_place(
                    upk_path, cooked_dir, jobs, work_dir, keys_path,
                    record, seen_ranges, texconv_path
                )
                count += body_count
                names.extend(f"{body_label}:{name}" for name in body_names)

            if body_label not in patched_bodies:
                patched_bodies.append(body_label)

        if count == 0:
            raise ValueError("The decal pack has no usable texture images")

        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))

    body = config.get("carBody") or " ".join(patched_bodies) or str(config.get("bodyId"))
    return result(True, f"Custom decal applied to {body} textures ({count} textures).", textures=names)


def restore_decals(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    return restore_config_record(config, backup_dir, "custom_decal", "Custom decals")


def _critical_package_errors(findings) -> List[str]:
    # Decrypted Rocket League packages retain the encrypted header-size value.
    # The stock Fennec package therefore reports this one condition unchanged.
    return [
        message for severity, message in findings
        if severity == "ERROR" and " is before total_header_size " not in message
    ]


def _import_one_donor_object(target, donor, donor_index: int,
                             donor_package_name: str):
    names = [upk.NameEntry(index=item.index, name=item.name, flags=item.flags)
             for item in target.names]
    imports = [
        upk.ImportEntry(
            table_index=number,
            class_package=upk.FNameRef(item.class_package.name_index,
                                       item.class_package.instance_number),
            class_name=upk.FNameRef(item.class_name.name_index,
                                    item.class_name.instance_number),
            outer_index=item.outer_index,
            object_name=upk.FNameRef(item.object_name.name_index,
                                     item.object_name.instance_number),
        )
        for number, item in enumerate(target.imports)
    ]
    existing_paths = upk._collect_existing_import_paths(target)
    donor_cache: Dict[int, int] = {}

    def append_import(class_package: str, class_name: str,
                      outer_index: int, object_name: str) -> int:
        imports.append(upk.ImportEntry(
            table_index=len(imports),
            class_package=upk._ensure_name_entry(names, class_package),
            class_name=upk._ensure_name_entry(names, class_name),
            outer_index=outer_index,
            object_name=upk._ensure_name_entry(names, object_name),
        ))
        return -len(imports)

    donor_root = existing_paths.get(donor_package_name)
    if donor_root is None:
        donor_root = append_import("Core", "Package", 0, donor_package_name)
        existing_paths[donor_package_name] = donor_root

    def ensure(index: int) -> int:
        if index in donor_cache:
            return donor_cache[index]
        if index <= 0:
            raise ValueError("The decal material has an unsupported external outer")
        obj = donor.exports[index - 1]
        donor_path = donor.resolve_object_path(index)
        scoped_path = f"{donor_package_name}.{donor_path}"
        existing = existing_paths.get(scoped_path)
        if existing is not None:
            donor_cache[index] = existing
            return existing
        outer = ensure(obj.outer_index) if obj.outer_index > 0 else donor_root
        class_package, class_name = upk._class_package_and_name_for_ref(
            donor, obj.class_index
        )
        imported = append_import(
            class_package, class_name, outer,
            donor.resolve_name(obj.object_name),
        )
        donor_cache[index] = imported
        existing_paths[scoped_path] = imported
        return imported

    imported_index = ensure(donor_index)
    rebuilt = upk.parse_decrypted_package_bytes(
        target.file_path, upk._replace_header_tables(target, names, imports)
    )
    return rebuilt, imported_index


def apply_fennec_none_decal_material(config: dict) -> int:
    return result(False, "Shared-body No Decal routing is disabled; use the isolated material route.")


def restore_fennec_none_decal_material(config: dict) -> int:
    cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    live = cooked_dir / "body_grain_SF.upk"
    vanilla = backup_dir / "body_grain_SF.none-material.vanilla.upk"
    record_path = backup_dir / "fennec_none_material.json"
    if not record_path.is_file():
        return result(True, "Fennec No Decal material was already restored.")
    try:
        record = json.loads(record_path.read_text(encoding="utf-8"))
        if not vanilla.is_file():
            raise ValueError("The Fennec No Decal backup is missing")
        current = sha256_bytes(live.read_bytes()) if live.is_file() else ""
        if current not in (record.get("patchedSha256", ""),
                           record.get("vanillaSha256", "")):
            raise ValueError(
                "Fennec's body package changed after apply; RocketSwap did not overwrite it"
            )
        # Remove only files created by the isolated route, with matching hashes.
        generated = []
        for item in record.get("generatedFiles", []):
            name = item.get("name", "")
            if name not in ("skin_grain_rs00_A_SF.upk", "skin_grain_rs00_A.upk", "RSDecal07.tfc", "RSDecal02.tfc"):
                raise ValueError("Unexpected private decal file in recovery record")
            path = cooked_dir / name
            if path.exists() and sha256_bytes(path.read_bytes()) != item.get("sha256"):
                raise ValueError("A private decal file changed; it was not overwritten")
            generated.append(path)
        import no_decal_isolation
        no_decal_isolation.restore_preload(record)
        shutil.copy2(vanilla, live)
        for path in generated:
            path.unlink(missing_ok=True)
        record_path.unlink(missing_ok=True)
    except Exception as exc:
        return result(False, str(exc))
    return result(True, "Fennec No Decal material restored.")


def apply_body(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "custom_body")
    restore_range_record(record_path, configured_vanilla_backup_dir(config))

    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    try:
        upk_path, jobs, label = build_custom_body_jobs(config, cooked_dir, work_dir, keys_path)
        _count, patched = patch_one_upk(
            upk_path, upk_path, cooked_dir, jobs,
            work_dir, keys_path, record, seen_ranges, seen_truncates, texconv_path
        )
        if not patched:
            raise ValueError("No custom body textures were patched")
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))

    return result(True, f"Custom body applied to {label} textures ({len(patched)} textures).", textures=patched)


def restore_body(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    return restore_config_record(config, backup_dir, "custom_body", "Custom body")


def apply_wheels(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "custom_wheels")
    restore_range_record(record_path, configured_vanilla_backup_dir(config))

    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    try:
        upk_path, jobs, label = build_custom_wheel_jobs(config, cooked_dir, work_dir, keys_path)
        _count, patched = patch_one_upk(
            upk_path, upk_path, cooked_dir, jobs,
            work_dir, keys_path, record, seen_ranges, seen_truncates, texconv_path
        )
        if not patched:
            raise ValueError("No custom wheel textures were patched")
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))

    return result(True, f"Custom wheels applied to {label} textures ({len(patched)} textures).", textures=patched)


def restore_wheels(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    return restore_config_record(config, backup_dir, "custom_wheels", "Custom wheels")


def fit_ball_mip_payload(
    diffuse: Path,
    width: int,
    height: int,
    format_name: str,
    element_count: int,
    disk_size: int,
    work_dir: Path,
    texconv_path: Optional[Path],
) -> bytes:
    """Progressively soften/quantize a ball mip only until it fits the fixed TFC slot."""
    from PIL import Image, ImageFilter

    ladder = [
        (1.0, 0.8, 0),
        (1.0, 1.6, 0),
        (0.5, 0.0, 0),
        (0.5, 0.8, 128),
        (0.5, 1.2, 64),
        (0.25, 0.0, 64),
        (0.25, 0.8, 32),
        (0.125, 0.0, 16),
        (0.0625, 0.0, 8),
    ]
    last_len = 0
    with Image.open(diffuse) as src:
        base = src.convert("RGB")
        for idx, (scale, blur, colors) in enumerate(ladder):
            img = base
            sw = max(4, int(round(width * scale)))
            sh = max(4, int(round(height * scale)))
            if img.size != (sw, sh):
                img = img.resize((sw, sh), Image.Resampling.LANCZOS)
            if blur > 0:
                img = img.filter(ImageFilter.GaussianBlur(radius=blur))
            if colors > 0:
                img = img.quantize(colors=colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).convert("RGB")
            if img.size != (width, height):
                img = img.resize((width, height), Image.Resampling.BILINEAR)
            candidate = work_dir / f"ball_fit_{width}x{height}_{idx}.png"
            img.save(candidate)
            raw_texture = encode_texture_mip(
                candidate, width, height, format_name, work_dir, texconv_path
            )
            if len(raw_texture) != element_count:
                continue
            payload = build_tfc_payload(raw_texture)
            if len(payload) > disk_size and len(payload) <= int(disk_size * 1.05):
                payload = compress_upk_chunk_payload_optimized(raw_texture)
            last_len = len(payload)
            if len(payload) <= disk_size:
                return payload
    raise ValueError(
        "Custom ball image could not be compressed into the "
        f"{width}x{height} cache slot ({last_len} > {disk_size})."
    )


def apply_ball(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, texconv_path = common_paths(config)
    diffuse = Path(config.get("diffusePath") or "")
    if not diffuse.exists():
        return result(False, "Ball pack is missing Diffuse texture")

    record_path = range_record_path(backup_dir, "custom_ball")
    restore_range_record(record_path, configured_vanilla_backup_dir(config))
    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    names: List[str] = []
    try:
        # The large mips are shared through Textures2.tfc, while the small mip tail
        # is embedded separately in the game-info packages. Patching only the TFC
        # makes Unreal cross-fade between the custom and vanilla ball as its LOD
        # changes. Keep all streamed slots fixed-size, then overwrite the inline
        # tail in each known ball owner without changing package metadata.
        source_upk = None
        for upk_name, _texture_name, _fmt in BALL_TARGETS:
            candidate = cooked_dir / upk_name
            if candidate.exists():
                source_upk = candidate
                break
        if source_upk is None:
            raise ValueError("No ball package found to read the ball texture layout")

        _dec, package, _provider, _keys, _was_enc = resolve_with_optional_keys(
            source_upk, work_dir, keys_path
        )
        info = parse_texture(package, BALL_TEXTURE_NAME)
        tfc_path = cooked_dir / f"{info.tfc_name}.tfc"
        if not tfc_path.exists():
            raise ValueError(f"Texture cache not found: {tfc_path}")

        for mip in info.mips:
            if mip.offset64 is None:
                continue
            raw_texture = encode_texture_mip(
                diffuse, mip.width, mip.height, info.format_name, work_dir, texconv_path
            )
            if len(raw_texture) != mip.element_count:
                raise ValueError(
                    f"Encoded ball mip size mismatch at {mip.width}x{mip.height}"
                )
            payload = build_tfc_payload(raw_texture)
            if len(payload) > mip.disk_size and len(payload) <= int(mip.disk_size * 1.05):
                payload = compress_upk_chunk_payload_optimized(raw_texture)
            if len(payload) > mip.disk_size:
                payload = fit_ball_mip_payload(
                    diffuse, mip.width, mip.height, info.format_name,
                    mip.element_count, mip.disk_size, work_dir, texconv_path
                )
            # write_tfc_payload_in_place zero-fills the remainder of the slot, so the
            # on-disk size stays exactly mip.disk_size and every package's untouched
            # metadata remains valid.
            write_tfc_payload_in_place(
                tfc_path, mip.offset64, mip.disk_size, payload, record, seen_ranges
            )
            names.append(f"{info.tfc_name}.tfc@{mip.offset64} ({mip.width}x{mip.height})")

        inline_owners = 0
        encoded_inline_cache: Dict[Tuple[int, int, str], bytes] = {}
        owner_targets = {name.lower(): (name, texture, fmt) for name, texture, fmt in BALL_TARGETS}
        for name in BALL_OWNER_PACKAGES:
            owner_targets.setdefault(name.lower(), (name, BALL_TEXTURE_NAME, "PF_DXT1"))
        source_upk_lower = source_upk.name.lower()
        for upk_name, texture_name, expected_format in owner_targets.values():
            owner_path = cooked_dir / upk_name
            if not owner_path.exists():
                continue
            if upk_name.lower() == source_upk_lower:
                owner_package, owner_encrypted = package, _was_enc
            else:
                _owner_dec, owner_package, _owner_provider, _owner_keys, owner_encrypted = \
                    resolve_with_optional_keys(owner_path, work_dir, keys_path)
            # Optional arena packages may stop carrying this export after a game update.
            # Check exports explicitly; decoding or layout errors still fail the transaction.
            if not any(clean_name(owner_package.resolve_name(exp.object_name)).lower() == texture_name.lower()
                       for exp in owner_package.exports):
                continue
            owner_info = info if (upk_name.lower() == source_upk_lower and texture_name == BALL_TEXTURE_NAME) else parse_texture(owner_package, texture_name)
            if owner_info.format_name != expected_format:
                raise ValueError(
                    f"{upk_name} ball format changed: expected {expected_format}, "
                    f"found {owner_info.format_name}"
                )
            inline_patches: List[Tuple[int, bytes]] = []
            for mip in owner_info.mips:
                if mip.offset64 is not None:
                    continue
                if mip.data_offset is None:
                    raise ValueError(f"Inline ball mip is missing in {upk_name}")
                cache_key = (mip.width, mip.height, owner_info.format_name)
                raw_texture = encoded_inline_cache.get(cache_key)
                if raw_texture is None:
                    raw_texture = encode_texture_mip(
                        diffuse, mip.width, mip.height, owner_info.format_name,
                        work_dir, texconv_path
                    )
                    encoded_inline_cache[cache_key] = raw_texture
                if len(raw_texture) != mip.disk_size:
                    raise ValueError(
                        f"Inline ball mip size mismatch in {upk_name} at "
                        f"{mip.width}x{mip.height}"
                    )
                inline_patches.append((
                    owner_info.export.serial_offset + mip.data_offset,
                    raw_texture,
                ))
                names.append(f"{upk_name}:{mip.width}x{mip.height}")
            if inline_patches:
                if not owner_encrypted:
                    raise ValueError(f"Expected an encrypted ball package: {upk_name}")
                patch_upk_compressed_chunks_in_place(
                    owner_path, keys_path, inline_patches, record, seen_ranges
                )
                inline_owners += 1

        if not names:
            raise ValueError("No streamed ball mips were found to patch")
        if inline_owners == 0:
            raise ValueError("No inline ball mip owners were found to patch")
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))

    return result(True, f"Custom ball applied ({len(names)} cache mips).", textures=names)


def restore_ball(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    return restore_config_record(config, backup_dir, "custom_ball", "Custom ball")


def normalize_gold_rush_hex(value: str) -> str:
    text = str(value or "").strip().lstrip("#")
    if len(text) == 3:
        text = "".join(ch * 2 for ch in text)
    if len(text) != 6 or any(ch not in "0123456789abcdefABCDEF" for ch in text):
        raise ValueError("Alpha Boost color must be a six-digit hex value")
    return "#" + text.upper()


def gold_rush_rgb(value: str) -> Tuple[float, float, float]:
    text = normalize_gold_rush_hex(value)[1:]
    return tuple(int(text[index:index + 2], 16) / 255.0 for index in (0, 2, 4))


def scaled_gold_rush_rgb(rgb: Tuple[float, float, float], intensity: float) -> Tuple[float, float, float]:
    peak = max(rgb)
    if peak <= 0:
        return 0.0, 0.0, 0.0
    return tuple((component / peak) * intensity for component in rgb)


def gold_rush_vector(rgb: Tuple[float, float, float], intensity: float) -> bytes:
    return struct.pack("<fff", *scaled_gold_rush_rgb(rgb, intensity))


def gold_rush_linear(rgb: Tuple[float, float, float], intensity: float, alpha: float) -> bytes:
    return struct.pack("<ffff", *scaled_gold_rush_rgb(rgb, intensity), alpha)


def gold_rush_prop(properties, name: str):
    return next((prop for prop in properties if prop.name == name), None)


def gold_rush_prop_raw(package, export, prop) -> bytes:
    raw = package.object_data(export)
    return raw[prop.value_offset:prop.value_offset + prop.size]


def queue_gold_rush_patch(data: bytes, patches: List[Tuple[int, bytes]], offset: int,
                          payload: bytes, label: str, names: List[str]) -> None:
    if offset < 0 or offset + len(payload) > len(data):
        raise ValueError(f"Alpha Boost color target is outside package bounds: {offset}")
    names.append(label)
    if data[offset:offset + len(payload)] != payload:
        patches.append((offset, payload))


def looks_like_gold_rush_vectors(raw: bytes) -> bool:
    if len(raw) < 220 or struct.unpack_from("<i", raw, 0)[0] < 2:
        return False
    try:
        inner = struct.unpack_from("<ffff", raw, 68)
        outer = struct.unpack_from("<ffff", raw, 204)
    except struct.error:
        return False
    return (abs(inner[3] - 6.0) < 0.01 and abs(outer[3] - 3.0) < 0.01 and
            max(inner[:3]) >= 1.0 and max(outer[:3]) >= 1.0)


def apply_gold_rush_color(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, keys_path, _texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "gold_rush_color")
    vanilla_backup_dir = configured_vanilla_backup_dir(config)
    restore_range_record(record_path, vanilla_backup_dir)

    color_hex = normalize_gold_rush_hex(config.get("colorHex") or "#F7A829")
    package_name = Path(str(config.get("packageName") or "Boost_AlphaReward_SF.upk")).name
    package_path = cooked_dir / package_name
    if not package_path.exists():
        return result(False, f"Alpha Boost package not found: {package_path}")

    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    patches: List[Tuple[int, bytes]] = []
    names: List[str] = []
    try:
        _resolved, package, provider, _keys, encrypted = resolve_with_optional_keys(
            package_path, work_dir, keys_path
        )
        if not encrypted or provider is None:
            raise ValueError("Expected an encrypted Alpha Boost package with a usable key")
        rgb = gold_rush_rgb(color_hex)
        data = bytes(package.file_bytes)

        for export in package.exports:
            class_name = package.export_class_name(export)
            properties = upk.parse_serialized_properties(package, export, None)
            export_name = package.resolve_name(export.object_name)
            if class_name == "DistributionVectorParticleParameter":
                parameter = gold_rush_prop(properties, "ParameterName")
                constant = gold_rush_prop(properties, "Constant")
                if parameter is None or constant is None:
                    continue
                intensity = 2.5 if parameter.value == "CoreColor" else 1.0 if parameter.value == "LensFlareColor" else 0.0
                if intensity:
                    queue_gold_rush_patch(data, patches, export.serial_offset + constant.value_offset,
                                          gold_rush_vector(rgb, intensity),
                                          f"{export_name}.{parameter.value}", names)
            elif class_name == "LensFlareComponent":
                source = gold_rush_prop(properties, "SourceColor")
                if source is not None:
                    queue_gold_rush_patch(data, patches, export.serial_offset + source.value_offset,
                                          gold_rush_linear(rgb, 4.5, 1.0),
                                          f"{export_name}.SourceColor", names)
            elif class_name == "MaterialInstanceConstant":
                vectors = gold_rush_prop(properties, "VectorParameterValues")
                if vectors is None:
                    continue
                raw = gold_rush_prop_raw(package, export, vectors)
                if "AlphaReward" not in export_name and not looks_like_gold_rush_vectors(raw):
                    continue
                base = export.serial_offset + vectors.value_offset
                queue_gold_rush_patch(data, patches, base + 68,
                                      gold_rush_linear(rgb, 1.5, 6.0),
                                      f"{export_name}.Inner_Color", names)
                queue_gold_rush_patch(data, patches, base + 204,
                                      gold_rush_linear(rgb, 1.5, 3.0),
                                      f"{export_name}.Outer_Color", names)

        if not names:
            raise ValueError("No Alpha Boost color targets were found in the installed package")
        patch_upk_compressed_chunks_in_place(
            package_path, keys_path, patches, record, seen_ranges
        )
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))
    return result(True, f"Alpha Boost color applied ({color_hex}, {len(names)} target(s)).")


def restore_gold_rush_color(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    record_path = range_record_path(backup_dir, "gold_rush_color")
    if not record_path.exists():
        return result(True, "Alpha Boost is already using its default color.")
    return restore_config_record(config, backup_dir, "gold_rush_color", "Alpha Boost color")


def apply_boost_meter(config: dict) -> int:
    # Use the verified fixed-slot layout.  It validates the exact vanilla
    # package hash, writes a byte-range restore record before patching, and
    # rolls back automatically if encoding or package validation fails.
    return _unsafe_apply_boost_meter_legacy(config)


def _unsafe_apply_boost_meter_legacy(config: dict) -> int:
    cooked_dir, backup_dir, work_dir, _keys_path, texconv_path = common_paths(config)
    textures = config.get("textures") or {}
    if not isinstance(textures, dict) or not textures:
        return result(False, "Boost meter pack has no textures")

    jobs: List[Tuple[str, Path]] = []
    for role in BOOST_TEXTURE_SLOTS:
        image_value = textures.get(role) or ""
        image_path = Path(image_value)
        if image_value and image_path.exists() and image_path.is_file():
            jobs.append((role, image_path))

    if not jobs:
        return result(False, "Boost meter pack has no usable textures")

    record_path = range_record_path(backup_dir, "boost_meter")
    restore_range_record(record_path, configured_vanilla_backup_dir(config))
    record = new_range_record(backup_dir, config)
    seen_ranges = set()
    seen_truncates = set()
    names: List[str] = []
    try:
        upk_path = cooked_dir / "GFX_Hud_SF.upk"
        if not upk_path.exists():
            raise ValueError(f"Target UPK not found: {upk_path}")
        vanilla = upk_path.read_bytes()
        if sha256_bytes(vanilla) != BOOST_VANILLA_SHA256:
            raise ValueError(
                "GFX_Hud_SF.upk does not match the supported vanilla game version. "
                "Restore or verify Rocket League before applying a custom boost meter."
            )
        patched_plain = bytearray(read_boost_chunk0(vanilla))
        for role, image_path in jobs:
            start, end, width, height = BOOST_TEXTURE_SLOTS[role]
            encoded = encode_texture_mip(image_path, width, height, "PF_DXT5", work_dir, texconv_path)
            if len(encoded) != end - start:
                raise ValueError(f"{role} encoded to an unexpected DXT5 size")
            patched_plain[start:end] = encoded
            names.append(f"GFX_Hud_SF.upk:{role}")

        chunk0_plain = read_boost_chunk0(vanilla)
        compatibility_plain = bytearray(chunk0_plain)
        background_start, background_end, _w, _h = BOOST_TEXTURE_SLOTS["Background"]
        compatibility_plain[background_start:background_end] = patched_plain[background_start:background_end]
        compatibility_chunk = compress_boost_chunk(bytes(compatibility_plain))
        if len(compatibility_chunk) > BOOST_CHUNK5_TOTAL_BYTES:
            raise ValueError("Custom boost background is too complex for the supported HUD slot")
        compatibility_chunk = bytearray(
            compatibility_chunk + bytes(BOOST_CHUNK5_TOTAL_BYTES - len(compatibility_chunk))
        )
        struct.pack_into("<i", compatibility_chunk, 8, BOOST_CHUNK5_COMPRESSED_TOTAL)
        patched_chunk = compress_boost_chunk(bytes(patched_plain))
        output = bytearray(vanilla + compatibility_chunk + patched_chunk)
        output[BOOST_HEADER_TRIGGER_OFFSET:BOOST_HEADER_TRIGGER_OFFSET + len(BOOST_HEADER_TRIGGER)] = BOOST_HEADER_TRIGGER

        record_file_size(upk_path, record, seen_truncates)
        entry = record_file_range(upk_path, 0, len(vanilla), record, seen_ranges)
        upk_path.write_bytes(output)
        entry["patchedSha256"] = sha256_bytes(output)
        if not names:
            raise ValueError("No boost meter Texture2D targets were patched")
        record_path.write_text(json.dumps(record, indent=2), encoding="utf-8")
    except Exception as exc:
        try:
            rollback_record(record_path, record)
        except Exception:
            pass
        return result(False, str(exc))

    return result(True, f"Custom boost meter applied ({len(names)} textures).", textures=names)


def restore_boost_meter(config: dict) -> int:
    _cooked_dir, backup_dir, _work_dir, _keys_path, _texconv_path = common_paths(config)
    return restore_config_record(config, backup_dir, "boost_meter", "Custom boost meter")


def main() -> int:
    parser = argparse.ArgumentParser(description="Rocket Swap custom texture injector")
    parser.add_argument("--config", required=True)
    args = parser.parse_args()
    try:
        config = json.loads(Path(args.config).read_text(encoding="utf-8-sig"))
    except Exception as exc:
        return result(False, f"Cannot read custom texture config: {exc}")

    if not isinstance(config, dict):
        return result(False, "Invalid texture configuration: expected an object.")
    action = config.get("action", "apply")
    if action == "apply":
        return apply_decal(config)
    if action == "restore":
        return restore_decals(config)
    if action == "apply_fennec_none_decal_material":
        return result(False, "Shared-body No Decal routing is disabled; use the isolated material route.")
    if action == "apply_isolated_no_decal":
        import no_decal_isolation
        return no_decal_isolation.apply(sys.modules[__name__], config)
    if action == "apply_no_decal_slot":
        import no_decal_slot
        return no_decal_slot.apply(sys.modules[__name__], config)
    if action == "restore_no_decal_slot":
        import no_decal_slot
        return no_decal_slot.restore(sys.modules[__name__], config)
    if action == "apply_private_no_decal_texture":
        import private_no_decal_texture
        return private_no_decal_texture.apply(sys.modules[__name__], config)
    if action == "restore_fennec_none_decal_material":
        return restore_fennec_none_decal_material(config)
    if action == "apply_body":
        return apply_body(config)
    if action == "restore_body":
        return restore_body(config)
    if action == "apply_wheels":
        return apply_wheels(config)
    if action == "restore_wheels":
        return restore_wheels(config)
    if action == "apply_ball":
        return apply_ball(config)
    if action == "restore_ball":
        return restore_ball(config)
    if action == "apply_boost_meter":
        return apply_boost_meter(config)
    if action == "restore_boost_meter":
        return restore_boost_meter(config)
    if action == "restore_records":
        return restore_records(config)
    if action == "apply_item_paint":
        return apply_item_paint(config)
    if action == "restore_item_paint":
        return restore_item_paint(config)
    if action == "apply_gold_rush_color":
        return apply_gold_rush_color(config)
    if action == "restore_gold_rush_color":
        return restore_gold_rush_color(config)
    return result(False, f"Unknown custom texture action: {action}")


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        sys.exit(result(False, f"Texture operation failed: {exc}"))
