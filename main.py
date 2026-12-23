from lab import *
import shutil
NEW=str(HERE/"bench_new.exe"); RD=str(HERE/"rd.exe")
def x(*a,env=None,keep=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); o=r.stdout.decode("utf8","replace").strip()
    if keep: o="\n".join(l for l in o.split("\n") if any(k in l for k in keep))
    print("  "+o.replace("\n","\n  "),flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def robo(src,dst,mt):
    t=time.time(); subprocess.run(["robocopy",src,dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {dst[0]}"); print(f"  robocopy {src} {dst} /MT:{mt} {a*1000:.0f} ms, with flush {1000*(time.time()-t):.0f}",flush=True); rm(dst)
print("Defender on:",ps("(Get-MpComputerStatus).RealTimeProtectionEnabled").strip())
V=Drive("Vol",fs="ntfs",mb=4000)
for T in ("D:\\",V.root):
    for rnd in range(2):
        for low in ("1","0"):
            x(NEW,"run","D:\\src",T+"drv","D:\\r",30000,8192,0,env={"BENCH_LOW":low},keep=("check","failed"))
            if low=="1": rm(T+"drv")
            rm("D:\\r")
        for t in (8,16,32): x(RD,T+"drv",t)
        rm(T+"drv")
