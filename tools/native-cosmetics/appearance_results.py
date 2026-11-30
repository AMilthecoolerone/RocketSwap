"""Reuse verified appearance edits; never cache a partially built result."""
from pathlib import Path
import hashlib,json,uuid,re
from prepared_cache import implementation

def digest(data):return hashlib.sha256(data).hexdigest()

def inputs(cooked,keys,settings,sky):
    files=[]
    for path in sorted(Path(cooked).iterdir()):
        if sky:
            if path.suffix.lower() not in (".upk",".tfc"):continue
            if path.suffix.lower()==".upk" and not (path.name.endswith("_P.upk") or re.search(r"(^|_)sky(?:box|dome)?(\.|_)",path.name,re.I)):continue
        elif path.name!="TAGame.upk":continue
        if not path.is_file():continue
        stat=path.stat();h=hashlib.sha256()
        # A cheap selection key; a cache hit additionally checks every full
        # preimage below, including complete packages, before returning edits.
        with path.open("rb") as stream:
            for at in sorted({0,max(0,stat.st_size//2-32768),max(0,stat.st_size-65536)}):
                stream.seek(at);h.update(stream.read(65536))
        files.append((path.name,stat.st_size,h.hexdigest()))
    return dict(version=2,implementation=implementation(),files=files,
                keys=digest(Path(keys).read_bytes()),settings=settings)

def resolve(root,cooked,identity,builder,*,build_on_miss=True):
    root=Path(root);key=digest(json.dumps(identity,sort_keys=True).encode())
    manifest=root/(key+".json")
    try:
        entries=json.loads(manifest.read_text("utf-8"));changes={}
        for row in entries:
            name=row["name"];offset=row["offset"]
            if Path(name).name!=name or type(offset) is not int or offset<0:raise ValueError("Invalid cache range")
            if any(not re.fullmatch("[a-f0-9]{64}",row[k]) for k in ("before","after")):raise ValueError("Invalid cached digest")
            before=(root/row["before"]).read_bytes();after=(root/row["after"]).read_bytes()
            if digest(before)!=row["before"] or digest(after)!=row["after"]:raise ValueError("Corrupt cached edit")
            with (Path(cooked)/name).open("rb") as stream:
                stream.seek(offset)
                current=stream.read() if name.endswith(".upk") else stream.read(len(before))
            if current!=before:raise ValueError("Cached source changed")
            changes[(name,offset,len(before))]=(before,after)
        if changes:return changes
    except (OSError,ValueError,KeyError,TypeError):pass
    if not build_on_miss:return None
    changes=builder()
    try:
        root.mkdir(parents=True,exist_ok=True);entries=[]
        for (name,offset,_),(before,after) in changes.items():
            row=dict(name=name,offset=offset,before=digest(before),after=digest(after))
            for field,data in (("before",before),("after",after)):
                target=root/row[field]
                if not target.exists() or digest(target.read_bytes())!=row[field]:
                    temp=root/(uuid.uuid4().hex+".tmp");temp.write_bytes(data);temp.replace(target)
            entries.append(row)
        stage=root/(uuid.uuid4().hex+".tmp")
        stage.write_text(json.dumps(entries),encoding="utf-8");stage.replace(manifest)
    except OSError:pass  # Caching is optional; keep the verified staged result.
    return changes
