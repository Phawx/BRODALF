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
def fmt(d,l): ps(f"Format-Volume -DriveLetter {d.letters[0]} -FileSystem NTFS -NewFileSystemLabel {l} -Force -Confirm:$false")
def show(a,n):
    a.keys("^3"); time.sleep(2)
    try: a.button("2 warnings") 
    except Exception:
        try: a.button("1 warning")
        except Exception as e: print(e)
    time.sleep(1); dlgs(a,n); bar(a)
    try: a.win.set_focus()
    except Exception: pass
    try: a.menu("Tools->Drives...")
    except Exception as e: print("menu",e)
    try: a.button("Drives..."); time.sleep(2); dlgs(a,n+"-drives"); press(a,"Details"); time.sleep(1); dlgs(a,n+"-details"); press(a,"Close"); press(a,"Close")
    except Exception as e: print("drives",e)
def spare():     # j: spare copy in a drawer, drive used on, PC lost, recovered from the spare in the window's own database
    h,db=base("j"); red=Drive("RedWD",mb=1200); sp=Drive("SpareSG",mb=2400)
    cli("drive",db,red.root,"Red"); cli("backup",db,red.root); rob(red.root,sp.root); sp.unplug(); 
    wr(h/"docs/thesis.txt","months of work since the copy"); cli("backup",db,red.root,"--scan"); red.unplug()
    print("=== PC lost"); shutil.rmtree(h)
    for f in db.parent.glob("my.brodalf*"): f.unlink()
    sp.plug(); cli("recover",sp.root,db); cli("restore",db,h); cli("scan",db)
    a=App(db,wait=10); dlgs(a,"j1"); press(a,"Check it now"); time.sleep(6); dlgs(a,"j2"); show(a,"j3"); a.close()
    cli("need",db); cli("drives",db); cli("status",db); cli("deleted",db)
    red.plug(); a=App(db,wait=12); dlgs(a,"j4"); press(a,"Bring in"); time.sleep(5); dlgs(a,"j5"); show(a,"j6"); a.close(); cli("drives",db); print("thesis on red:",[p for p in copies(red) if "thesis" in p]); red.delete(); sp.delete()
def twopcs():    # k
    h,db=base("k"); old=Drive("OldWD",mb=1200); new=Drive("NewSG",mb=2400); lap=W/"k"/"laptop.brodalf"; hl=W/"k"/"Laptop"/"Home"
    cli("drive",db,old.root,"Red"); cli("backup",db,old.root); rob(old.root,new.root); old.unplug()
    print("=== laptop"); cli("recover",new.root,lap); cli("restore",lap,hl); cli("root-move",lap,"Home",hl); cli("check",lap,new.root); wr(hl/"docs/laptop.txt","written on the laptop"); cli("backup",lap,new.root,"--scan"); new.unplug()
    print("=== desktop"); old.plug(); wr(h/"docs/precious.txt","precious, desktop"); cli("backup",db,old.root,"--scan"); (h/"docs/precious.txt").unlink(); cli("scan",db); old.unplug(); new.plug()
    a=App(db,wait=10); dlgs(a,"k1"); press(a,"Bring in"); time.sleep(4); dlgs(a,"k2"); show(a,"k3"); a.close()
    cli("deleted",db); cli("check",db,new.root); cli("drives",db); cli("deleted",db)
    old.plug(); print("precious on old:",[p for p in copies(old) if "precious" in p]); fmt(old,"Spare"); cli("restore",db,W/"k-out","--deleted"); old.delete(); new.delete()
def merged():
    h,db=base("m"); red=Drive("Red",mb=1200); big=Drive("Big",mb=2400)
    cli("drive",db,red.root,"Red"); cli("backup",db,red.root); (h/"docs/letter.txt").unlink(); cli("scan",db); 
    cli("drive",db,big.root,"Big"); cli("backup",db,big.root); big.unplug(); big.plug(); rob(red.root,big.root,"/XC","/XN","/XO"); big.unplug(); fmt(red,"Red")
    cli("drive",db,red.root,"Red","--wiped","Red","--yes")
    a=App(db,wait=10); dlgs(a,"m1"); bar(a)
    try: a.button("Decide..."); time.sleep(2); dlgs(a,"m2"); press(a,"Close")
    except Exception as e: print(e); dlgs(a,"m2")
    a.close(); cli("deleted",db)
    big.plug(); a=App(db,wait=10); dlgs(a,"m3"); bar(a); a.close(); cli("deleted",db); cli("restore",db,W/"m-out","--deleted"); red.delete(); big.delete()
for f in (spare,twopcs,merged): step(f)
