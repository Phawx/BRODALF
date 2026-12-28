import os,random,time,hashlib,shutil
from pathlib import Path
from gen import *
H=lambda b:hashlib.sha256(b).hexdigest()[:16]
KS=["txt","jpg","jpg","docx","xlsx","pdf","png","csv","mp3","jpg"]
def mk(top,total,r):
    F=[]
    for i in range(total):
        p=Path(top)/("Documents" if i%2 else "Pictures")/f"d{i%5}"/f"f{i:03}.{KS[i%len(KS)]}"; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(make(KS[i%len(KS)],r)); F.append(p)
    return F
def table(top): return {str(p.relative_to(top)):H(p.read_bytes()) for p in Path(top).rglob("*") if p.is_file()}
def attack(F,r,ren,mode="head"):
    bad=set()
    for p in F:
        d=p.read_bytes(); n=min(len(d)//2,256) if mode=="head" else 0; e=d[:n]+r.randbytes(len(d)-n); bad.add(H(e))
        if ren=="random": q=p.parent/("%032x"%r.randrange(1<<128)); p.unlink()
        elif ren=="ext": q=Path(str(p)+".lockd"); p.unlink()
        else: q=p
        q.write_bytes(e)
    return bad
