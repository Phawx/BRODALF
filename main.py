from lab import *
import hashlib, traceback, json, shutil, random, datetime
random.seed(6)
OLD=str(HERE/"old-cli.exe")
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
def german():
    ps("Set-Culture de-DE"); 
def many():
    for f in range(10000):
        d=f"C:\\Work\\Many\\y{f%100}\\d{f}"; os.makedirs(d)
        for i in range(20):
            with open(f"{d}\\f{i}.txt","w") as o: o.write(f"{f}/{i}\n")
    def timed(exe,*a):
        t=time.time(); r=subprocess.run([exe,*a],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); return round(time.time()-t,2),r.returncode,r.stdout.decode("utf8","replace")
    x=Drive("ManyE",fs="exfat",mb=5000,unit=4096); db="C:/Work/exfat.brodalf"
    cli("new",db,"C:/Work/Many",quiet=True); cli("target",db,"1",quiet=True); cli("option",db,"reserve_mb","0",quiet=True); print(timed(CLI,"drive",db,x.root,"E","--yes")[1])
    print("first backup",timed(CLI,"backup",db,"E","--scan")[:2],flush=True)
    for name,exe in (("old",OLD),("new",CLI),("old",OLD),("new",CLI)):
        print("exfat",name,"warm backups",[timed(exe,"backup",db,"E")[0] for _ in range(4)],"need",[timed(exe,"need",db)[0] for _ in range(3)])
        c=[];n=[]
        for _ in range(3):
            x.unplug(); x.plug(); time.sleep(3); c.append(timed(exe,"backup",db,"E")[0])
            x.unplug(); x.plug(); time.sleep(3); n.append(timed(exe,"need",db)[0])
        print("exfat",name,"cold backups",c,"cold need",n,flush=True)
    shutil.rmtree(next(Path(x.root).glob("BRODALF/*/Many/y7/d1007")))
    x.unplug(); x.plug(); time.sleep(3); print("exfat new, cold, a folder deleted:",timed(CLI,"backup",db,"E"))
    # the same database in the window, a big drive plugged in with a folder deleted, then backed up to
    shutil.rmtree(next(Path(x.root).glob("BRODALF/*/Many/y8/d1008"))); x.unplug()
    a=App(db,wait=12); x.plug(); time.sleep(8); a.shot("10-big-drive-plugged-in"); print(a.texts())
    a.menu("Tools->Back up to every plugged-in drive")
    for k in range(8): time.sleep(.8); a.shot(f"11-look-{k}")
    time.sleep(15); a.shot("12-backed-up"); print(a.texts()); a.close()
for f in (setup,in_window,later,many): step(f)
