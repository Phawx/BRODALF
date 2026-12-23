from lab import *
import shutil, traceback
BASE="cbd74d2a4c0af35ab8fd64068a4830ff1ff262d7"
def run(*a, env=None, timeout=900, only=None):
    r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
    o=r.stdout.decode("utf8","replace").rstrip()
    if only: o="\n".join(l for l in o.splitlines() if any(x in l for x in only))
    print("$",*[str(x) for x in a[1:]],env or ""); print(o,f"[exit {r.returncode}]\n",flush=True); return r.returncode,o
def build(src,b):
    subprocess.run(["cmake","-S",src,"-B",b,"-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
    r=subprocess.run(["cmake","--build",b,"--config","Release","--parallel","--target","bench_copy"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    print("\n".join(l for l in r.stdout.splitlines() if "warning" in l or "error" in l)[-3000:])
    return str(HERE/b/"Release"/"bench_copy.exe")
NEW=build("src-app","b-new"); OLD=None
def t(f,*a):
    s=time.time()
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
    print("---",f.__name__,*a,round(time.time()-s,1),"s\n",flush=True)
def filled(d,mb):
    # the virtual disk's file grows as it is first written to: once, before anything is measured
    b=os.urandom(1<<20)
    with open(d.root+"fill","wb") as f:
        for i in range(mb): f.write(b)
    os.remove(d.root+"fill")


w=Path("C:/bc6"); w.mkdir(exist_ok=True); d=Drive("P",fs="ntfs",mb=3000); filled(d,2700)
def go(tag,env,src):
    r=subprocess.run([NEW,"run",str(src),d.root+"drv"+tag,str(w/("back"+tag)),"20000","8192","0"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**env}); o=r.stdout.decode("utf8","replace").splitlines()
    print("=====",tag,env); print("\n".join(o),flush=True)
    shutil.rmtree(d.root+"drv"+tag,ignore_errors=True); shutil.rmtree(w/("back"+tag),ignore_errors=True)
go("cold",{},w/"src"); go("warm",{"BENCH_WARM":"1"},w/"src"); go("cold2",{"BRODALF_PROFILE":"1"},w/"src"); go("warm2",{"BENCH_WARM":"1","BRODALF_PROFILE":"1"},w/"src")
