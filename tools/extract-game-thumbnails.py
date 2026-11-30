"""Export exact ProductThumbnailAsset_TA references, without changing the game."""
import argparse, io, json, re, struct, sys, tempfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parent/'CarColorsRuntime'))
import rl_upk_editor as editor

def properties(package, export):
    raw=package.object_data(export)
    # These cooked UObject exports carry a four-byte network index before
    # their tagged properties. Bound the search to the header, never pixels.
    for start in (4,0,8,12,16):
        _,props,ended=editor._try_parse_property_stream(package,raw,start)
        if ended and props:return props
    raise ValueError('unsupported tagged-property header')

def texture_image(package, export):
    props=properties(package,export)
    values={p.name:p.value for p in props}
    w,h=int(values.get('SizeX',0)),int(values.get('SizeY',0))
    fmt=values.get('Format','')
    if not 4<=w<=2048 or not 4<=h<=2048: raise ValueError('invalid thumbnail size')
    if fmt=='PF_A8R8G8B8': size=w*h*4
    elif fmt=='PF_DXT1': size=((w+3)//4)*((h+3)//4)*8
    elif fmt in ('PF_DXT3','PF_DXT5','PF_BC7'): size=((w+3)//4)*((h+3)//4)*16
    else: raise ValueError('unsupported format '+fmt)
    raw=package.object_data(export)
    start=max(p.value_offset+p.size for p in props)+8
    # Recognize the full-resolution inline mip by its bulk lengths AND
    # trailing dimensions. This avoids grabbing source art, shader masks,
    # cache offsets or lower mips as if they were the UI thumbnail.
    signature=struct.pack('<ii',size,size)
    offset=raw.find(signature,start)
    while offset>=0:
        begin=offset+8; end=begin+size
        if end+8<=len(raw) and struct.unpack_from('<ii',raw,end)==(w,h):
            pixels=raw[begin:end]
            if fmt=='PF_A8R8G8B8': return Image.frombytes('RGBA',(w,h),pixels,'raw','BGRA')
            header=struct.pack('<7I',124,0x81007,h,w,size,0,1)+bytes(44)
            header+=struct.pack('<II4s5I',32,4,b'DX10' if fmt=='PF_BC7' else fmt[3:].encode(),0,0,0,0,0)
            header+=struct.pack('<5I',0x1000,0,0,0,0)
            if fmt=='PF_BC7':header+=struct.pack('<5I',98,3,0,1,0)
            return Image.open(io.BytesIO(b'DDS '+header+pixels)).convert('RGBA')
        offset=raw.find(signature,offset+1)
    raise ValueError('no verified inline full-resolution mip')

def main():
    parser=argparse.ArgumentParser();parser.add_argument('cooked',type=Path);parser.add_argument('--workers',type=int,default=4);parser.add_argument('--retry',action='store_true');parser.add_argument('--keys',type=Path);args=parser.parse_args()
    root=Path(__file__).resolve().parent.parent
    catalog=root/'assets/catalog/items.tsv'
    rows=[line.split('\t') for line in catalog.read_text(encoding='utf-8-sig').splitlines()]
    packages={p.name.lower():p for p in args.cooked.glob('*_T_SF.upk')}
    prior=json.loads((root/'build/game-thumbnail-report.json').read_text()) if args.retry else {}
    jobs={};missing=[]
    for row in rows:
        if row[1] in ('Currency','Player Title') or row[0] in prior.get('matched',{}):continue
        bases=[row[4].removesuffix('_SF.upk'),row[5].split('.')[0]]
        found=next((packages[(base+'_T_SF.upk').lower()] for base in bases if (base+'_T_SF.upk').lower() in packages),None)
        if found:jobs.setdefault(found,[]).append(row)
        else:missing.append(row[0])
    out=root/'assets/catalog-icons/game';out.mkdir(parents=True,exist_ok=True)
    report={'matched':prior.get('matched',{}),'failed':{},'without_thumbnail_package':missing}
    def export_one(path):
        with tempfile.TemporaryDirectory(prefix='rs_thumbnail_') as folder:
            _,package,*_=editor.resolve_input_package(path,Path(folder),args.keys or root/'assets/tools/swapper')
            references={}
            for item in package.exports:
                if package.export_class_name(item)!='ProductThumbnailAsset_TA':continue
                try:props=properties(package,item)
                except ValueError:continue # Some unused thumbnails have no property overrides.
                for prop in props:
                    if prop.name=='Thumbnail' and prop.tag_type=='ObjectProperty':
                        ref=struct.unpack_from('<i',package.object_data(item),prop.value_offset)[0]
                        if ref>0:references[package.resolve_name(item.object_name).lower()]=ref
            completed=[];errors={}
            normalize=lambda text:re.sub(r'[^a-z0-9]','',text.lower())
            for row in jobs[path]:
                # Select an exact named variant when multiple thumbnail assets
                # share a package (e.g. Cristiano and Cristiano: Anodized).
                suffix=normalize(row[2].split(':')[-1].strip())
                suffix_matches=[ref for name,ref in references.items()
                    if normalize(name.removesuffix('_t')).endswith(suffix)] if suffix else []
                expected=[row[5].split('.')[-1].lower()+'_t',path.name[:-7].lower()]
                ref=next((references[name] for name in expected if name in references),None)
                if len(suffix_matches)==1:ref=suffix_matches[0]
                if ref is None and len(set(references.values()))==1:ref=next(iter(references.values()))
                try:
                    if ref is None:raise ValueError('thumbnail reference is absent or ambiguous')
                    texture=package.exports[ref-1]
                    if package.export_class_name(texture)!='Texture2D':raise ValueError('thumbnail is not Texture2D')
                    image=texture_image(package,texture)
                    image.save(out/(row[0]+'.png'))
                    completed.append(row[0])
                except Exception as exc:errors[row[0]]=str(exc)
            return completed,errors
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        tasks={pool.submit(export_one,path):path for path in jobs}
        for count,task in enumerate(as_completed(tasks),1):
            path=tasks[task]
            try:
                completed,errors=task.result()
                for product in completed:report['matched'][product]=path.name
                report['failed'].update(errors)
            except Exception as exc:
                for row in jobs[path]:report['failed'][row[0]]=str(exc)
            if count%500==0:print(f'{count}/{len(jobs)} packages; {len(report["matched"])} verified pictures',flush=True)
    for row in rows:
        if row[0] in report['matched']:
            while len(row)<7:row.append('')
            row[6]='game/'+row[0]+'.png'
    catalog.write_text(''.join('\t'.join(row)+'\n' for row in rows),encoding='utf-8')
    (root/'build/game-thumbnail-report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(f'Verified pictures: {len(report["matched"])}; failed: {len(report["failed"])}; no dedicated package: {len(missing)}',flush=True)
if __name__=='__main__':main()
