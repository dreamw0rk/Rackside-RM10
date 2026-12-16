"""Package the exact RC2.4 kernel and a deliberately opt-in RGB service."""
import argparse
import ast
import hashlib
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parent
spec=importlib.util.spec_from_file_location("slot_image",ROOT/"slot-image.py")
slot=importlib.util.module_from_spec(spec)
spec.loader.exec_module(slot)
base=slot.base
require=base.require
RC24="25737ebe595d6c2d560d4525ffd2b329c59b0b2931f0cc028e85e278979f3abc"
MODULE="5306674e045cb5c794fbfd629d7dfe9eed0811b69e9033cf26a2c3f8bd67e068"
UNIT="rm10-rgb.service"
TARGET="usr/libexec/rm10/hevc/rgb"

def bridge():
    # Share the exact tested register functions. Omit all capture, chart,
    # CLI and benchmark routines from the installed copy.
    source=(ROOT/"rgb888/lab.py").read_text()
    selected=set("event require call ctl ready status fmt snapshot verified quiet wait hardware clock_state transfer_pairs relock program display release_capture load".split())
    lines=[]
    for node in ast.parse(source).body:
        if isinstance(node,ast.FunctionDef) and node.name in selected:
            selected.remove(node.name)
        elif isinstance(node,ast.Import) and node.names[0].name=="chart":
            continue
        elif not isinstance(node,(ast.Import,ast.ImportFrom,ast.Assign,ast.Expr)):
            continue
        lines.append(ast.get_source_segment(source,node))
    require(not selected,"bridge helpers missing")
    return ("# Generated from rgb888/lab.py by rc2/rgb-image.py\n"+"\n\n".join(lines)+"\n").encode()

def payload(sender,module):
    require(base.digest(module.read_bytes())==MODULE,"module mismatch")
    binary=sender.read_bytes()
    require(binary[:6]==b"\x7fELF\x02\x01" and binary[18:20]==b"\xb7\x00" and b"session444" in binary,"need session sender")
    grab=sender.with_name("grab").read_bytes()
    require(grab[:6]==b"\x7fELF\x02\x01" and grab[18:20]==b"\xb7\x00","need grab")
    d={"grab":grab,"service.py":(HERE/"rgb-service.py").read_bytes(),"bridge.py":bridge(),
       "lt_read.py":(ROOT/"rgb888/lt_read.py").read_bytes(),"sender":binary,"rm10_rgb.ko":module.read_bytes()}
    for name in ("grab-wide","sender-wide"):
        blob=sender.with_name(name).read_bytes()
        require(blob[:6]==b"\x7fELF\x02\x01" and blob[18:20]==b"\xb7\x00","need AArch64 "+name)
        d[name]=blob
    for name,blob in d.items():
        if name.endswith(".py"):
            compile(blob,name,"exec")
    return d

def image(source,target,d,unit):
    require(base.digest(source.read_bytes())==RC24,"unexpected RC2.4 image")
    require(not target.exists() and target.suffix==".squashfs","new output required")
    with tempfile.TemporaryDirectory() as name:
        root=Path(name)
        entries=base.read_fs(source,root/"before")
        original=dict(entries)
        epoch=entries["/"][1][0]
        def add(key,blob,mode="644"):
            require(key not in entries,"already present "+key)
            entries[key]=("D" if blob is None else "R",[epoch,mode,"0","0"],blob)
        add(TARGET,None,"755")
        for k,data in d.items():
            add(TARGET+"/"+k,data,"755" if k in ("sender","grab","sender-wide","grab-wide") else "600" if k.endswith(".ko") else "644")
        add("usr/lib/systemd/system/"+UNIT,unit)
        add("usr/lib/systemd/system/rm10-rgb-wide.service",(HERE/"rm10-rgb-wide.service").read_bytes())
        key="usr/lib/os-release"
        kind,attrs,data=entries[key]
        require(b"VARIANT_ID=hevc612rc24" in data,"release mismatch")
        entries[key]=(kind,attrs,data.replace(b"hevc612rc24",b"hevc612rc26").replace(b"HEVC RC2.4",b"HEVC RC2.6"))
        replacements={
            "usr/libexec/rm10/hevc/moonlight":(HERE/"control.py","715063e1d7217fbad6af390f869a0ce9945c36646d0cf4d668e81db14eda6572"),
            "usr/share/kvmd/web/system/main.js":(ROOT.parents[1]/"src/rm10-extras/web/system/main.js","48fadbad00284901572ed1b6f8cc76d134e67bfb6f7b3f3008e5bc7530707acb"),
        }
        for path,(src,digest) in replacements.items():
            kind,attrs,data=entries[path]
            require(base.digest(data)==digest,"unexpected input "+path)
            entries[path]=(kind,attrs,src.read_bytes())
        require(all(k==key or k in replacements or entries[k]==v for k,v in original.items()),"unrelated changes")
        base.write_fs(entries,root/"manifest")
        out=root/"rc26.squashfs"
        subprocess.run(["mksquashfs","-",out,"-pf",root/"manifest","-noappend","-no-xattrs","-exit-on-error",
            "-no-progress","-comp","xz","-b","131072","-processors","4","-mkfs-time",epoch],check=True)
        require(base.read_fs(out,root/"after")==entries,"round trip failed")
        data=out.read_bytes()
        with target.open("xb") as f:f.write(data)
        digest=hashlib.sha256(data).hexdigest()
        target.with_suffix(".squashfs.sha256").write_text(digest+"  "+target.name+"\n")
        print("Verified",len(entries),"paths",digest,"boot",base.digest(entries["usr/share/rm10/boot.img"][2]))

def main():
    p=argparse.ArgumentParser()
    for arg in ("sender","module","stage"):p.add_argument(arg,type=Path)
    p.add_argument("--source",type=Path)
    p.add_argument("--output",type=Path)
    opt=p.parse_args()
    d=payload(opt.sender,opt.module)
    unit=(HERE/UNIT).read_bytes()
    opt.stage.mkdir(exist_ok=True)
    for k,data in d.items():
        (opt.stage/k).write_bytes(data)
    (opt.stage/UNIT).write_bytes(unit.replace(("/"+TARGET).encode(),b"/run/rm10-rgb-payload"))
    wide="rm10-rgb-wide.service"
    (opt.stage/wide).write_bytes((HERE/wide).read_bytes().replace(("/"+TARGET).encode(),b"/run/rm10-rgb-payload"))
    if opt.source:
        image(opt.source,opt.output,d,unit)

if __name__=="__main__":main()
