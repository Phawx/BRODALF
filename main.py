from lab import *
import shutil, traceback, threading
from ctypes import wintypes
def run(*a, env=None, timeout=900, tail=None):
    r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
    o=r.stdout.decode("utf8","replace").rstrip()
    print("$",*[str(x).replace(str(HERE),".") for x in a],env or ""); print(o if tail is None else "\n".join(o.splitlines()[-tail:])); print(f"[exit {r.returncode}]\n",flush=True); return r.returncode,o
def step(f,*a):
    print("\n=====",f.__name__,*a); t=time.time()
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
    print("-----",round(time.time()-t,1),"s",flush=True)
B={}
def build():
    for n,opt in (("asm","ON"),("intr","OFF")):
        subprocess.run(["cmake","-S",str(HERE),"-B",str(HERE/n),"-DASM="+opt],stdout=subprocess.DEVNULL)
        run("cmake","--build",HERE/n,"--config","Release","--parallel",tail=25 if n=="asm" else 3); B[n]=HERE/n/"Release"
def T(x,n="asm"): return B[n]/(x+".exe")
def tests(): run(T("test_walk")); run(T("test_hashfast")); run(T("test_hashfast","intr"))
def hashes():
    print(ps("(Get-CimInstance Win32_Processor).Name")); run(T("bench_hashwalk"),"hash",256); run(T("bench_hashwalk","intr"),"hash",256)
def bigfile():
    W.mkdir(exist_ok=True)
    p=Path("C:/big.bin"); b=os.urandom(1<<20)
    with open(p,"wb") as f:
        for i in range(2048): f.write(b)
    run(T("bench_hashwalk"),"file",p); p.unlink()
def compare(p): run(T("test_walk"),"compare",p)
W=Path("C:/w")
def odd(root):
    r=Path(root)/"odd"; r.mkdir()
    long="\\\\?\\"+str(r)
    for n in ("dot.","space ","con","half\ud83dname","\u00fc\u00df \U0001f600.txt","a"*250): open(long+"\\"+n,"w").write("x"*len(n))
    p=long
    for i in range(30): p+="\\"+"long folder name %02d"%i; os.mkdir(p); open(p+"\\f","w").write("1")
    (r/"d").mkdir(); (r/"d"/"in").write_text("1")
    for c in (f'mklink /J "{r}\\junction" "{r}\\d"',f'mklink /D "{r}\\dirlink" "{r}\\d"',f'mklink "{r}\\filelink" "{r}\\d\\in"',f'mklink /D "{r}\\broken" nothing',
              f'attrib +h +s "{r}\\d\\in"',f'compact /c "{r}\\d\\in"',f'fsutil sparse setflag "{r}\\{"a"*250}"'): subprocess.run("cmd /c "+c,shell=False,capture_output=True)
    try: os.link(r/"d"/"in",r/"second name")
    except Exception as e: print("link",e)
    (r/"shut").mkdir(); (r/"shut"/"x").write_text("1"); subprocess.run(f'icacls "{r}\\shut" /inheritance:r /deny Everyone:(OI)(CI)F',capture_output=True)
    global keep; keep=[]
    f=open(r/"held open.log","w"); f.write("1"*5000); f.flush(); keep.append(f)
    if (r/"second name").exists(): f=open(r/"second name","a"); f.write("more"); f.flush(); keep.append(f)
    return r
def ntfs_odd():
    W.mkdir(exist_ok=True); r=odd(W); compare(r)
    # disks mounted in folders: one of its own, one inside itself, one not plugged in
    d=Drive("Mnt",mb=300); e=Drive("Gone",mb=300)
    for x,l in ((d,"mounted"),(e,"unplugged")):
        (Path(x.root)/"on it").mkdir(); (Path(x.root)/"on it"/"f").write_text("1"); (r/l).mkdir()
        print(subprocess.run(["mountvol",str(r/l),subprocess.run(["mountvol",x.root,"/L"],capture_output=True,text=True).stdout.strip()],capture_output=True,text=True))
    (Path(d.root)/"itself").mkdir(); subprocess.run(["mountvol",d.root+"itself",subprocess.run(["mountvol",d.root,"/L"],capture_output=True,text=True).stdout.strip()])
    compare(r); compare(d.root); compare(d.root+"itself")
    e.unplug(); compare(r)
    for f in keep: f.close()
    compare("\\\\localhost\\C$\\w\\odd"); d.delete()
def others():
    for fs in ("exfat","refs"):
        d=Drive(fs,fs=fs,mb=6000 if fs=="refs" else 1500); r=odd(d.root); compare(r)
        for f in keep: f.close()
        run(T("bench_hashwalk"),"make",d.root+"t",20000); run(T("bench_hashwalk"),"walk",d.root+"t"); compare(d.root+"t"); d.delete()
def big(root):
    run(T("bench_hashwalk"),"make",root,200000); print(ps("Get-PhysicalDisk | ft DeviceId,FriendlyName,BusType,MediaType; (Get-MpComputerStatus).RealTimeProtectionEnabled")); run(T("openlab"),root); run(T("bench_hashwalk"),"walk",root)
    for e in ({"LAB_NOASK":"1"},{"LAB_FULL":"1"},{"LAB_BATCH":"256"}): run(T("lab"),"walk",root,env=e)
def flat(root):
    p=Path(root); p.mkdir()
    for i in range(50000): open(p/f"file number {i}.txt","w").close()
    run(T("bench_hashwalk"),"walk",root)
def cold():
    d=Drive("Cold",mb=3000); run(T("bench_hashwalk"),"make",d.root+"t",200000)
    for w in ("1","2","4","8","old"):
        d.unplug(); d.plug(); run(T("lab"),"once",d.root+"t",w)
    d.delete()
def share():
    run(T("bench_hashwalk"),"make","C:\\w\\s",10000)
    for w in ("old","1","2","4","8","16","32"): run(T("lab"),"once","\\\\localhost\\C$\\w\\s",w)
    run(T("lab"),"once","\\\\localhost\\C$\\w\\s","4",env={"LAB_NOASK":"1"})
def real():
    for p in ("C:\\Program Files\\Git","C:\\Windows\\System32\\drivers","C:\\Users\\runneradmin\\AppData","C:\\Program Files (x86)\\Windows Kits"): run(T("test_walk"),"compare",p,timeout=200)
def branch():
    a=HERE/"src-app"; b=HERE/"b"
    subprocess.run(["cmake","-S",a,"-B",b,"-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
    run("cmake","--build",b,"--config","Release","--parallel","--target","test_blake3","test_hashfast","test_walk",tail=8)
    for t in ("test_blake3","test_hashfast","test_walk"): run(b/"Release"/(t+".exe"))
def asks():
    W.mkdir(exist_ok=True); run(T("bench_hashwalk"),"make","C:\\w\\a",100000); run(T("asklab"),"C:\\w\\a"); run(T("bench_hashwalk"),"walk","C:\\w\\a")
    d=Drive("Refs",fs="refs",mb=6000); run(T("bench_hashwalk"),"make",d.root+"a",20000); run(T("asklab"),d.root+"a"); d.delete()
if __name__=="__main__":
    step(build); step(tests)
    globals().update(others=others); STEPS=(HERE/"steps.txt").read_text().split()
    for x in STEPS: step(globals()[x],*{"big":["C:\\w\\t"],"flat":["C:\\w\\flat"]}.get(x,[]))
    sys.exit()
    for s in (sys.argv[1:] or os.environ.get("STEPS","").split() or ["ntfs_odd","others","hashes","bigfile"]): step(globals()[s])
    for s,a in ((big,"C:\\w\\t"),(flat,"C:\\w\\flat")): step(s,a)
    step(share); step(cold); step(real)
