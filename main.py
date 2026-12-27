from lab import *
import random, hashlib, traceback, json, msvcrt, struct
random.seed(6); import subprocess
def step(f):
    print("=====", f.__name__, time.strftime("%H:%M:%S"))
    try: f()
    except Exception: traceback.print_exc()
S={}; DB="C:/Work/my.brodalf"; D=Path("C:/Work/Documents")
def sha(p):
    try: return hashlib.sha256(open("\\\\?\\"+str(p),"rb").read()).hexdigest()
    except OSError as e: return "ERR "+str(e)
def on(d):
    r=set()
    for dd,_,fs in os.walk("\\\\?\\"+S[d].root+"BRODALF"):
        for f in fs: r.add(hashlib.sha256(open(os.path.join(dd,f),"rb").read()).hexdigest())
    return r
def judge(tag):
    t=json.loads(subprocess.run([CLI,"tree",DB,"--json"],stdout=subprocess.PIPE,stderr=subprocess.DEVNULL).stdout)
    held=on('red')|on('blue') if tag!="quick" else None; n=lies=0
    def walk(c,pre):
        nonlocal n,lies
        for x in c.get("children",[]):
            p=pre+"\\"+x["name"]
            if x["folder"]: walk(x,p); continue
            n+=1
            if x["state"] in("available","offline"):
                h=sha(p)
                if h.startswith("ERR"): print("  cannot read",p,h[:80],x["state"])
                elif h not in held: lies+=1; print("  !!! says",x["state"],"but no drive holds it as it is:",p)
            elif x["state"]!="deleted from source": print("  state:",p,x["state"])
    for r in t: walk(r,r["path"].replace("/","\\"))
    print(f"JUDGE {tag}: {n} files, {lies} called backed up that are not")
def bak(q=False): return cli("backup",DB,"--plugged","--scan","--accept-changes",quiet=q)
def setup():
    D.mkdir(parents=True)
    for i in range(3000):
        p=D/f"y{i%10}"/f"d{i%300}"/f"file {i}.txt"; p.parent.mkdir(parents=True,exist_ok=True); p.write_text(f"text {i}")
    (D/"mail").mkdir(); (D/"mail"/"outlook.pst").write_bytes(random.randbytes(3_000_000))
    (D/"locked").mkdir(); (D/"locked"/"secret.txt").write_text("v1")
    lp="\\\\?\\"+str(D)+"\\"+"\\".join(["a long folder name number %02d of this deep tree"%i for i in range(8)]); os.makedirs(lp); open(lp+"\\deep file.txt","w").write("deep")
    for n in ("trailing dot.","trailing space ","nul.txt","Ünïcödé 😀.txt","e\u0301.txt","\u00e9.txt"): open("\\\\?\\"+str(D)+"\\"+n,"w",encoding="utf8").write("odd "+n)
    open(str(D/"with stream.txt")+":notes","w").write("in the stream"); 
    ro=D/"read only hidden.txt"; ro.write_text("ro"); ps(f"attrib +r +h '{ro}'")
    S['pics']=Drive("Pics",fs="exfat",mb=1100); S['pr']=Path(S['pics'].root)/"Photos"
    for i in range(2400):
        p=S['pr']/f"album {i%60}"/f"IMG_{i:04}.jpg"; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(300_000))
    (S['pr']/"album 3"/"holiday.dat").write_bytes(random.randbytes(20*1024*1024))
    S['red']=Drive("Red",fs="ntfs",mb=2500); S['blue']=Drive("Blue",fs="fat32",mb=2500)
    cli("new",DB,D,S['pr']); cli("scan",DB); cli("drive",DB,S['red'].root,"Red","--yes",quiet=True); cli("drive",DB,S['blue'].root,"Blue","--yes",quiet=True)
    bak(); judge("first")
def quiet_exfat():
    for p in (S['pr']/"album 40"/"IMG_0040.jpg", S['pr']/"album 3"/"holiday.dat"):
        st=p.stat(); b=bytearray(p.read_bytes()); b[5000:5010]=b"0123456789"; p.write_bytes(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); print("edited, size and date kept:",p)
    for k in range(5): bak(); judge(f"quiet edit, backup {k+1}")
    cli("need",DB); cli("roots",DB)
def in_use():
    p=D/"mail"/"outlook.pst"; f=open(p,"r+b"); f.write(b"NEW MAIL"); f.flush()
    f.close()
    import ctypes; h=ctypes.windll.kernel32.CreateFileW(str(p),0xC0000000,0,None,3,0,None)   # open for itself alone, as Outlook does
    ps(f"icacls '{D/'locked'}' /deny Everyone:'(OI)(CI)F'"); 
    bak(); cli("need",DB); cli("at-risk",DB)
    a=App(DB,wait=8); a.shot("in-use"); a.close()
    ctypes.windll.kernel32.CloseHandle(h); print(ps(f"icacls '{D/'locked'}' /remove:d Everyone")); (D/"locked"/"secret.txt").write_text("v2 longer")
    bak(True); judge("after in use")
def timezone():
    print(ps("Get-TimeZone | select Id | ft -h")); ps("Set-TimeZone -Id 'Pacific Standard Time'"); print(ps("Get-Date"))
    cli("status",DB); bak(); cli("check",DB,"Blue"); ps("Set-TimeZone -Id 'UTC'"); bak(); judge("time zone")
def hand_delete():
    v=next(Path(S['blue'].root).glob("BRODALF/*/Documents/y3/d123")); w=next(Path(S['red'].root).glob("BRODALF/*/Documents/y3/d123"))
    import shutil; shutil.rmtree(v); shutil.rmtree(w); print("deleted by hand on both drives:",v)
    a=App(DB,wait=8); a.shot("hand-deleted-1"); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(12); a.shot("hand-deleted-2"); a.close(); time.sleep(1)
    for k in range(12):
        rc,o=bak(True); g=[l for l in o.splitlines() if "gone" in l]; print("backup",k+1,"exit",rc,g,[l for l in o.splitlines() if l.startswith("backup 1")])
        if g: break
def left_out():
    (D/"Private").mkdir(); (D/"Private"/"will.docx").write_text("my will"); bak(True)
    a=App(DB,wait=8); a.button("Settings"); time.sleep(1); a.shot("skip-0"); a.button("What to leave out",a.dialogs()[0]); time.sleep(1); a.shot("skip-1"); 
    for w in a.dialogs(): print(a.texts(w))
    ed=[c for w in a.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible() and "*.tmp" in c.window_text()][0]
    old=ed.window_text(); ed.set_text(old.rstrip()+"\r\nPrivate/\r\n"); a.shot("skip-2")
    w=[w for w in a.dialogs() if ed.handle in [c.handle for c in w.descendants()]][0]; 
    for n in ("Save","OK"):
        try: a.button(n,w); break
        except Exception as e: print(e)
    time.sleep(1.5); a.shot("skip-3")
    for w in a.dialogs(): print(a.texts(w))
    for w in a.dialogs():
        try: a.button("OK",w)
        except Exception as e: print(e)
    time.sleep(1); a.keys("{F5}"); time.sleep(4); a.shot("skip-4"); os.rename(D/"Private",D/"Family papers"); a.win.set_focus(); a.keys("{F5}"); time.sleep(4); a.shot("skip-5")
    (D/"Family papers"/"deed.pdf").write_text("deed")
    a.button("Settings"); a.button("What to leave out",a.dialogs()[0]); time.sleep(1); ed=[c for w in a.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible() and "*.tmp" in c.window_text()][0]
    print("the list for every root still has the line:", "Private/" in ed.window_text()); ed.set_text(old); w=[w for w in a.dialogs() if ed.handle in [c.handle for c in w.descendants()]][0]
    for n in ("Save","OK"):
        try: a.button(n,w); break
        except Exception as e: print(e)
    time.sleep(1.5); a.shot("skip-6")
    for w in a.dialogs(): print(a.texts(w))
    for w in a.dialogs():
        try: a.button("OK",w)
        except Exception as e: print(e)
    time.sleep(1); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(12); a.shot("skip-7"); a.close()
    for d in("red","blue"): print(d,[str(q) for q in Path(S[d].root).rglob("*deed*")])
    cli("search",DB,"will"); cli("search",DB,"deed"); cli("skip",DB,"--root","Documents")
def restore():
    cli("restore",DB,"C:/Work/back"); bad=0
    for r,b in ((D,"C:\\Work\\back\\Documents"),(S['pr'],"C:\\Work\\back\\Photos")):
        for dd,_,fs in os.walk("\\\\?\\"+str(r)):
            for f in fs:
                p=os.path.join(dd,f); q="\\\\?\\"+b+p[len("\\\\?\\"+str(r)):]
                if not os.path.exists(q) or open(p,"rb").read()!=open(q,"rb").read(): bad+=1; print("  not back as it is:",p, os.path.exists(q)) if bad<20 else 0
    print("restore: files not back as they are:",bad)
    print(ps("Get-Item 'C:/Work/back/Documents/with stream.txt' -Stream * | select Stream,Length | ft; Get-Item -Force 'C:/Work/back/Documents/read only hidden.txt' | select Attributes"))
for f in (setup,quiet_exfat,in_use,timezone,hand_delete,left_out,restore): step(f)
