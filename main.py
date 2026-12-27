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
def many():
    M=Path("C:/Work/Many"); DB2="C:/Work/many.brodalf"; t=time.time()
    for f in range(10000):
        d=f"C:\\Work\\Many\\y{f%100}\\d{f}"; os.makedirs(d)
        for i in range(20):
            with open(f"{d}\\f{i}.txt","w") as o: o.write(f"{f}/{i}\n")
    print("200,000 files made in",round(time.time()-t),"s")
    def timed(exe,*a):
        t=time.time(); r=subprocess.run([exe,*a],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); return round(time.time()-t,2),r.returncode,r.stdout.decode("utf8","replace")
    for fs in ("ntfs","exfat"):
        x=Drive("Many"+fs[0].upper(),fs=fs,mb=5000,unit=4096)
        for exe,db in ((OLD,f"C:/Work/old-{fs}.brodalf"),(CLI,f"C:/Work/new-{fs}.brodalf")):
            name="old" if exe==OLD else "new"
            cli("new",db,M,quiet=True); cli("target",db,"1",quiet=True); cli("option",db,"reserve_mb","0",quiet=True)
            print(fs,name,"set up",timed(exe,"drive",db,x.root,name+fs[0],"--yes")[1])
            s,rc,o=timed(exe,"backup",db,name+fs[0],"--scan"); print(fs,name,"first backup",s,"s exit",rc); print(o[-700:] if rc else "")
            print(fs,name,"warm backups",[timed(exe,"backup",db,name+fs[0])[0] for _ in range(4)],"need",[timed(exe,"need",db)[0] for _ in range(3)])
            c=[];n=[]
            for _ in range(3):
                x.unplug(); x.plug(); time.sleep(3); c.append(timed(exe,"backup",db,name+fs[0])[0])
                x.unplug(); x.plug(); time.sleep(3); n.append(timed(exe,"need",db)[0])
            print(fs,name,"cold backups",c,"cold need",n)
        v=next(Path(x.root).glob("BRODALF/*/Many/y7/d1007")); 
        for v in Path(x.root).glob("BRODALF/*/Many/y7/d1007"): shutil.rmtree(v)
        x.unplug(); x.plug(); time.sleep(3); print(fs,"new, cold, a folder deleted:",timed(CLI,"backup",f"C:/Work/new-{fs}.brodalf","new"+fs[0]))
        x.delete()
for f in (setup,in_window,later,many): step(f)
