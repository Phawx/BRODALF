from lab import *
import shutil, traceback
def run(*a, env=None, timeout=900):
    r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
    o=r.stdout.decode("utf8","replace").rstrip()
    print("$",*[str(x) for x in a],env or ""); print(o,f"[exit {r.returncode}]\n",flush=True); return r.returncode,o
print(ps("(Get-MpComputerStatus).RealTimeProtectionEnabled; (Get-CimInstance Win32_Processor).Name; Get-PhysicalDisk | ft FriendlyName,BusType,MediaType"))
subprocess.run(["cmake","-S","src-app","-B","b2","-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
r=subprocess.run(["cmake","--build","b2","--config","RelWithDebInfo","--parallel","--target","bench_copy"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True); print(r.stdout[-1500:])
B=str(HERE/"b2"/"RelWithDebInfo"/"bench_copy.exe")
def t(f,*a):
    s=time.time()
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
    print("---",f.__name__,round(time.time()-s,1),"s\n",flush=True)
def fs_run(fs,n,avg,big):
    w=Path("C:/bc")/fs; w.mkdir(parents=True,exist_ok=True)
    d=Drive(fs,fs=fs,mb=6000)
    run(B,"run",w/"src",d.root+"drv",w/"back",n,avg,big,env={"BRODALF_PROFILE":"1"})
    if fs=="ntfs":
        s=time.time(); subprocess.run(["robocopy",str(w/"src"),d.root+"robo","/E","/MT:16","/NFL","/NDL","/NP"],stdout=subprocess.DEVNULL); print("robocopy /MT:16 (not cold)",round(time.time()-s,2),"s",flush=True)
        s=time.time(); subprocess.run(["robocopy",str(w/"src"),d.root+"robo1","/E","/NFL","/NDL","/NP"],stdout=subprocess.DEVNULL); print("robocopy (not cold)",round(time.time()-s,2),"s",flush=True)
        run(B,"loop",w/"src",d.root+"loop1",1); run(B,"loop",w/"src",d.root+"loop8",8)
    shutil.rmtree(w,ignore_errors=True); d.delete()
def ways(fs):
    d=Drive("W"+fs,fs=fs,mb=9000); run(B,"ways",d.root+"w",8192,8192); d.delete()
t(ways,"ntfs"); t(fs_run,"ntfs",20000,8192,1024); t(fs_run,"exfat",5000,8192,512)
