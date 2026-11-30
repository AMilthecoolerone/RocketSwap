"""Bake portraits into an authored SWF symbol, shared by all avatar instances.
No ActionScript pixel loops or per-scoreboard bitmap allocations.
"""
from collections import defaultdict
import struct
import zlib
from PIL import Image

SIZE=96
class Bits:
    def __init__(self):self.data=bytearray();self.value=0;self.count=0
    def put(self,value,n):
        value &= (1<<n)-1
        for shift in range(n-1,-1,-1):
            self.value=(self.value<<1)|((value>>shift)&1);self.count+=1
            if self.count==8:self.data.append(self.value);self.value=0;self.count=0
    def finish(self):
        if self.count:self.data.append(self.value<<(8-self.count));self.count=self.value=0
        return bytes(self.data)
def signed_bits(*values):return max(1,max(abs(v).bit_length()+1 for v in values))
def rect(x0,x1,y0,y1):
    b=Bits();n=signed_bits(x0,x1,y0,y1);b.put(n,5)
    for v in (x0,x1,y0,y1):b.put(v,n)
    return b.finish()
def tag(kind,payload):return struct.pack('<HI',(kind<<6)|63,len(payload))+payload

def image_rectangles(pixels):
    argb=zlib.decompress(pixels)
    if len(argb)!=SIZE*SIZE*4:raise ValueError('Invalid portrait pixel dimensions')
    rgba=bytearray(len(argb));rgba[0::4]=argb[1::4];rgba[1::4]=argb[2::4];rgba[2::4]=argb[3::4];rgba[3::4]=argb[0::4]
    image=Image.frombytes('RGBA',(SIZE,SIZE),bytes(rgba))
    # Group disconnected contours by a bounded palette, letting GFx share
    # authored geometry and batch fills instead of thousands of graphics calls.
    quantized=image.quantize(colors=256,method=Image.Quantize.FASTOCTREE).convert('RGBA')
    colors=list(zip(*[iter(quantized.tobytes())]*4));palette=sorted(set(colors));ids={c:i+1 for i,c in enumerate(palette)}
    grouped=defaultdict(list);active={}
    for y in range(SIZE):
        row={};x=0
        while x<SIZE:
            color=colors[y*SIZE+x];start=x;x+=1
            while x<SIZE and colors[y*SIZE+x]==color:x+=1
            key=(ids[color],start,x-start)
            box=active.pop(key,None)
            if box is None:box=[start,y,x-start,1]
            else:box[3]+=1
            row[key]=box
        for (color,_,_),box in active.items():grouped[color].append(box)
        active=row
    for (color,_,_),box in active.items():grouped[color].append(box)
    return palette,grouped,quantized

def shape(shape_id,pixels):
    palette,grouped,_=image_rectangles(pixels)
    styles=(bytes([len(palette)]) if len(palette)<255 else b'\xff'+struct.pack('<H',len(palette)))
    styles+=b''.join(b'\0'+bytes(color) for color in palette)+b'\0' # solid RGBA fills, no lines
    bits=Bits();nb=len(palette).bit_length();bits.put(nb,4);bits.put(0,4)
    for color,boxes in grouped.items():
        for x,y,w,h in boxes:
            x0=max(0,x*20-5);y0=max(0,y*20-5)
            x1=min(SIZE*20,(x+w)*20+5);y1=min(SIZE*20,(y+h)*20+5)
            x,y,w,h=x0,y0,x1-x0,y1-y0
            bits.put(0,1);bits.put(5,5) # MoveTo + FillStyle1
            n=signed_bits(x,y);bits.put(n,5);bits.put(x,n);bits.put(y,n);bits.put(color,nb)
            for vertical,delta in ((False,w),(True,h),(False,-w),(True,-h)):
                n=max(2,signed_bits(delta));bits.put(1,1);bits.put(1,1);bits.put(n-2,4)
                bits.put(0,1);bits.put(int(vertical),1);bits.put(delta,n)
    bits.put(0,6)
    return tag(83,struct.pack('<H',shape_id)+rect(0,SIZE*20,0,SIZE*20)+rect(0,SIZE*20,0,SIZE*20)+b'\x04'+styles+bits.finish())

def build_vector_symbol(movie,pixels):
    from build_probe_movie import tags
    definitions={2,6,7,10,11,14,20,21,22,32,33,34,35,36,37,39,46,48,60,62,73,75,83,84,87,90,91,1001,1002,1003,1008,1009}
    used={struct.unpack_from('<H',movie,payload)[0] for kind,_,payload,end in tags(movie) if kind in definitions and end-payload>=2}
    available=[i for i in range(60000,65535) if i not in used]
    if len(available)<2:raise ValueError('No free image symbol identifiers')
    shape_id,sprite_id=available[:2]
    placement=tag(26,struct.pack('<BHH',6,1,shape_id)+b'\0')
    sprite=tag(39,struct.pack('<HH',sprite_id,1)+placement+tag(1,b'')+tag(0,b''))
    linkage=tag(76,struct.pack('<HH',1,sprite_id)+b'rocketswap.avatar.NativePortrait\0')
    return shape(shape_id,pixels)+sprite,linkage


def build_symbol(movie,pixels,namespace='rocketswap.avatar'):
    assets,linkage=build_vector_symbol(movie,pixels)
    if namespace!='rocketswap.avatar':
        linkage=linkage.replace(b'rocketswap.avatar.NativePortrait',
                                (namespace+'.NativePortrait').encode('ascii'))
        # Rebuild the SWF tag length after rebinding the class name.
        linkage=tag(76,linkage[6:])
    return assets,linkage
