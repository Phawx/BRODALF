from lab import *
import shutil
RAW=str(HERE/"raw.exe"); OLD=str(HERE/"bench_old.exe"); NEW=str(HERE/"bench_new.exe")
def x(*a,env=None,keep=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); o=r.stdout.decode("utf8","replace").strip()
    if keep: o="\n".join(l for l in o.split("\n") if any(k in l for k in keep))
    print("  "+o.replace("\n","\n  "),flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def go(what,src,n,drive,dest):
    for b,env in ((OLD,{"BENCH_AHEAD":"99999999","BENCH_WRITERS":"2","BENCH_LOWMODE":"0"}),(NEW,{})):
        print(" --",what,"before" if b==OLD else "after",flush=True); x(b,"run",src,drive,dest,n,8192,0,env=env,keep=("ms ","failed")); rm(drive); rm(dest); ps("Write-VolumeCache D; Write-VolumeCache C")
def robo(src,dst,mt):
    t=time.time(); subprocess.run(["robocopy",src,dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {dst[0]}"); print(f"  robocopy {src} {dst} /MT:{mt} {a*1000:.0f} ms, with flush {1000*(time.time()-t):.0f}",flush=True); rm(dst)
print("Defender on:",ps("(Get-MpComputerStatus).RealTimeProtectionEnabled").strip())
V=Drive("Vol",fs="ntfs",mb=4000); T=V.root
x(NEW,"run","D:\\src",T+"w","D:\\w",100000,8192,0,keep=("ms ",)); rm(T+"w"); rm("D:\\w")
go("100,000 files on D:, drive a virtual disk on C:, restored to C: (the judge's)","D:\\src",100000,T+"drv","C:\\r")
robo("D:\\src",T+"t",8); robo("D:\\src","C:\\t",8)
x(RAW,"D:\\src","C:\\t",8,"ratgvlf",4096); rm("C:\\t"); x(RAW,"D:\\src","C:\\t",8,"raF",1); rm("C:\\t")
x(RAW,"D:\\src",T+"t",8,"ratgvlf",4096); rm(T+"t"); x(RAW,"D:\\src",T+"t",8,"raF",1); rm(T+"t")
go("100,000 files on D:, drive and restore on D:","D:\\src",100000,"D:\\drv","D:\\r")
robo("D:\\src","D:\\t",8); x(RAW,"D:\\src","D:\\t",8,"ratgvlf",4096); rm("D:\\t"); x(RAW,"D:\\src","D:\\t",8,"raF",1); rm("D:\\t")
