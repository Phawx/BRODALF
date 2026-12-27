from lab import *
import traceback, shutil
def step(f):
    print("=====", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc(); sys.stdout.flush()
def w(p,t): p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
def dump(a,n):
    a.shot(n)
    for d in a.dialogs():
        print("DIALOG",n); print(a.texts(d))
        for c in d.descendants():
            if c.class_name()=="SysListView32":
                try: print("   list:",[[c.get_item(i,j).text() for j in range(c.column_count())] for i in range(min(c.item_count(),12))])
                except Exception as e: print("   list",e)
        try:
            for c in a.uia(d).descendants():
                t=c.window_text()
                if t and c.element_info.control_type in("Text","Button","Hyperlink","CheckBox","RadioButton"): print("   uia",c.element_info.control_type,repr(t)[:900])
        except Exception as e: print("uia",e)
def mk(name,label):
    P=Path("C:/PC")/name; H=P/"Home"; db=P/"db"/"x.brodalf"; (P/"db").mkdir(parents=True)
    for i in range(30): w(H/"Photos"/"2019"/f"p{i}.jpg",f"photo {name} {i} "*50); w(H/"Docs"/f"d{i}.txt",f"doc {i} "*40); w(H/"Private"/f"s{i}.txt",f"private {i}")
    D=Drive(label,mb=3000); cli("new",db,H,quiet=True); cli("skip",db,"--add","Private/"); cli("scan",db,quiet=True); cli("drive",db,D.root,label,quiet=True); cli("backup",db,D.root,quiet=True)
    return H,db,D
def tail(a): 
    for c in a.win.descendants():
        if c.control_id() in (102,123): print("LOG" if c.control_id()==102 else "WARN",c.window_text()[-2500:])
def tidied():
    global H,db,D
    H,db,D=mk("one","Red"); shutil.rmtree(H/"Photos/2019"); cli("scan",db)
    os.makedirs(D.root+"Backups"); os.rename(D.root+"BRODALF",D.root+"Backups\\BRODALF")
    a=App(db,6); tail(a); dump(a,"10-tidied"); a.button("Drives"); time.sleep(1); dump(a,"11-drives")
    for d in a.dialogs():
        for c in d.descendants():
            if c.class_name()=="SysListView32" and c.item_count(): c.get_item(0).select(); time.sleep(1); break
    dump(a,"12-red")
    for t in ("Set it up again","Set up again","Set it up"):
        try: a.button(t,a.dialogs()[0]); print("pressed",t); break
        except Exception as e: print(e)
    time.sleep(2); dump(a,"13-ask")
    for k in range(3):
        a.keys("{LEFT}") if False else None
        done=False
        for d in a.dialogs():
            try:
                for b in a.uia(d).descendants(control_type="Button"):
                    if b.window_text().replace("&","").startswith(("Set it up","Set up","Yes","OK","Continue")): print("press",b.window_text()); b.invoke(); done=True; break
            except Exception as e: print(e)
            if done: break
        time.sleep(2); dump(a,f"14-{k}")
        if not done: break
    tail(a); a.close(); cli("deleted",db); cli("backup",db,D.root); cli("restore",db,"C:/o1","--deleted"); print(len(list(Path(D.root).rglob("p1.jpg"))),"whole copies of p1.jpg on the drive")
def inner():
    H,db,D=mk("two","Blue"); shutil.rmtree(H/"Photos/2019"); cli("scan",db)
    q=next(Path(D.root,"BRODALF").glob("*-*"))/"Home"/"Photos"; os.rename(q/"2019",q/"2019 Italy")
    a=App(db,6); tail(a); dump(a,"20-inner"); a.menu("View->Deleted files..."); time.sleep(1); dump(a,"21-deleted"); a.close()
def leftout():
    H,db,D=mk("three","Green")
    os.rename(H/"Private",H/"Novel 2026"); w(H/"Novel 2026"/"chapter 1.txt","new work"); 
    shutil.move(str(H/"Docs"),"C:/PC/DocsElsewhere"); ps(f"New-Item -ItemType Junction -Path '{H}\\Docs' -Target 'C:\\PC\\DocsElsewhere'")
    a=App(db,6); tail(a); dump(a,"30-leftout"); 
    try: a.button("1 warning"); 
    except Exception:
        try: a.button("2 warnings")
        except Exception as e: print(e)
    time.sleep(1); a.shot("31-warnings"); tail(a); a.close(); cli("scan",db); cli("need",db); cli("skip",db,"--root","Home"); cli("roots",db)
for f in (tidied,inner,leftout): step(f)
