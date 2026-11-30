"""Read-only recovery of missing catalogue thumbnails from installed game assets."""
from __future__ import annotations
import argparse,collections,hashlib,io,json,re,shutil,struct,subprocess,sys,tempfile
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor,as_completed
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'custom-texture-runtime'/'Backend'))
import rl_upk_editor as upk
import rocketswap_custom_texture_injector as textures
from readonly_package import read_package
CATEGORY={'Antenna':'antennas','Avatar Border':'avatar_borders','Player Banner':'banners','Body':'bodies','Rocket Boost':'boosts','Decal':'decals','Goal Explosion':'explosions','Engine Audio':'engine_audio','Boost Audio':'boost_audio','Player Anthem':'player_anthem','Paint Finish':'paints','Topper':'toppers','Trail':'trails','Wheels':'wheels'}
def safe_name(value):return re.sub(r'[^a-zA-Z0-9_.-]','_',value)
def digest(path):
 with path.open('rb') as file:return hashlib.file_digest(file,'sha256').hexdigest()
def dds_bytes(raw: bytes, width: int, height: int, fmt: str) -> bytes:
    fourcc = b"DXT1" if fmt == "PF_DXT1" else b"DXT5"
    header = bytearray(b"DDS ")
    header += struct.pack("<I", 124)
    header += struct.pack("<IIIIII", 0x00081007, height, width, len(raw), 0, 1)
    header += b"\x00" * 44
    header += struct.pack("<II4sIIIII", 32, 0x4, fourcc, 0, 0, 0, 0, 0)
    header += struct.pack("<IIIII", 0x1000, 0, 0, 0, 0)
    if len(header) != 128:
        raise ValueError("Invalid DDS header")
    return bytes(header) + raw


def mip_bytes(package, info, mip, cooked: Path) -> bytes:
    if mip.offset64 is None:
        data = package.object_data(info.export)
        return bytes(data[mip.data_offset:mip.data_offset + mip.disk_size])
    tfc = cooked / f"{info.tfc_name}.tfc"
    payload = textures.read_file_range(tfc, mip.offset64, mip.disk_size)
    return textures.decompress_rl_chunk_payload(payload)


def decode_texture(package, texture_name: str, cooked: Path, texconv: Path, work: Path) -> Image.Image:
    info = textures.parse_texture(package, texture_name)
    mip = max(info.mips, key=lambda item: item.width * item.height)
    raw = mip_bytes(package, info, mip, cooked)
    if len(raw) != mip.element_count:
        raise ValueError(f"Mip payload mismatch: {len(raw)} != {mip.element_count}")
    if info.format_name == "PF_A8R8G8B8":
        return Image.frombytes("RGBA", (mip.width, mip.height), raw, "raw", "BGRA")
    if info.format_name in ("PF_DXT1", "PF_DXT5"):
        return Image.open(io.BytesIO(dds_bytes(raw, mip.width, mip.height, info.format_name))).convert("RGBA")
    if info.format_name == "PF_BC7":
        task = work / safe_name(texture_name)
        task.mkdir(parents=True, exist_ok=True)
        source = task / "source.dds"
        source.write_bytes(textures.build_bc7_dds(raw, mip.width, mip.height))
        subprocess.run([str(texconv), "-nologo", "-ft", "png", "-y", "-o", str(task), str(source)], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
        result = next(path for path in task.glob("*.png"))
        return Image.open(result).convert("RGBA")
    raise ValueError(f"Unsupported texture format: {info.format_name}")



def tokens(value):return set(re.findall('[a-z0-9]+',value.lower()))-{'icon','thumbnail','texture','preview','boost','body','wheel','wheels','skin','t','sf'}
def choose_texture(names,item):
 if len(names)==1:return names[0]
 normal=lambda value:re.sub('[^a-z0-9]','',value.lower())
 wanted_base=normal(item['asset'].split('.')[-1])
 exact=[name for name in names if normal(re.sub(r'_(?:TThumbnail|thumbnail)$','',name,flags=re.I))==wanted_base]
 preferred=[name for name in exact if name.lower().endswith('_tthumbnail')]
 if len(preferred)==1:return preferred[0]
 if len(exact)==1:return exact[0]
 wanted=tokens(item['name']+' '+item['asset']+' '+item['package'])
 scores=[(len(tokens(name)&wanted),name) for name in names]
 best=max(score for score,_ in scores)
 winners=[name for score,name in scores if score==best]
 if best and len(winners)==1:return winners[0]
 raise ValueError('Multiple thumbnail textures; no unique product match: '+', '.join(names))
def main():
 parser=argparse.ArgumentParser();parser.add_argument('--missing',type=Path,required=True);parser.add_argument('--cooked',type=Path,required=True);parser.add_argument('--output',type=Path,required=True);parser.add_argument('--keys',type=Path,required=True);parser.add_argument('--texconv',type=Path,required=True);parser.add_argument('--only-id',type=int);parser.add_argument('--workers',type=int,default=4);parser.add_argument('--references',type=Path);args=parser.parse_args()
 args.output.mkdir(parents=True,exist_ok=True)
 items=json.loads(args.missing.read_text(encoding='utf-8'))['items'];groups=collections.defaultdict(list)
 references=json.loads(args.references.read_text(encoding='utf-8')) if args.references else {}
 for item in items:
  if item['folder'] and item['thumbnail'] and (not args.only_id or item['id']==args.only_id):
   item=dict(item);item['asset']=references.get(str(item['id']),item['asset']);groups[item['thumbnail']].append(item)
 results=[];failed=[]
 with tempfile.TemporaryDirectory(prefix='RS-icon-read-') as temporary:
  def process(job):
   index,(path,entries)=job;source=Path(path);before=digest(source);work=Path(temporary)/str(index)
   package=read_package(source,work,args.keys,upk)
   names=[textures.clean_name(package.resolve_name(exp.object_name)) for exp in package.exports if textures.clean_name(package.export_class_name(exp))=='Texture2D']
   if not names:raise ValueError('No thumbnail texture export')
   output=[];entry_failures=[]
   for item in entries:
    try:
     texture=choose_texture(names,item)
     target=args.output/item['folder']/('product-'+str(item['id'])+'.png');target.parent.mkdir(parents=True,exist_ok=True)
     with decode_texture(package,texture,args.cooked,args.texconv,work) as image:
      if image.width>2048 or image.height>2048:raise ValueError('Unexpected thumbnail dimensions')
      if image.getbbox() is None:raise ValueError('Empty thumbnail')
      image.save(target,'PNG',optimize=True)
     with Image.open(target) as decoded:decoded.verify()
     output.append(dict(id=item['id'],name=item['name'],icon=str(target.relative_to(args.output)).replace('\\','/'),texture=texture,package=source.name,packageSha256=before,pngSha256=digest(target)))
    except Exception as error:entry_failures.append(dict(id=item['id'],name=item['name'],package=source.name,error=str(error)))
   if digest(source)!=before:raise ValueError('Game package changed while reading')
   return output,entry_failures
  with ThreadPoolExecutor(max_workers=max(1,min(4,args.workers))) as pool:
   futures={pool.submit(process,job):job[1][0] for job in enumerate(groups.items())}
   for index,future in enumerate(as_completed(futures),1):
    try:
     images,errors=future.result();results.extend(images);failed.extend(errors)
    except Exception as error:failed.append(dict(package=Path(futures[future]).name,error=str(error)))
    if index%100==0:print(json.dumps(dict(packages=index,total=len(groups),images=len(results),failed=len(failed))),flush=True)
 report=dict(recovered=sorted(results,key=lambda r:r['id']),failed=failed,packages=len(groups))
 (args.output/'recovery-report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
 print(json.dumps(dict(images=len(results),failed=len(failed),packages=len(groups))),flush=True)
 return 0 if results else 1
if __name__=='__main__':raise SystemExit(main())
