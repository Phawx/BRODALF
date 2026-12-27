from lab import *
import traceback, shutil
PC=Path("C:/PC"); t0=time.time()
try:
    for n in (20000,40000,80000):
        H=PC/f"H{n}"; DB=PC/f"x{n}.brodalf"
        for d in range(n//100):
            p=H/f"y{d//100}"/f"folder {d}"; p.mkdir(parents=True)
            for i in range(100): (p/f"file number {i}.txt").write_bytes(b"%d "%(d*100+i)*(2+i%20))
        X=Drive(f"E{n}","exfat",mb=12000); cli("new",DB,H,quiet=True); cli("scan",DB,quiet=True); cli("drive",DB,X.root,f"E{n}",quiet=True)
        t=time.time(); subprocess.run([CLI,"backup",str(DB),X.root],stdout=subprocess.DEVNULL,timeout=200); print(n,"exFAT backup",round(time.time()-t,1),flush=True)
        t=time.time(); cli("need",DB,quiet=True); print(n,"need",round(time.time()-t,1))
        if n<80000:
            t=time.time(); subprocess.run(["robocopy",str(H),X.root+"plain","/e","/njh","/njs","/nfl","/ndl"],stdout=subprocess.DEVNULL); print(n,"robocopy",round(time.time()-t,1),flush=True)
        if time.time()-t0>230: break
except Exception: traceback.print_exc()
