import hashlib, os, random, shutil, subprocess, sys, time, traceback
from pathlib import Path
from lab import *
W=Path("C:/w"); W.mkdir(exist_ok=True)
def step(name,f,*a):
    print("\n=====",name,"=====",flush=True)
    try: return f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
def sha(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        while b:=f.read(1<<20): h.update(b)
    return h.hexdigest()
def tree(top):
    r={}
    for d,ds,n in os.walk(top):
        if "System Volume Information" in ds: ds.remove("System Volume Information")
        for x in n:
            p=os.path.join(d,x); r[os.path.relpath(p,top).replace("\\","/")]=sha(p)
    return r
def shas(top):
    s={}
    for k,v in tree(top).items(): s.setdefault(v,[]).append(k)
    return s
def make(top,small,big,mb,rnd):
    for i in range(small):
        p=Path(top)/f"docs/f{i//20}/n{i}.txt"; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(rnd.randbytes(rnd.randrange(10,9000)))
    for i in range(big):
        p=Path(top)/f"pics/p{i}.jpg"; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(rnd.randbytes(mb<<20))
def bg(*a,env=None):
    e=dict(os.environ); e.update(env or {})
    print("$ (background)",*a)
    return subprocess.Popen([CLI,*map(str,a)],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=e)
def done(p,t=300):
    try: o=p.communicate(timeout=t)[0].decode("utf-8","replace")
    except subprocess.TimeoutExpired: p.kill(); o="HUNG\n"+p.communicate()[0].decode("utf-8","replace")
    print(o); print("[exit",p.returncode,"]"); return p.returncode,o
def compare(what,want,got):
    miss=[k for k in want if k not in got]; diff=[k for k in want if k in got and got[k]!=want[k]]; extra=[k for k in got if k not in want]
    print(f"COMPARE {what}: want {len(want)} missing {len(miss)} {miss[:6]} different {len(diff)} {diff[:6]} extra {len(extra)} {extra[:6]}",flush=True)
def held(what,pc,*drives):
    have=set()
    for d in drives: have|=set(shas(d))
    no=[k for k,v in tree(pc).items() if v not in have]; print(f"HELD {what}: {len(no)} files of the PC not on those drives {no[:8]}",flush=True)

def used(root): return shutil.disk_usage(root).used
def when(p,root,mb,t=60):
    """wait till the drive got mb more than now"""
    u=used(root); e=time.time()+t
    while time.time()<e and p.poll() is None:
        if used(root)-u>=mb<<20: return True
        time.sleep(.01)
    print("(ended before the cut)"); return False
def kill(p): print("** killed"); p.kill()
def edit(pc,rnd,n,tag,mb=0):
    fs=sorted(tree(pc))
    for i in range(n):
        f=rnd.choice(fs); p=pc/f
        if not p.exists(): continue
        k=rnd.random()
        if k<.6: p.write_bytes((tag+str(i)).encode()+rnd.randbytes(rnd.randrange(3000) if "docs" in f or not mb else mb<<20))
        elif k<.7: p.unlink()
        elif k<.9: p.rename(p.with_name("ren-%s-%d-%s"%(tag,i,p.name)))
        else: p.with_name("new-%s-%d.txt"%(tag,i)).write_bytes(tag.encode()+rnd.randbytes(5000))
