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
places=[("C","C:\\t")]
if have: places.append(("D","D:\\t"))
v=Drive("Vol",fs="ntfs",mb=3000); places.append(("vhdx on C",v.root+"t"))
for name,p in places:
    print("==",name,flush=True)
    for rnd in range(2):
        for mt in (1,8,32): robo(p,mt); rm(p)
        for t,fl,g in ((1,"aF",1),(4,"aF",1),(8,"aF",1),(8,"apF",1),(8,"aeF",1),(8,"atgvlf",4096),(8,"atgvdf",4096),(8,"atgvf",4096),(8,"atglf",4096),(8,"atgdf",4096),(8,"agvlf",4096),(8,"atgvlf",20000),(8,"atgvf",20000),(3,"atgvlf",4096),(16,"atgvlf",4096)):
            x(RAW,SRC,p,t,fl,g); rm(p)
av(True)
for name,p in places:
    print("== Defender on",name,flush=True)
    for mt in (8,): robo(p,mt); rm(p)
    for t,fl,g in ((8,"aF",1),(8,"atgvlf",4096),(16,"atgvlf",4096),(8,"atgvf",4096)):
        x(RAW,SRC,p,t,fl,g); rm(p)
