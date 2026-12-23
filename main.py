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
go("D:\\drv0","D:\\r0",{"BENCH_AHEAD":"99999999","BENCH_WRITERS":"2"})
OLD={"BENCH_AHEAD":"99999999","BENCH_WRITERS":"2"}
V=[OLD,{"BENCH_AHEAD":"99999999","BENCH_WRITERS":"8"},{"BENCH_WRITERS":"8"},{"BENCH_WRITERS":"4"},{"BENCH_WRITERS":"16"},{"BENCH_WRITERS":"8","BENCH_READERS":"16"},{"BENCH_WRITERS":"8","BENCH_READERS":"32"},{"BENCH_WRITERS":"8","BENCH_AHEAD":"256"},{"BENCH_WRITERS":"8","BENCH_AHEAD":"1024"}]
for rnd in range(2):
    robo("D:\\t",8); x(RAW,SRC,"D:\\t",8,"raF",1); rm("D:\\t"); x(RAW,SRC,"D:\\t",8,"atgvlf",4096); rm("D:\\t")
    for v in V: go("D:\\drv","D:\\r",v)
for rnd in range(2):
    robo("C:\\t",8); x(RAW,SRC,"C:\\t",8,"raF",1); rm("C:\\t"); x(RAW,SRC,"C:\\t",8,"atgvlf",4096); rm("C:\\t")
    for v in (OLD,{"BENCH_WRITERS":"8"},{"BENCH_WRITERS":"16"}): go("D:\\drv","C:\\r",v)
