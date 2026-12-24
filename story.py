"""Shared story: portable for Linux and Windows. World = a PC with folders, each state recorded with own sha256."""
import os, sys, hashlib, random, shutil, time, json, re
from pathlib import Path
R = random.Random(4)
def sha(p):
    h=hashlib.sha256()
    with open(p,'rb') as f:
        for b in iter(lambda:f.read(1<<20),b''): h.update(b)
    return h.hexdigest()
def tree(root, skip=()):
    root=Path(root); d={}
    for dp,dn,fn in os.walk(root):
        for f in fn:
            p=Path(dp)/f; r=p.relative_to(root).as_posix()
            if any(s in r for s in skip) or "System Volume Information" in r: continue
            d[r]=sha(p)
    return d
def allhash(root, skip=()):  return set(tree(root,skip).values())
def put(p,data=None,n=None):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True)
    p.write_bytes(data if data is not None else R.randbytes(n if n is not None else R.randint(10,40000)))
def world(pc):
    pc=Path(pc)
    for i in range(70): put(pc/"Documents"/f"Year {2018+i%6}"/f"letter {i:02}.docx")
    for i in range(80): put(pc/"Pictures"/f"Trip {i%5}"/f"IMG_{i:04}.jpg", n=R.randint(50000,200000))
    put(pc/"Documents"/"Ünïcode – ñandú 日本.txt"); put(pc/"Documents"/"empty.txt",b"")
    put(pc/"Documents"/"same A.pdf",b"x"*9999); put(pc/"Documents"/"deep/er/same B.pdf",b"x"*9999)
    (pc/"Documents"/"Empty folder").mkdir(exist_ok=True)
def week(pc,k):
    pc=Path(pc)
    ds=sorted((pc/"Documents").rglob("letter*.docx")); 
    for p in R.sample(ds,6): put(p)
    for i in range(3): put(pc/"Documents"/f"new w{k}"/f"n{i}.txt")
    ps=sorted((pc/"Pictures").rglob("IMG*.jpg")); 
    for p in R.sample(ps,2): p.unlink()
    p=ps[-1-k]; 
    if p.exists(): p.rename(p.with_name(f"renamed w{k} {p.name}"))
def diff(want,got,name=""):
    miss=[k for k in want if k not in got]; bad=[k for k in want if k in got and got[k]!=want[k]]; extra=[k for k in got if k not in want]
    print(f"## {name}: want {len(want)} got {len(got)} missing {len(miss)} differ {len(bad)} extra {len(extra)}")
    for t,l in (("missing",miss),("differ",bad),("extra",extra)):
        for x in l[:6]: print("   ",t,x)
    return miss,bad,extra
