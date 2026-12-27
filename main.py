from lab import *
import traceback, shutil, hashlib
def step(f):
    print("=====", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc(); sys.stdout.flush()
PC=Path("C:/PC"); H=PC/"Home"; DB=PC/"db"/"x.brodalf"
def w(p,t): p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
def setup():
    global R,Bl
    (PC/"db").mkdir(parents=True)
    for i in range(12): w(H/"Photos"/f"p{i}.jpg",f"photo {i} "*50); w(H/"Docs"/f"d{i}.txt",f"doc {i} "*40)
    R=Drive("Red",mb=3000); Bl=Drive("Blue","exfat",mb=3000)
    cli("new",DB,H); cli("scan",DB); cli("drive",DB,R.root,"Red"); cli("drive",DB,Bl.root,"Blue"); cli("drives",DB)
    cli("backup",DB,R.root)
    (H/"Photos/p1.jpg").unlink(); shutil.rmtree(H/"Docs"); 
    cli("scan",DB); cli("deleted",DB)
def wdump(a,n):
    a.shot(n)
    for d in a.dialogs():
        print("DIALOG",n); print(a.texts(d))
        try:
            for c in a.uia(d).descendants(): 
                t=c.window_text()
                if t: print("   uia",c.element_info.control_type,repr(t)[:600])
        except Exception as e: print("uia",e)
def base():
    global a
    a=App(DB,5); print(a.menus()); print(a.texts()); wdump(a,"01-base"); a.close()
def tidied():
    global a
    os.makedirs(R.root+"Backups"); os.rename(R.root+"BRODALF",R.root+"Backups\\BRODALF")
    cli("status",DB); cli("need",DB)
    a=App(DB,6); wdump(a,"02-tidied"); print(a.texts())
    tabs=[c for c in a.win.descendants() if c.class_name()=="SysTabControl32"]
    for t in tabs:
        try:
            for i in range(t.tab_count()):
                t.select(i); time.sleep(1); a.shot(f"03-tab{i}")
        except Exception as e: print("tab",e)
    try: a.button("Set it up again"); time.sleep(2); wdump(a,"04-setupagain")
    except Exception as e: print(e)
def tidied2():
    # press what the dialog offers, up to 4 dialogs, noting each
    for k in range(4):
        ds=a.dialogs()
        if not ds: break
        d=ds[0]; print("dlg",k); print(a.texts(d))
        try:
            u=a.uia(d); bs=[b for b in u.descendants(control_type="Button") if b.window_text() not in("Close","Schließen","")]
            print([b.window_text() for b in bs]); b=[x for x in bs if not x.window_text().startswith(("Cancel","No","Don"))]
            b[0].invoke()
        except Exception as e: print("press",e); a.keys("{ENTER}")
        time.sleep(2); wdump(a,f"05-after{k}")
    wdump(a,"06-end"); print(a.texts()); a.close()
    cli("deleted",DB); cli("backup",DB,R.root); cli("restore",DB,"C:/out1","--deleted")
    print([str(p) for p in Path(R.root).rglob("p1.jpg")])
def exfatroot():
    # a data disk in exFAT, a left-out file, then other files where it was
    D=Drive("Data","exfat",mb=1500); db=PC/"db"/"e.brodalf"; r=Path(D.root)/"Stuff"
    for i in range(6): w(r/f"f{i}.txt",f"file {i}")
    w(r/"secret.txt","secret"); w(r/"Private"/"a.txt","private a")
    cli("new",db,r); cli("skip",db,"--root","Stuff","--add","/secret.txt","--add","/Private/")
    cli("scan",db); 
    ids=lambda: print({p.name:(os.stat(p).st_ino,os.stat(p).st_ctime_ns) for p in r.rglob("*")})
    ids()
    os.remove(r/"secret.txt"); w(r/"novel.txt","my novel, one"); shutil.rmtree(r/"Private"); (r/"Album").mkdir(); w(r/"Album"/"x.txt","album x"); ids()
    cli("scan",db); cli("skip",db,"--root","Stuff"); cli("tree",db)
    # a copy that keeps the date (Explorer keeps created on a move)
    w(r/"secret.txt","secret two"); cli("scan",db); ids()
    os.remove(r/"secret.txt"); 
    ps(f"Copy-Item '{r}\\f1.txt' '{r}\\taxes.txt'; (Get-Item '{r}\\taxes.txt').CreationTime")
    ids(); cli("scan",db); cli("skip",db,"--root","Stuff"); cli("tree",db)
    # rename storms on exFAT: replace a file with another of the same size and date
    a1=r/"f1.txt"; a2=r/"f2.txt"; st=os.stat(a1); os.utime(a2,ns=(st.st_atime_ns,st.st_mtime_ns)); cli("scan",db)
    os.rename(a1,r/"t"); os.rename(a2,a1); os.rename(r/"t",a2); cli("scan",db); cli("versions",db,"Stuff","f1.txt")
for f in (setup,base,tidied,tidied2,exfatroot): step(f)
