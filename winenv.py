import lab, os, time, re
from pathlib import Path
W=Path("C:/e4"); W.mkdir(exist_ok=True); IS_WIN=True
def cli(*a,inp=None,env=None,lines=60,quiet=0,hide=0):
    rc,o=lab.cli(*a,inp=inp,env=env,quiet=True); o=o.replace("\r\n","\n")
    if quiet and rc==0: return rc,o
    if hide: o2=re.sub(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}","[recovery key redacted]",o)
    else: o2=o
    L=o2.rstrip().split("\n"); print("$",*a); print("\n".join(L[:lines])); 
    if len(L)>lines: print("...",len(L)-lines,"more")
    print(f"[exit {rc}]\n",flush=True); return rc,o
class D:
    n=0
    def __init__(s,name,mb=300,fs=None):
        D.n+=1; s.d=lab.Drive(name[:10],fs=fs or ("exfat" if D.n%2 else "ntfs"),mb=600)
    @property
    def root(s): return Path(s.d.root)
    def plug(s): s.d.plug()
    def unplug(s): s.d.unplug()
    def delete(s): s.d.delete()
