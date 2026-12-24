from lab import *
import traceback, time, random, os
import fuzz
T0=time.time()
def many():
    r=r"C:\big\Many"; R=random.Random(1); t=time.time()
    for i in range(500):
        os.makedirs(rf"{r}\d{i//25}\s{i}")
        for j in range(100): open(rf"{r}\d{i//25}\s{i}\file {i}-{j}.txt","wb").write(b"%d %d "%(i,j)+R.randbytes(R.randint(100,3000)))
    print("made 50000 files",time.time()-t); db=r"C:\big\big.brodalf"
    d=Drive("Big1",mb=3000); e=Drive("Big2",fs="exfat",mb=3000)
    cli("option",db) if 0 else None
    def T(*a):
        t=time.time(); c,o=cli(*a,quiet=True); print(f"TIME {time.time()-t:7.2f}s exit {c}: {' '.join(map(str,a))}\n   {o.strip()[-300:]}")
    T("new",db,r); T("scan",db); T("scan",db); T("drive",db,d.root,"Big1"); T("backup",db,d.root); T("backup",db,d.root); T("drive",db,e.root,"Big2"); T("backup",db,e.root)
    for c in (("scan",),("status",),("need",),("at-risk",),("sets",),("pending",),("preview",d.root),("backup",d.root),("backup","--plugged"),("restore-plan",),("restore-plan","--dest",r"C:\big\r"),("tree",),("search","file 77-7"),("export",r"C:\big\l.csv"),("verify",d.root,"--unread"),("verify",d.root,"--unread"),("restore",r"C:\big\r"),("restore",r"C:\big\r"),("restore",r,"--root","Many")): T(c[0],db,*c[1:])
    a=App(db,wait=1); 
    for i in range(6): a.shot(f"big{i}"); time.sleep(2)
    for k in ("^2","^3","^4","^5","^6","^1"):
        t=time.time(); a.keys(k); a.win.wait_for_idle() if hasattr(a.win,"wait_for_idle") else None
        import ctypes; r2=ctypes.c_size_t(); ok=ctypes.windll.user32.SendMessageTimeoutW(a.win.handle,0,0,0,2,20000,ctypes.byref(r2)); print("TAB",k,round(time.time()-t,2),"ok" if ok else "HUNG"); a.shot("bigtab"+k[1])
    a.close(); d.delete(); e.delete()
try: pass
except Exception: traceback.print_exc(file=sys.stdout)
seeds=0
for seed in range(51,99):
    if time.time()-T0>16*60: break
    for mode,spec in (("mixed",[("Red","ntfs",900,False),("Safe","exfat",700,True),("Small","fat32",100,False),("Gold","ntfs",300,False)]),):
        import lab; lab._given.clear(); fuzz.WDrive.n = 0
        W=rf"C:\fz\s{seed}"; os.makedirs(W); lf=open(OUT/f"fuzz{seed}.txt","w",encoding="utf-8")
        f=fuzz.Fuzz(seed,W,CLI,mode,log=lf); f.moved={}; f.okchange=set(); f.cutyank=set(); f.encbad=set(); f.allrot=set()
        try: f.go(12,spec)
        except Exception: traceback.print_exc(file=sys.stdout); traceback.print_exc(file=lf)
        for d in f.drives:
            try: d.delete()
            except Exception as e: print(e)
        lf.close(); sys.stdout.flush()
