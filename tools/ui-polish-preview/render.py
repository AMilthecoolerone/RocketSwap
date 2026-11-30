import json, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image
folder=Path('build/ui-polish-preview')
cases={'car-colors':(1366,1000),'car-colors-small':(940,620),'car-colors-editor':(1366,1000),'car-colors-save-primary':(1366,1000),'car-colors-save-secondary':(1366,1000),'launch':(1366,900),'launch-running':(1366,900),'launch-closing':(1366,900),'custom-text-wheel':(1366,900),'custom-glow-wheel':(1366,900),'custom-dropdown':(1366,900),'custom-titles':(1366,900),'custom-compact':(940,620),'custom-scaled':(1600,1100),'owned-en':(1366,900),'revert-en':(1366,900),'owned-de':(1366,900),'revert-de':(1366,900),'dashboard':(1366,900),'items':(1366,900),'compact':(1024,720),'minimum':(940,620),'minimum-scrolled':(940,620),'scaled':(1600,1100),'settings':(1366,900)}
for name in sys.argv[1:] or list(cases):
 width,height=cases[name];canvas=np.zeros((height,width,4),dtype=np.float32)
 textures={}
 for key,meta in json.loads((folder/f'{name}-textures.json').read_text()).items():
  path=Path(meta['file'])
  if 'channels' not in meta:
   array=np.asarray(Image.open(path).convert('RGBA'),dtype=np.float32)/255
  else:
   arr=np.frombuffer(path.read_bytes(),dtype=np.uint8).reshape(meta['h'],meta['w'],meta['channels'])
   if meta['channels']==1:
    array=np.ones((meta['h'],meta['w'],4),dtype=np.float32);array[:,:,3]=arr[:,:,0]/255
   else:array=arr.astype(np.float32)/255
  textures[int(key)]=array
 blob=(folder/f'{name}.mesh').read_bytes();offset=0;triangles=0
 vertex=np.dtype([('pos','<f4',(2,)),('uv','<f4',(2,)),('color','<u4')])
 while offset<len(blob):
  texture_id,x0,y0,x1,y1,count=struct.unpack_from('<Q4fI',blob,offset);offset+=28
  vs=np.frombuffer(blob,dtype=vertex,count=count,offset=offset);offset+=count*20
  tex=textures[texture_id];th,tw=tex.shape[:2]
  for i in range(0,count,3):
   vertices=vs[i:i+3];p=vertices['pos'];uv=vertices['uv']
   left=max(0,int(np.floor(max(x0,float(p[:,0].min())))));right=min(width,int(np.ceil(min(x1,float(p[:,0].max())))))
   top=max(0,int(np.floor(max(y0,float(p[:,1].min())))));bottom=min(height,int(np.ceil(min(y1,float(p[:,1].max())))))
   if right<=left or bottom<=top:continue
   ax,ay=p[0];bx,by=p[1];cx,cy=p[2]
   denom=(by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
   if abs(denom)<1e-7:continue
   xx,yy=np.meshgrid(np.arange(left,right,dtype=np.float32)+.5,np.arange(top,bottom,dtype=np.float32)+.5)
   a=((by-cy)*(xx-cx)+(cx-bx)*(yy-cy))/denom
   b=((cy-ay)*(xx-cx)+(ax-cx)*(yy-cy))/denom;c=1-a-b
   mask=(a>=-1e-5)&(b>=-1e-5)&(c>=-1e-5)
   if not np.any(mask):continue
   weights=np.stack((a[mask],b[mask],c[mask]),axis=1)
   rgba=np.stack([(vertices['color']>>n)&255 for n in (0,8,16,24)],axis=1).astype(np.float32)/255
   colors=weights@rgba;coords=weights@uv
   tx=np.clip(coords[:,0]*tw-.5,0,tw-1);ty=np.clip(coords[:,1]*th-.5,0,th-1)
   ix=tx.astype(np.int32);iy=ty.astype(np.int32);jx=np.minimum(ix+1,tw-1);jy=np.minimum(iy+1,th-1)
   dx=(tx-ix)[:,None];dy=(ty-iy)[:,None]
   sampled=(tex[iy,ix]*(1-dx)+tex[iy,jx]*dx)*(1-dy)+(tex[jy,ix]*(1-dx)+tex[jy,jx]*dx)*dy
   src=colors*sampled;alpha=src[:,3:4];target=canvas[top:bottom,left:right];dst=target[mask]
   dst[:,:3]=src[:,:3]*alpha+dst[:,:3]*(1-alpha);dst[:,3]=src[:,3]+dst[:,3]*(1-src[:,3]);target[mask]=dst
   triangles+=1
 Image.fromarray(np.clip(canvas*255,0,255).astype(np.uint8)).save(folder/f'{name}.png')
 print(f'{name}: rendered {triangles} triangles to PNG')
