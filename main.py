from lab import *
import traceback, msvcrt, threading, ctypes, time, shutil
from ctypes import wintypes
W=Path("C:/w"); W.mkdir(exist_ok=True)
def step(f):
    print("\n=====",f.__name__); t=time.time()
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    print("-----",f.__name__,round(time.time()-t,1),"s",flush=True)
def region_lock():
    s=W/"rl"; s.mkdir(); (s/"a.txt").write_text("hello"); p=s/"mail.pst"; p.write_bytes(b"z"*300000)
    db=W/"rl.brodalf"; cli("new",db,s); 
    f=open(p,"r+b"); f.seek(1000); msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,5000)
    cli("scan",db)
    cli("scan",db,"--shadow-copy")
    cli("need",db)
    # control: file opened with no sharing
    k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=wintypes.HANDLE
    q=s/"excl.dat"; q.write_bytes(b"y"*300000)
    h=k.CreateFileW(str(q),0xC0000000,0,None,3,0x80,None); print("excl handle",h)
    cli("scan",db); cli("scan",db,"--shadow-copy")
    k.CloseHandle(wintypes.HANDLE(h)); f.seek(1000); msvcrt.locking(f.fileno(),msvcrt.LK_UNLCK,5000); f.close()
def save_while_open():
    s=W/"so"; s.mkdir(); (s/"a").write_text("1"); db=W/"so.brodalf"; cli("new",db,s); cli("scan",db)
    k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=wintypes.HANDLE
    h=k.CreateFileW(str(db),0x80000000,7,None,3,0x80,None); print("shared read handle",h)
    cli("skip",db,"--add","zzz"); 
    k.CloseHandle(wintypes.HANDLE(h)); cli("skip",db)
def race():
    s=W/"ra"; s.mkdir(); (s/"a").write_text("1"); db=W/"ra.brodalf"; cli("new",db,s,quiet=True); cli("scan",db,quiet=True)
    ok=[]; other=[]
    end=time.time()+150
    def w(k):
        i=0
        while time.time()<end:
            v=f"zz{k}-{i}-"
            r,o=cli("skip",db,"--add",v,quiet=True)
            if r==0: ok.append(v); i+=1
            elif r!=4: other.append((r,o[:300]))
    T=[threading.Thread(target=w,args=(k,)) for k in "abcd"]; [t.start() for t in T]; [t.join() for t in T]
    r,o=cli("skip",db,quiet=True); lost=[v for v in ok if v not in o]
    print("saved ok",len(ok),"lost",len(lost),lost[:20]); print("other failures",len(other),other[:3])
def renamed_folder():
    s=W/"mv"; n=6000
    for i in range(n):
        d=s/"top"/f"g{i//200:03d}"/f"p{i:05d}"; d.mkdir(parents=True); (d/f"a{i:05d}.lock").write_bytes(b""); (d/"z.txt").write_text(f"unique {i}")
    db=W/"mv.brodalf"; cli("new",db,s)
    t=time.time(); cli("scan",db); print("first scan",round(time.time()-t,1)); t=time.time(); cli("scan",db); print("rescan",round(time.time()-t,1))
    os.rename(s/"top",s/"renamed"); t=time.time(); cli("scan",db); print("SCAN AFTER RENAME",round(time.time()-t,1),"s for",2*n,"files in",n,"folders")
def many():
    s=W/"big"; n=60000
    for i in range(n):
        d=s/f"d{i//5000:03d}"/f"s{(i//100)%50:02d}"
        if i%100==0: d.mkdir(parents=True,exist_ok=True)
        (d/f"f{i:06d}.txt").write_text(f"content {i}\n")
    db=W/"big.brodalf"; cli("new",db,s); a=Drive("One",mb=3000)
    for c in (["scan",db],["scan",db],["drive",db,a.root,"One"],["backup",db,"One"],["status",db],["need",db],["at-risk",db],["roots",db],["pending",db],["tree",db],["check",db,"One"]):
        t=time.time(); r,o=cli(*c,quiet=True); print(f"{c[0]:10} {time.time()-t:7.1f}s rc={r} {o.strip().splitlines()[-1][:120] if o.strip() else ''}",flush=True)
for f in (region_lock,save_while_open,race,renamed_folder,many): step(f)
