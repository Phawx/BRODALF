from lab import *
import shutil
RAW=str(HERE/"raw.exe"); OLD=str(HERE/"bench_old.exe"); NEW=str(HERE/"bench_new.exe")
def x(*a,env=None,keep=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); o=r.stdout.decode("utf8","replace").strip()
    if keep: o="\n".join(l for l in o.split("\n") if any(k in l for k in keep))
    print("  "+o.replace("\n","\n  "),flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def go(what,src,n,drive,dest,envs):
    for b,env in envs:
        print(" --",what,"before" if b==OLD else "after",env,flush=True); x(b,"run",src,drive,dest,n,8192,0,env=env,keep=("ms ","failed")); rm(drive); rm(dest); ps("Write-VolumeCache D; Write-VolumeCache C")
def robo(src,dst,mt):
    t=time.time(); subprocess.run(["robocopy",src,dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {dst[0]}"); print(f"  robocopy {src} {dst} /MT:{mt} {a*1000:.0f} ms, with flush {1000*(time.time()-t):.0f}",flush=True); rm(dst)
print("Defender on:",ps("(Get-MpComputerStatus).RealTimeProtectionEnabled").strip())

O=(OLD,{"BENCH_AHEAD":"99999999","BENCH_WRITERS":"2","BENCH_LOWMODE":"0"})
for fs in ("exfat","fat32","ntfs"):
    V=Drive("V"+fs,fs=fs,mb=4000); T=V.root
    go(fs+" drive, restore onto it",fs=="x" or "D:\\src",10000,T+"drv",T+"r",(O,(NEW,{"BENCH_WRITERS":"2"}),(NEW,{"BENCH_WRITERS":"8"}),(NEW,{"BENCH_WRITERS":"2"}),(NEW,{"BENCH_WRITERS":"8"})))
    robo("D:\\src",T+"t",8); V.delete()
go("source on C:, all on C:","C:\\src",20000,"C:\\drv","C:\\r",(O,(NEW,{}),(NEW,{"BENCH_WRITERS":"16"})))
robo("C:\\src","C:\\t",8)
