"""Native pixel loops with identical color math and a portable fallback."""
from pathlib import Path
import ctypes,functools
import rocketswap_custom_texture_injector as tex

@functools.lru_cache(maxsize=1)
def library():
    try:
        lib=ctypes.CDLL(str(Path(__file__).resolve().with_name("RocketSwap.FastTint.dll")))
        lib.TintDxt.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int,ctypes.c_void_p]
        lib.TintBgra.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int,ctypes.c_int,ctypes.c_int]
        return lib
    except OSError:return None

@functools.lru_cache(maxsize=4)
def palette(color):
    target=tex.parse_hex_color_bytes(color)
    return (ctypes.c_uint16*65536)(*(tex.rgb_to_rgb565(*tex.tint_rgb(*tex.rgb565_to_rgb(i),target)) for i in range(65536)))

def tint(raw,fmt,color):
    lib=library()
    if lib is None:return tex.tint_texture_mip(raw,fmt,color)
    stride={"PF_DXT1":8,"PF_DXT3":16,"PF_DXT5":16,"PF_A8R8G8B8":4}.get(fmt)
    if stride is None or len(raw)%stride:raise ValueError("Invalid sky texture format or size.")
    output=bytearray(raw);buffer=(ctypes.c_uint8*len(output)).from_buffer(output)
    if fmt=="PF_A8R8G8B8":lib.TintBgra(buffer,len(output),*tex.parse_hex_color_bytes(color)[:3])
    else:lib.TintDxt(buffer,len(output),stride,palette(color))
    return bytes(output)
