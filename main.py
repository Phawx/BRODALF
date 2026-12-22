from lab import *
import traceback, threading, ctypes, time, shutil
from ctypes import wintypes
W=Path("C:/w"); W.mkdir(exist_ok=True)
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=wintypes.HANDLE
def hold(p,s,share=7):
    h=k.CreateFileW(str(p),0x80000000,share,None,3,0x80,None)
    if h in (None,-1,2**64-1): return 0
    time.sleep(s); k.CloseHandle(wintypes.HANDLE(h)); return 1
def step(f,*a):
    print("\n=====",f.__name__,*a); t=time.time()
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
    print("-----",round(time.time()-t,1),"s",flush=True)
def make(name,n):
    s=W/name/"Home"; s.mkdir(parents=True)
    for i in range(n): (s/f"f{i}.txt").write_text(f"{name} {i}\n"*5)
    db=W/(name+".brodalf"); cli("new",db,s); return s,db
def raw(line,env=None):
    r=subprocess.run(f'"{CLI}" '+line,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})})
    print("$",line); print(r.stdout.decode("utf8","replace")); print("[exit",r.returncode,"]\n"); return r.returncode
def busy():
    r=subprocess.run([str(HERE/"busy.exe")],stdout=subprocess.PIPE,stderr=subprocess.STDOUT); print(r.stdout.decode("utf8","replace"),r.returncode)
def sync_client(share,tag,fs):
    s,db=make("sync"+tag,1500); d=Drive("Red"+tag,fs=fs,mb=1200); cli("scan",db); cli("drive",db,d.root,"Red")
    stop=[0]; reads=[0]
    def w():
        last=0
        while not stop[0]:
            try: m=os.stat(db).st_mtime_ns
            except OSError: time.sleep(.02); continue
            if m!=last: last=m; reads[0]+=hold(db,.6,share)
            time.sleep(.05)
    def w2():
        "a scanner on the drive: every new file there, held for 80 ms"
        seen=set()
        while not stop[0]:
            for p in Path(d.root).rglob("*"):
                if p.is_file() and p not in seen: seen.add(p); hold(p,.08,1)
    T=[threading.Thread(target=w),threading.Thread(target=w2)]; [t.start() for t in T]
    res=[]
    for i in range(8):
        for j in range(20): (s/f"new{i}-{j}.txt").write_text(f"n{i}{j}")
        t=time.time(); r,o=cli("backup",db,"Red","--scan",quiet=True); res.append((r,round(time.time()-t,1)))
        if r: print(o[-900:])
    stop[0]=1; [t.join() for t in T]; print("SYNC CLIENT",tag,fs,": backup --scan exit codes",res,"reads",reads[0]); cli("status",db); cli("check",db,"Red")
def other_command():
    s,db=make("second",1500); d=Drive("Blue",mb=1200); cli("scan",db); cli("drive",db,d.root,"Blue")
    stop=[0]; n=[0]
    def w():
        while not stop[0]: cli("status",db,quiet=True); n[0]+=1
    T=[threading.Thread(target=w) for _ in range(2)]; [t.start() for t in T]
    res=[]
    for i in range(40):
        (s/f"new{i}.txt").write_text(f"n{i}")
        while True:
            r,o=cli("backup",db,"Blue","--scan",quiet=True)
            if r!=4: break
        res.append(r)
        if r not in (0,): print(o[-700:])
    stop[0]=1; [t.join() for t in T]; print("SECOND COMMAND: backup exit codes",res,"status runs",n[0])
def blamed():
    s,db=make("blame",30); d=Drive("Green",mb=600); cli("drive",db,d.root,"Green"); cli("backup",db,"Green","--scan")
    (s/"more.txt").write_text("more"); cli("scan",db)
    t=threading.Thread(target=hold,args=(db,40,1)); t.start(); time.sleep(.3)
    cli("backup",db,"Green"); t.join(); cli("status",db); cli("backup",db,"Green")
def usb_db():
    S=Drive("Stick",mb=800); D=Drive("Gold",mb=1500); s=W/"usb"/"Home"; s.mkdir(parents=True)
    for i in range(60): (s/f"f{i}.bin").write_bytes(os.urandom(8_000_000))
    db=S.root+"d.brodalf"; cli("new",db,s); cli("scan",db); cli("drive",db,D.root,"Gold")
    p=subprocess.Popen([CLI,"backup",db,"Gold"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    time.sleep(1.2); S.unplug(); o=p.communicate()[0].decode("utf8","replace"); print("PULLED:",o,"exit",p.returncode)
    cli("status",db); cli("new",db,s); cli("recover",D.root,db)
    app=App(db); app.shot("gone-open")
    for w in app.dialogs(): print(app.texts(w)); print(w.window_text())
    try: app.uia(app.dialogs()[0]).print_control_identifiers(depth=4)
    except Exception as e: print(e)
    S.plug()
    app.keys("{ENTER}"); time.sleep(6); app.shot("gone-after-try-again")
    cli("status",db); app.close()
    cli("backup",db,"Gold")
    S.unplug(); app=App(None,wait=5); app.shot("gone-start"); app.p.kill()
    S.plug(); app=App(db,wait=9); app.shot("open-before-pull"); S.unplug()
    app.keys("{F5}"); time.sleep(10); app.shot("pulled-under-window"); print([w.window_text() for w in app.dialogs()]); app.p.kill()
    S.delete()
def quotes():
    s,db=make("quote",5); d=Drive("Grey",mb=600); r=d.root
    raw(f'drive {db} "{r}" "Blue WD"'); raw(f'backup {db} "{r}" --scan --json'); raw(f'backup {db} "{r}"')
    raw(f'backup {db} {r[:2]}\\"'); raw(f'status {db} "{r[:2]}\\\\"')
    raw(f'versions {db} "home/F1.txt"'); raw(f'versions {db} "{s}\\f1.txt"'); raw(f'versions {db} "{str(s).upper()}\\F1.TXT"')
    raw(f'versions {db} "hme/f1.txt"'); raw(f'star {db} HOME f2.txt'); raw(f'stars {db}'); raw(f'restore {db} C:\\w\\qout --path "{s}\\f1.txt"')
    raw(f'restore {db} C:\\w\\qout2 --path "HOME/f2.txt"'); print(os.listdir("C:/w/qout"),os.listdir("C:/w/qout2"))
def earlier():
    P={"BRODALF_PASSPHRASE":"first pass phrase"}
    s,db=make("pass",20); A=Drive("Amber",mb=600); B=Drive("Birch",mb=600)
    cli("passphrase",db,env={"BRODALF_NEW_PASSPHRASE":"first pass phrase"}); cli("scan",db,env=P)
    for d,n in ((A,"Amber"),(B,"Birch")): cli("drive",db,d.root,n,"--encrypt",env=P); cli("backup",db,n,env=P)
    B.unplug(); cli("passphrase",db,env={**P,"BRODALF_NEW_PASSPHRASE":"second pass phrase"}); P={"BRODALF_PASSPHRASE":"second pass phrase"}
    cli("status",db,"Birch",env=P); cli("drives",db,env=P); cli("need",db,env=P)
    app=App(db,wait=9); app.shot("pass-main"); print(app.menus())
    for n in range(1,9): app.keys("^%d"%n); time.sleep(1.5); app.shot(f"pass-tab{n}")
    print(app.texts()); app.close()
def details():
    P={"BRODALF_PASSPHRASE":"first pass phrase"}
    s,db=make("det",20); A=Drive("Amber",mb=600); B=Drive("Birch",mb=600)
    cli("passphrase",db,env={"BRODALF_NEW_PASSPHRASE":"first pass phrase"}); cli("scan",db,env=P)
    for d,n in ((A,"Amber"),(B,"Birch")): cli("drive",db,d.root,n,"--encrypt",env=P,quiet=True); cli("backup",db,n,env=P,quiet=True)
    B.unplug(); cli("passphrase",db,env={**P,"BRODALF_NEW_PASSPHRASE":"second pass phrase"},quiet=True)
    cli("sheet",db,"C:/w/sheet.html",env={"BRODALF_PASSPHRASE":"second pass phrase"}); import re; print(re.sub("<[^>]+>"," ",open("C:/w/sheet.html",encoding="utf8").read())[-1500:])
    app=App(db,wait=9); app.keys("^3"); time.sleep(1)
    for c in app.win.descendants(class_name="SysListView32"):
        if c.is_visible(): c.set_focus(); app.keys("{HOME}{DOWN}"); break
    time.sleep(2); app.shot("det-birch"); print(app.texts()); app.menu("View->Status of every drive..."); time.sleep(2); app.shot("det-status"); app.close()
for a in ((busy,),(blamed,),(details,),(sync_client,1,"c","ntfs")): step(*a)
