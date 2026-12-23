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
subprocess.run(["git","init","-q","src-base"]); subprocess.run("git -C src-base fetch -q --depth 1 https://github.com/Phawx/brodalf "+BASE+" && git -C src-base checkout -q FETCH_HEAD",shell=True)
NEW=build("src-app","b-new"); OLD=build("src-base","b-old")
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

KEEP=("files/s","most","failed","copied","restored"," ok ")
def one(d,w,src,name,exe,n,avg,big,tag):
    print("==",name); run(exe,"run",src,d.root+f"drv{name}{tag}",w/f"back{name}{tag}",n,avg,big,only=KEEP)
    shutil.rmtree(d.root+f"drv{name}{tag}",ignore_errors=True); shutil.rmtree(w/f"back{name}{tag}",ignore_errors=True)
def ab(fs,n,avg,big,order="new old new",robo=True):
    w=Path("C:/bc")/fs; shutil.rmtree(w,ignore_errors=True); w.mkdir(parents=True,exist_ok=True)
    d=Drive("A"+fs,fs=fs,mb=3000); filled(d,2700)
    src=w/"src"
    for r,name in enumerate(order.split()): one(d,w,src,name,NEW if name=="new" else OLD,n,avg,big,r)
    if robo:
        for th in (1,16):
            s=time.time(); subprocess.run(["robocopy",str(src),d.root+f"robo{th}","/E",f"/MT:{th}","/NFL","/NDL","/NP"],stdout=subprocess.DEVNULL); a=time.time()-s
            ps(f"Write-VolumeCache {d.root[0]}"); print(f"robocopy /MT:{th}",round(a,2),"s, with a flush of the volume",round(time.time()-s,2),"s",flush=True)
            shutil.rmtree(d.root+f"robo{th}")
        run(NEW,"loop",src,d.root+"loop1",1)
    shutil.rmtree(w,ignore_errors=True); d.delete()
t(ab,"ntfs",20000,8192,0,"new old new old"); t(ab,"exfat",10000,8192,0,"new old"); t(ab,"ntfs",10,8192,1024,"new old new",False); t(ab,"exfat",10,8192,512,"new old",False)
print(ps("Set-MpPreference -DisableRealtimeMonitoring $false; Start-Sleep 5; (Get-MpComputerStatus).RealTimeProtectionEnabled"))
t(ab,"ntfs",10000,8192,0,"new old")
