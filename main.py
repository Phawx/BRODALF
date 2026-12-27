from lab import *
import traceback, shutil
def T(*a,**k):
    t=time.time(); r=cli(*a,**k); print(f"   took {time.time()-t:.1f} s\n",flush=True); return r
PC=Path("C:/PC"); H=PC/"Home"; DB=PC/"db"/"x.brodalf"
try:
    (PC/"db").mkdir(parents=True); import threading; threading.Timer(1080,lambda: (print('time is up',flush=True),os._exit(0))).start(); t=time.time(); n=0
    for d in range(2000):
        p=H/f"y{d//100}"/f"folder {d}"; p.mkdir(parents=True)
        for i in range(100): (p/f"file number {i}.txt").write_bytes(b"%d "%(d*100+i)*(2+i%20)); n+=1
    print("made",n,time.time()-t,flush=True)
    N=Drive("Nt",mb=8000); X=Drive("Ex","exfat",mb=12000)
    T("new",DB,H); T("scan",DB); T("scan",DB); T("drive",DB,N.root,"Nt"); T("drive",DB,X.root,"Ex")
    T("backup",DB,N.root,timeout=500); T("backup",DB,X.root,timeout=500)
    T("need",DB); T("status",DB); T("backup",DB,"--plugged"); 
    t=time.time(); os.rename(H/"y3",H/"Year three"); 
    for d in range(0,2000,10):
        p=H/(f"y{d//100}" if d//100!=3 else "Year three")/f"folder {d}"
        for i in range(0,100,2): (p/f"file number {i}.txt").write_bytes(b"edited %d"%i)
    print("10,000 edits",time.time()-t); T("scan",DB); T("preview",DB,N.root); T("backup",DB,N.root,X.root,timeout=500)
    T("backup",DB,N.root,X.root,"--accept-changes",timeout=500); T("check",DB,N.root,timeout=500)
    t=time.time(); a=App(DB,2)
    for i in range(6): a.shot(f"w{i}-{time.time()-t:.0f}s"); time.sleep(3)
    a.close()
    T("restore",DB,"C:/out",timeout=500)
except Exception: traceback.print_exc()
