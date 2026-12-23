from lab import *
import random
B=str(HERE/"bench_copy.exe")
def x(*a,env=None,keep=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); o=r.stdout.decode("utf8","replace").strip()
    if keep: o="\n".join(l for l in o.split("\n") if any(k in l for k in keep))
    print("  "+o.replace("\n","\n  "),flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def av(on): ps(f"Set-MpPreference -DisableRealtimeMonitoring ${'false' if on else 'true'}"); time.sleep(2)
def go(drive,dest,env,keep=("ms ","writes","failed")):
    print(" --",drive,dest,env,flush=True); x(B,"run","D:\\bsrc",drive,dest,0,8192,1536,env={"BENCH_IO":"CD",**env},keep=keep); rm(drive); rm(dest); ps("Write-VolumeCache D; Write-VolumeCache C")
def robo(dst,mt):
    t=time.time(); subprocess.run(["robocopy","D:\\bsrc",dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {dst[0]}"); print(f"  robocopy {dst} /MT:{mt} {1536/a:.0f} MB/s, with flush {1536/(time.time()-t):.0f}",flush=True); rm(dst)
av(False)
for rnd in range(2):
    go("D:\\drv","D:\\r",{"BENCH_LOWMODE":"0"}); go("D:\\drv","D:\\r",{"BENCH_LOWMODE":"1"}); go("D:\\drv","D:\\r",{"BENCH_LOW":"0"})
    for m,q in (("b",2),("b",4),("b",8),("w",2),("n",1)): x(str(HERE/"big.exe"),"D:\\bsrc\\big","D:\\t",m,q,1024); rm("D:\\t")
    robo("D:\\t",8); robo("D:\\t",1)
go("D:\\drv","C:\\r",{"BENCH_LOWMODE":"0"}); go("D:\\drv","C:\\r",{"BENCH_LOWMODE":"1"}); go("D:\\drv","C:\\r",{"BENCH_LOW":"0"}); robo("C:\\t",8)
go("D:\\drv","D:\\r",{"BRODALF_PROFILE":"1","BENCH_LOWMODE":"1"},keep=None)
