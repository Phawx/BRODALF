from lab import *
import hashlib, traceback, json, shutil, random, datetime
random.seed(6)
def step(f):
    print("=====", f.__name__, time.strftime("%H:%M:%S"))
    try: f()
    except Exception: traceback.print_exc()
S={}; DB="C:/Work/my.brodalf"; D=Path("C:/Work/Documents")
def held(d):
    r=set()
    for dd,_,fs in os.walk("\\\\?\\"+S[d].root+"BRODALF"):
        for f in fs: r.add(open(os.path.join(dd,f),"rb").read()) if os.path.getsize(os.path.join(dd,f))<100000 else None
    return r
def judge(tag):
    for d in ("red","blue"):
        h=held(d); lacks=[str(p) for p in D.rglob("*") if p.is_file() and p.read_bytes() not in h]
        print(f"JUDGE {tag}: {d} lacks {len(lacks)} files", lacks[:3])
def setup():
    for i in range(5400):
        p=D/f"y{i%10}"/f"d{i%540}"/f"file {i}.txt"; p.parent.mkdir(parents=True,exist_ok=True); p.write_text(f"text {i}")
    S['red']=Drive("Red",fs="ntfs",mb=2500); S['blue']=Drive("Blue",fs="exfat",mb=2500,unit=4096)
    cli("new",DB,D); cli("scan",DB,quiet=True); cli("drive",DB,S['red'].root,"Red","--yes",quiet=True); cli("drive",DB,S['blue'].root,"Blue","--yes",quiet=True)
    cli("backup",DB,"--plugged","--scan",quiet=True); judge("first")
def folder(d): return next(Path(S[d].root).glob("BRODALF/*/Documents/y3/d123"))
def in_window():
    """as win_g2: deleted by hand on both drives, the window opened, both backed up"""
    for d in ("red","blue"): shutil.rmtree(folder(d))
    judge("deleted")
    a=App(DB,wait=8); a.shot("1-opened"); print(a.texts())
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(12); a.shot("2-backed-up"); print(a.texts()); judge("after the backup")
    # deleted while the window is open
    for d in ("red","blue"): shutil.rmtree(folder(d))
    v=next(Path(S['red'].root).glob("BRODALF/*/Documents/y5/d5/file 5.txt")); v.write_text("")
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(12); a.shot("3-open-and-deleted"); print(a.texts()); judge("deleted while open")
    # unplugged, tidied, plugged in again, seen by the window
    f=folder("red"); shutil.rmtree(f); S['red'].unplug(); time.sleep(4); a.shot("4-unplugged"); S['red'].plug(); time.sleep(10); a.shot("5-plugged-in-again"); print(a.texts())
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(12); a.shot("6-backed-up"); judge("plugged in again")
    a.close()
def later():
    """hours later the look is old, though the scan is new; a drive away for days"""
    a=App(DB,wait=8); ps("Set-Date (Get-Date).AddHours(3)"); time.sleep(2); a.win.set_focus(); a.keys("{F5}"); time.sleep(8); a.shot("7-look-is-old"); print(a.texts())
    from pywinauto import mouse
    r=a.win.rectangle(); mouse.move(coords=(r.left+150,r.top+130)); time.sleep(2); a.shot("8-tip"); a.close()
    S['blue'].unplug(); ps("Set-Date (Get-Date).AddDays(3)"); cli("need",DB); cli("status",DB); a=App(DB,wait=10); a.shot("9-blue-away-for-days"); print(a.texts())
    a.close(); ps("Set-Date (Get-Date).AddDays(-3).AddHours(-3)"); S['blue'].plug()
def many():
    for f in range(10000):
        d=f"C:\\Work\\Many\\y{f%100}\\d{f}"; os.makedirs(d)
        for i in range(20):
            with open(f"{d}\\f{i}.txt","w") as o: o.write(f"{f}/{i}\n")
    x=Drive("ManyN",fs="ntfs",mb=5000); db="C:/Work/n.brodalf"
    cli("new",db,"C:/Work/Many",quiet=True); cli("target",db,"1",quiet=True); cli("option",db,"reserve_mb","0",quiet=True); cli("drive",db,x.root,"Big","--yes",quiet=True); cli("backup",db,"Big","--scan")
    x.unplug(); x.plug(); time.sleep(3); cli("backup",db,"Big"); cli("need",db)
    shutil.rmtree(next(Path(x.root).glob("BRODALF/*/Many/y8/d1008"))); x.unplug()
    ps("Set-ItemProperty 'HKCU:\\Control Panel\\International' -Name LocaleName -Value de-DE")
    a=App(db,wait=12); x.plug(); time.sleep(8); a.shot("10-big-drive-plugged-in"); print(a.texts())
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1.5)
    a.shot("11-look")
    try: a.button("Stop"); time.sleep(3); a.shot("12-stopped"); print(a.texts()); print([a.texts(w) for w in a.dialogs()])
    except Exception as e: print("not stopped:",e)
    cli("drives",db)
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(20); a.shot("13-backed-up"); print(a.texts())
    print("the folder is back:",len(list(Path(x.root).glob("BRODALF/*/Many/y8/d1008/*"))))
    a.menu("Tools->Backup drives and extra places->Drives..."); time.sleep(1); a.shot("14-drives"); a.close()
step(many)
