from lab import *
import shutil, string
print(ps("Get-PhysicalDisk | ft FriendlyName,MediaType,Size -AutoSize; Get-Volume | ft DriveLetter,FileSystem,Size,SizeRemaining -Auto; (Get-MpComputerStatus).RealTimeProtectionEnabled; (Get-CimInstance Win32_Processor).Name; [Environment]::ProcessorCount"))
RAW=str(HERE/"raw.exe"); BENCH=str(HERE/"bench_copy.exe")
def x(*a,env=None):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); print("  "+r.stdout.decode("utf8","replace").strip().replace("\n","\n  "),flush=True)
def av(on): ps(f"Set-MpPreference -DisableRealtimeMonitoring ${'false' if on else 'true'}"); time.sleep(2)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
N,AVG=20000,8192
av(False)
have=[l for l in "D" if os.path.exists(l+":\\")]
SRC=("D:\\" if have else "C:\\")+"src"
os.makedirs(SRC)
import random
random.seed(1); S=[2,5,10,20,50,100,200,413]
for i in range(N):
    d=f"{SRC}\\small\\d{i//5000:03}\\e{i//50%100:03}"
    if i%50==0: os.makedirs(d,exist_ok=True)
    with open(f"{d}\\file number {i:07}.txt","wb") as f: f.write(random.randbytes(AVG*S[i*5%8]//100))
print("made",flush=True)
def robo(dst,mt):
    t=time.time(); subprocess.run(["robocopy",SRC,dst,"/E",f"/MT:{mt}","/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t
    subprocess.run(["powershell","-NoProfile","-Command",f"Write-VolumeCache {dst[0]}"]); print(f"  robocopy /MT:{mt} {a*1000:.0f} ms, with Write-VolumeCache {1000*(time.time()-t):.0f}",flush=True)

places=[("D","D:\\t"),("C","C:\\t")]
for name,p in places:
    print("==",name,"8.3 names:",ps(f"fsutil 8dot3name query {p[:2]}").strip().replace("\n"," / "),flush=True)
    for rnd in range(2):
        for mt in (8,): robo(p,mt); rm(p)
        for t,fl,g in ((8,"aF",1),(16,"aF",1),(8,"atgvlf",4096),(8,"atgvlfN",4096),(8,"atgvlfn",4096),(8,"atgvlfb",4096),(8,"atgvlfs",4096),(8,"atgvlfm",4096),(8,"atgvlfsbN",4096),(8,"atgvlfsb",4096),(8,"atgvlfb",20000),(8,"atrgvlfsbN",4096)):
            x(RAW,SRC,p,t,fl,g); rm(p)
os.makedirs("D:\\big"); d=random.randbytes(1<<26)
for i in range(6):
    with open(f"D:\\big\\b{i}.bin","wb") as f:
        for k in range(4): f.write(d)
def dropc(): ps("Get-ChildItem D:\\big | % { $h=[System.IO.File]::Open($_.FullName,'Open','Read','ReadWrite'); $h.Close() }")
for name,p in places:
    print("== big on",name,flush=True)
    for rnd in range(2):
        for mt in ("/MT:1","/MT:8","/J"):
            t=time.time(); subprocess.run(["robocopy","D:\\big",p,"/E",mt,"/NFL","/NDL","/NJH","/NJS","/NP"],stdout=subprocess.DEVNULL); a=time.time()-t; ps(f"Write-VolumeCache {p[0]}"); print(f"  robocopy {mt} {1536/a:.0f} MB/s, with flush {1536/(time.time()-t):.0f}",flush=True); rm(p)
        for m,qd,bl in (("b",2,1024),("b",4,1024),("n",2,1024),("n",4,1024),("n",8,1024),("n",4,4096),("w",4,1024)):
            x(str(HERE/"big.exe"),"D:\\big",p,m,qd,bl); rm(p)
