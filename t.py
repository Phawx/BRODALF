import os,sys,time,hashlib,subprocess,traceback,ctypes,random,shutil,threading
from pathlib import Path
from lab import *
LP=lambda p:"\\\\?\\"+os.path.abspath(p) if not str(p).startswith("\\\\?\\") else str(p)
T0=time.time()
def step(name):
    def w(f):
        print(f"\n######## {name}  (t={time.time()-T0:.0f}s)",flush=True)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
        return f
    return w
def wr(p,data,mt=None):
    p=LP(p) if not str(p).startswith("\\\\?\\") else str(p)
    os.makedirs(os.path.dirname(p),exist_ok=True)
    with open(p,"wb") as f:f.write(data if isinstance(data,bytes) else data.encode())
    if mt: os.utime(p,(mt,mt))
def sha(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        while b:=f.read(1<<20):h.update(b)
    return h.hexdigest()
def tree(root):
    root="\\\\?\\"+os.path.abspath(root); r={}
    for d,ds,fs in os.walk(root):
        for x in fs:
            p=d+"\\"+x
            try:r[p[len(root):].strip("\\")]=sha(p)
            except Exception as e:r[p[len(root):].strip("\\")]="ERR "+str(e)[:80]
    return r
def cmp(a,b,what=""):
    A,B=tree(a),tree(b)
    miss=[k for k in A if k not in B];ex=[k for k in B if k not in A];df=[k for k in A if k in B and A[k]!=B[k]]
    print(f"CMP {what}: {len(A)} vs {len(B)}; missing {len(miss)} {miss[:12]!a}; extra {len(ex)} {ex[:8]!a}; differ {len(df)} {df[:8]!a}")
class PMC(ctypes.Structure):
    _fields_=[("cb",ctypes.c_uint32),("pf",ctypes.c_uint32)]+[(n,ctypes.c_size_t) for n in "pws ws qpp qp qnp qnpp pfu ppfu".split()]
def mem(h):
    m=PMC();m.cb=ctypes.sizeof(m);ctypes.windll.kernel32.K32GetProcessMemoryInfo(ctypes.c_void_p(int(h)),ctypes.byref(m),m.cb)
    return m.pws/1e6,m.ppfu/1e6
def tcli(*a,show=600,inp=None,timeout=1200):
    t=time.time()
    p=subprocess.Popen([CLI,*map(str,a)],stdin=subprocess.PIPE if inp else subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    try:o=p.communicate(inp.encode() if inp else None,timeout=timeout)[0].decode("utf8","replace")
    except subprocess.TimeoutExpired:p.kill();o="TIMEOUT "+p.communicate()[0].decode("utf8","replace")[-500:]
    dt=time.time()-t;a1,a2=mem(p._handle)
    print(f"TIME {dt:7.2f}s peakWS {a1:6.0f}MB commit {a2:6.0f}MB exit {p.returncode} :: {' '.join(map(str,a))}")
    if show:print("   | "+"\n   | ".join((o if len(o)<=show else o[:show//2]+"\n.....\n"+o[-show//2:]).rstrip().splitlines()))
    sys.stdout.flush();return p.returncode,o
