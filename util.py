from lab import *
import hashlib, traceback, shutil, json, stat, random
LP="\\\\?\\"
def step(name, f):
    print(f"\n===== {name} =====", flush=True); t=time.time()
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    print(f"--- {name}: {time.time()-t:.1f}s", flush=True)
def lp(p): 
    p=str(p)
    return p if p.startswith("\\\\") else LP+p
def w(p, data):
    p=lp(p); os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p,"wb") as f: f.write(data if isinstance(data,bytes) else data.encode())
def sha(p):
    h=hashlib.sha256()
    with open(lp(p),"rb") as f:
        while b:=f.read(1<<20): h.update(b)
    return h.hexdigest()
def tree(root):
    r={}; root=lp(root).rstrip("\\")
    def go(d,rel):
        for e in os.scandir(d+"\\"):
            n=rel+e.name
            if e.is_symlink() or e.is_junction(): r[n]="LINK"; continue
            if e.is_dir(follow_symlinks=False): r[n+"\\"]="DIR"; go(d+"\\"+e.name,n+"\\")
            else:
                try: s=os.stat(d+"\\"+e.name); r[n]=(s.st_size,round(s.st_mtime,3),sha(d+"\\"+e.name))
                except OSError as x: r[n]=("ERR",str(x))
    go(root,""); return r
def cmp(a,b,times=2.0):
    A,B=tree(a),tree(b); bad=0
    for k in sorted(set(A)|set(B)):
        x,y=A.get(k),B.get(k)
        if x is None: print("  EXTRA  ",ascii(k),y); bad+=1
        elif y is None: print("  MISSING",ascii(k),x if isinstance(x,str) else x[:2]); bad+=1
        elif isinstance(x,tuple) and isinstance(y,tuple):
            if x[2:]!=y[2:]: print("  DIFFER ",ascii(k),x[:2],y[:2]); bad+=1
            elif len(x)==3 and abs(x[1]-y[1])>times: print("  TIME   ",ascii(k),x[1],y[1]); bad+=1
    print(f"  compare {a} -> {b}: {len(A)} vs {len(B)} entries, {bad} differences"); return bad
def held(root, src):
    "sha of every file under src that has no copy with the same bytes under root"
    H=set(v[2] for v in tree(root).values() if isinstance(v,tuple) and len(v)==3)
    m=[k for k,v in tree(src).items() if isinstance(v,tuple) and (len(v)!=3 or v[2] not in H)]
    print(f"  bytes of {src} not on {root}: {len(m)}", [ascii(x) for x in m[:30]]); return m
