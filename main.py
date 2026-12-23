from lab import *
import os, shutil, time, traceback
P=Path("C:/Users/Public/Documents/Work"); DB=Path("C:/Users/Public/family.brodalf"); D={}
def wr(n,t): (P/n).parent.mkdir(parents=True,exist_ok=True); (P/n).write_text(t,encoding="utf-8")
def step(f):
    print("\n######", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc()
def weeks():
    for i in range(60): wr(f"doc{i}.txt",f"first {i}")
    cli("new",DB,P); cli("scan",DB,quiet=True)
    D["Red"]=Drive("Red",fs="ntfs",mb=1200); D["Blue"]=Drive("Blue",fs="exfat",mb=1200)
    cli("drive",DB,D["Red"].root,"Red"); cli("drive",DB,D["Blue"].root,"Blue"); cli("backup",DB,"--plugged"); D["Red"].unplug()
    for w in range(5):
        for i in range(w*6,w*6+6): wr(f"doc{i}.txt",f"week {w} edit {i}")
        cli("backup",DB,"Blue","--scan")
    D["Red"].plug(); cli("need",DB); cli("preview",DB,"Red")
def blue_dies():
    D["Blue"].unplug(); cli("drive-lost",DB,"Blue","broken","--yes"); cli("scan",DB); cli("need",DB); r=cli("backup",DB,"--plugged"); print("EXIT",r[0])
    app=App(DB,wait=9)
    try:
        app.shot("h1-open")
        app.button("Back up"); time.sleep(1); app.shot("h2-backup-menu"); app.keys("{DOWN}{ENTER}"); time.sleep(5); app.shot("h3-after-press")
        for w in app.dialogs(): print(app.texts(w))
        try: print([c.window_text() for c in app.uia(app.dialogs()[0]).descendants()][:40])
        except Exception as x: print(x)
        app.keys("{ESC}")
    finally: app.close()
    cli("restore",DB,"C:/back","--changed"); print(Path("C:/back/doc0.txt").read_text() if Path("C:/back/doc0.txt").exists() else "none", "| on the PC:", (P/"doc0.txt").read_text())
def damaged_newer():
    cli("backup",DB,"--plugged","--accept-changes"); a=next(Path(D["Red"].root+"BRODALF").glob("*-*-*")); p=a/".versions/Work/doc0.v2.txt"; print(p, p.exists())
    b=bytearray(p.read_bytes()); b[0]^=1; os.chmod(p,0o666); p.write_bytes(b)
    cli("check",DB,"Red"); cli("at-risk",DB); cli("preview",DB,"Red"); cli("backup",DB,"Red"); print(sorted(x.name for x in p.parent.iterdir() if x.name.startswith("doc0.")), p.read_bytes())
    shutil.rmtree(a/".versions"); cli("check",DB,"Red"); cli("backup",DB,"Red")
for f in (weeks,blue_dies,damaged_newer): step(f)
