from lab import *
import random
RAW=str(HERE/"raw.exe"); B=str(HERE/"bench_copy.exe"); SRC="D:\\src"
def x(*a,env=None,keep=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); o=r.stdout.decode("utf8","replace").strip()
    if keep: o="\n".join(l for l in o.split("\n") if any(k in l for k in keep))
    print("  "+o.replace("\n","\n  "),flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def av(on): ps(f"Set-MpPreference -DisableRealtimeMonitoring ${'false' if on else 'true'}"); time.sleep(2)
def go(drive,dest,env):
    print(" --",drive,dest,env,flush=True); x(B,"run",SRC,drive,dest,20000,8192,0,env={"BENCH_IO":"CD",**env},keep=("ms ","writes","failed","copied","restored ")); rm(drive); rm(dest); ps("Write-VolumeCache D; Write-VolumeCache C")
def robo(dst,mt):
    t=time.time(); subprocess.run(["robocopy",SRC,dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {dst[0]}"); print(f"  robocopy {dst} /MT:{mt} {a*1000:.0f} ms, with flush {1000*(time.time()-t):.0f}",flush=True); rm(dst)
av(False)
OLD={"BENCH_AHEAD":"99999999","BENCH_WRITERS":"2"}; W8={"BENCH_AHEAD":"99999999","BENCH_WRITERS":"8"}
CPU={"BENCH_LOWMODE":"1"}; OFF={"BENCH_LOW":"0"}
def raws(p):
    robo(p,8); x(RAW,SRC,p,8,"raF",1); rm(p); x(RAW,SRC,p,8,"ratgvlf",4096); rm(p)
go("D:\\drv","D:\\r",OLD)
raws("D:\\t")
for v in (OLD,{**OLD,**OFF},{**W8,**OFF},{**W8,**CPU},W8): go("D:\\drv","D:\\r",v)
raws("C:\\t")
for v in (OLD,{**OLD,**OFF},{**W8,**OFF},{**W8,**CPU}): go("D:\\drv","C:\\r",v)
raws("C:\\t")
for d in "CD":
    with open(d+":\\big.bin","wb") as f:
        z=random.randbytes(1<<26)
        for k in range(16): f.write(z)
def probe(d,what,fn):
    os.makedirs(d+":\\pr",exist_ok=True); p=subprocess.Popen([str(HERE/"probe.exe"),d+":\\pr",d+":\\big.bin"],stdout=subprocess.PIPE); time.sleep(.5); fn(); open(d+":\\pr\\stop","w").close(); print("  PROBE",d,what,p.communicate()[0].decode().strip(),flush=True); time.sleep(1)
for d in "DC":
    probe(d,"idle",lambda: time.sleep(5))
    for n,v in (("old",OLD),("8 writers, low off",{**W8,**OFF}),("8 writers, cpu low",{**W8,**CPU})): probe(d,n,lambda: go("D:\\drv",d+":\\r",v))
    probe(d,"robocopy",lambda: robo(d+":\\t",8))
