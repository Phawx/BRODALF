import os,time,traceback,datetime,shutil
from lab import *
def step(f):
    print("=====",f.__name__)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
def w(p,s): os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"w").write(s)
now=lambda: datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
os.environ["BRODALF_PASSPHRASE"]=""
del os.environ["BRODALF_PASSPHRASE"]
def clone():
    db=r"C:\t\fam.brodalf"; os.makedirs(r"C:\t",exist_ok=True)
    for i in range(6): w(rf"C:\me\Docs\d{i}.txt",f"doc{i}")
    cli("new",db,r"C:\me\Docs"); cli("scan",db)
    a=Drive("Red",mb=1500); b=Drive("Blue",fs="exfat",mb=2000)
    cli("drive",db,a.root,"Red"); cli("backup",db,"Red")
    print(ps(f"robocopy {a.root} {b.root} /E /COPY:DAT /DCOPY:T /XD 'System Volume Information' '$RECYCLE.BIN' | Select-Object -Last 12"))
    cli("need",db); cli("drive",db,b.root,"Blue","--new"); cli("check",db,"Blue"); cli("need",db)
    w(r"C:\me\Docs\new.txt","new"); cli("scan",db); cli("backup",db,"--plugged"); cli("need",db); cli("status",db)
    time.sleep(1)
    app=App(db,wait=8); app.shot("clone-1"); 
    for d in app.dialogs(): print(app.texts(d)[:3000])
    print(app.texts()[:6000]); 
    try: app.keys("{ENTER}"); time.sleep(3); app.shot("clone-2")
    except Exception as e: print(e)
    app.p.kill()
    # follow the advice printed
    rc,o=cli("need",db)
    import re
    m=re.search(r"recover (\S+catalog\S+)",o)
    if m: cli("recover",m.group(1),r"C:\t\rec.brodalf"); cli("search",r"C:\t\rec.brodalf","new"); cli("tree",r"C:\t\rec.brodalf")
    a.delete(); b.delete()
def before():
    db=r"C:\t\b.brodalf"
    for i in range(4): w(rf"C:\me2\Docs\d{i}.txt",f"doc{i}")
    w(r"C:\me2\Docs\secret\s.txt","s"); os.environ["BRODALF_PASSPHRASE"]="correct horse 1"; os.environ["BRODALF_NEW_PASSPHRASE"]="correct horse 1"
    cli("new",db,r"C:\me2\Docs"); cli("target",db,"1"); cli("scan",db); a=Drive("Gold",mb=1500); cli("drive",db,a.root,"Gold"); cli("encrypt-folder",db,"Docs","secret"); cli("backup",db,"Gold"); time.sleep(1.5); T=now()
    del os.environ["BRODALF_PASSPHRASE"]; del os.environ["BRODALF_NEW_PASSPHRASE"]
    cli("restore",db,r"C:\r1","--before",T); cli("restore-plan",db,"--before",T)
    w(r"C:\me2\Docs\never.txt","x"); cli("scan",db); os.remove(r"C:\me2\Docs\never.txt"); os.remove(r"C:\me2\Docs\d1.txt"); cli("scan",db); cli("deleted",db)
    cli("restore",db,r"C:\r2","--deleted"); cli("restore",db,r"C:\r3","--deleted","--path","Docs/never.txt"); cli("restore-plan",db,"--deleted")
    cli("drive-lost",db,"Gold","lost","--yes"); cli("search",db,"d2","--json"); cli("restore-plan",db); a.unplug(); cli("restore-plan",db); cli("restore",db,r"C:\r4","--before",T); a.delete()
step(clone); step(before)
