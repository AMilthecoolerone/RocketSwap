"""Update only the taskbar advertisement in the existing 2.0 shell package."""
from pathlib import Path
import sys
import zlib
import argparse
import struct
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'RankRewardRuntime'))
import reward_level as package_writer
import patch_menu_ticker_movie as ticker
import abclib
from patch_marquee_color import tags

MESSAGE = ('<a href="event:https://discord.gg/rocketswap">'
           '<font color="#4F9FFF">Join the RocketSwap Discord!</font>'
           ' | <font color="#A98BFF">discord.gg/rocketswap</font></a>').encode()

def patch(movie):
    if movie[:3] in (b'CFX', b'CWS'):
        plain = b'GFX' + movie[3:8] + zlib.decompress(movie[8:])
        updated = patch(plain)
        payload = min((zlib.compress(updated[8:], n) for n in range(1,10)), key=len)
        if len(payload) > len(movie)-8: raise ValueError('Advertisement does not fit reserved movie space')
        return movie[:4] + struct.pack('<I',len(updated)) + payload + bytes(len(movie)-8-len(payload))
    start,end=ticker.doabc_range(movie)
    abc=movie[start:end]
    entries=ticker.string_pool(abc)
    old=[e for e in entries if b'Join the RocketSwap Discord!' in e.value and b'<Link' in e.value]
    if len(old)!=1: raise ValueError('Expected one known legacy advertisement')
    info=abclib.locate(abc,'ShellTaskBar','onCommunityMotDChanged',static=False)
    method=next(m for name,traits in info['instances'] if name=='ShellTaskBar'
                for name,kind,m in traits if name=='onCommunityMotDChanged' and kind==1)
    _,length,offset=info['bodies'][method]
    code=abc[offset:offset+length]
    previous=b'\x2c'+ticker.write_u30(old[0].index)
    if code.count(previous)!=1:
        raise ValueError('Unsupported taskbar advertisement bytecode')
    result=bytearray(movie)
    slot=old[0]
    at=start+slot.length_offset
    stop=start+slot.value_offset+len(slot.value)
    replacement=ticker.write_u30(len(MESSAGE))+MESSAGE
    delta=len(replacement)-(stop-at)
    abc_tag=next((payload,tag_end) for kind,payload,tag_end in tags(movie) if kind==82)
    payload,tag_end=abc_tag
    if struct.unpack_from('<I',movie,payload-4)[0] != tag_end-payload:
        raise ValueError('Expected long DoABC tag')
    struct.pack_into('<I',result,payload-4,tag_end-payload+delta)
    result[at:stop]=replacement
    struct.pack_into('<I',result,4,len(result))
    # All methods and other constants must parse after resizing this one string.
    new_start,new_end=ticker.doabc_range(result)
    new_info=abclib.locate(result[new_start:new_end],'ShellTaskBar','onCommunityMotDChanged',static=False)
    _,new_length,new_offset=new_info['bodies'][method]
    assert result[new_start+new_offset:new_start+new_offset+new_length]==code
    return bytes(result)

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--input',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--keys',type=Path,required=True)
    args=parser.parse_args()
    package_writer.patch_package(args.input,args.output,args.keys,0,movie_transform=patch)
    print('PASS: advertisement updated; package decompression and byte verification passed.')
