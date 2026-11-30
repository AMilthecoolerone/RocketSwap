"""Add a read-only native-UI connection probe; preserve original movie tags."""
import argparse
from pathlib import Path
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT/'tools/CarColorsRuntime'), str(ROOT/'tools/menu-ticker-runtime')]
import abclib


def plain(movie):
    if movie[:3] in (b'CFX', b'CWS'):
        result = b'GFX'+movie[3:8]+zlib.decompress(movie[8:])
    elif movie[:3] in (b'GFX', b'FWS'):
        result = b'GFX'+movie[3:]
    else: raise ValueError('Unsupported movie header.')
    size = struct.unpack_from('<I', result, 4)[0]
    if len(result) < size: raise ValueError('Truncated movie.')
    return result[:size]


def tags(movie):
    nbits = movie[8] >> 3
    offset = 8+(5+nbits*4+7)//8+4
    while offset < len(movie):
        start=offset; tag=struct.unpack_from('<H',movie,offset)[0];offset+=2
        size=tag&63;kind=tag>>6
        if size==63:size=struct.unpack_from('<I',movie,offset)[0];offset+=4
        end=offset+size
        if end>len(movie):raise ValueError('Invalid tag size.')
        yield kind,start,offset,end
        offset=end
        if kind==0:break


def append_probe(original, abc):
    # Zero flags force the module's top-level initializer to run. Original
    # script bodies, imports, UI root and frame labels stay byte-identical.
    info=abclib.locate(abc,'','')
    if info['end']!=len(abc) or not any(name=='ReadOnlyProbe' for name,_ in info['classes']):
        raise ValueError('The compiled probe ABC did not pass structure checks.')
    movie=plain(original)
    # DoABC after ShowFrame belongs to the next frame. CodeLibrary has one
    # frame, so that position registers definitions without running startup.
    stop=next(start for kind,start,_,_ in tags(movie) if kind in (1,0))
    payload=struct.pack('<I',0)+b'RocketSwap_ReadOnlyPresetProbe\0'+abc
    insertion=struct.pack('<HI',(82<<6)|63,len(payload))+payload
    result=bytearray(movie[:stop]+insertion+movie[stop:])
    struct.pack_into('<I',result,4,len(result))
    compressed=min((zlib.compress(bytes(result[8:]),level) for level in range(1,10)),key=len)
    if len(compressed)+8>len(original):raise ValueError('Probe exceeds existing movie capacity.')
    output=b'CFX'+result[3:8]+compressed+bytes(len(original)-8-len(compressed))
    checked=plain(output)
    old=[movie[start:end] for _,start,_,end in tags(movie)]
    new=[checked[start:end] for _,start,_,end in tags(checked)]
    position=next(i for i,tag in enumerate(new) if tag==insertion)
    if new[:position]+new[position+1:]!=old or any(kind==1 for kind,_,_,end in tags(checked) if end<=stop):
        raise ValueError('Original movie tags changed.')
    if len(output)!=len(original):raise ValueError('Movie size changed.')
    return output


if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--movie',type=Path,required=True);parser.add_argument('--abc',type=Path,required=True);parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();args.output.write_bytes(append_probe(args.movie.read_bytes(),args.abc.read_bytes()))
    print('Probe ABC validated; every original movie tag preserved; output fits original allocation.')
