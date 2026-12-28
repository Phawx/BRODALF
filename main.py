from lab import *
import traceback, shutil, hashlib
W=Path("C:/work"); shutil.rmtree(W,ignore_errors=True); W.mkdir()
def step(f):
    print("\n##########", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    sys.stdout.flush()
def wr(p,t): p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
def copies(d): return sorted(str(p)[3:] for p in Path(d.root).rglob("*") if p.is_file() and "\\Home\\" in str(p))
def rob(a,b,*o): print("### copy",a,"->",b,o); subprocess.run(["robocopy",a,b,"/E","/XD","System Volume Information","$RECYCLE.BIN","/NFL","/NDL","/NJH","/NJS","/COPY:DAT",*o],stdout=subprocess.DEVNULL)
def dlgs(app,name):
    app.shot(name)
    for w in app.dialogs():
        try:
            print("DIALOG",repr(w.window_text()),w.class_name())
            for c in app.uia(w).descendants():
                t=c.window_text()
                if t: print("   ",c.element_info.control_type,repr(t))
        except Exception as e: print("  ?",e)
def press(app,text):
    for w in app.dialogs():
        for c in app.uia(w).descendants(control_type="Button"):
            if c.window_text().replace("&","").startswith(text):
                try: c.invoke()
                except Exception: c.click_input()
                time.sleep(2); print("pressed",text); return True
    print("no button",text); return False
def bar(app):
    print("--- main window texts"); 
    for c in app.win.descendants():
        t=c.window_text()
        if c.is_visible() and t and len(t)>12: print("  ",c.class_name(),repr(t[:500]))
def base(n):
    h=W/n/"Home"; db=W/n/"my.brodalf"
    for i in range(5): wr(h/f"docs/d{i}.txt",f"doc {i} "*(50+i))
    wr(h/"docs/letter.txt","the only letter")
    cli("new",db,h); cli("scan",db); return h,db
def lost(n="p",unchecked=False):
    h,db=base(n); old=Drive("OldWD",mb=1200); new=Drive("NewSG",mb=2400)
    cli("drive",db,old.root,"Red"); cli("backup",db,old.root); rob(old.root,new.root); old.unplug()
    if unchecked:
        z=next(Path(new.root).rglob("d0.txt")); z.write_bytes(bytes(z.stat().st_size))
    else: cli("check",db,new.root)
    wr(h/"docs/after.txt","written after the move"); cli("backup",db,new.root,"--scan"); cli("need",db); new.unplug()
    print("=== PC lost"); shutil.rmtree(h); 
    for f in db.parent.glob("my.brodalf*"): f.unlink()
    old.plug(); cli("recover",old.root,db); cli("restore",db,h); wr(h/"docs/precious.txt","precious, new pc"); cli("backup",db,old.root,"--scan"); (h/"docs/precious.txt").unlink(); cli("scan",db); old.unplug()
    print("=== the new disk turns up"); new.plug()
    if not unchecked:
        a=App(db,wait=10); dlgs(a,n+"1"); bar(a)
        for t in ("Bring in","Bring it in"):
            if press(a,t): break
        time.sleep(4); dlgs(a,n+"2"); bar(a); a.close()
    cli("take-in",db,new.root); cli("catch-up",db); cli("check",db,new.root) if not unchecked else None; cli("backup",db,new.root,"--scan"); cli("need",db); cli("status",db); cli("drives",db); cli("deleted",db)
    a=App(db,wait=8); a.keys("^3"); time.sleep(2); dlgs(a,n+"3"); bar(a); a.close()
    print("precious on new:",[p for p in copies(new) if "precious" in p])
    old.plug(); print("precious on old:",[p for p in copies(old) if "precious" in p])
    ps(f"Format-Volume -DriveLetter {old.letters[0]} -FileSystem NTFS -NewFileSystemLabel Spare -Force -Confirm:$false")
    cli("deleted",db); cli("restore",db,W/(n+"-out"),"--deleted"); old.delete(); new.delete()
def lost2(): lost("q",True)
for f in (lost,lost2): step(f)
