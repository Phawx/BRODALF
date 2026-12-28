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
def press(a,words,n):
    for d in a.dialogs():
        try:
            for b in a.uia(d).descendants(control_type="Button"):
                if b.window_text().replace("&","").startswith(words): print("PRESS",b.window_text()); b.invoke(); time.sleep(2.5); dump(a,n); return True
        except Exception as e: print(e)
    print("nothing to press",words); return False
def overcopy():
    H,db,R=mk("four","Red"); Bl=Drive("Blue","exfat",mb=3000); G=Drive("Green",mb=3000)
    cli("drive",db,Bl.root,"Blue",quiet=True); cli("drive",db,G.root,"Green",quiet=True)
    for i in (2,3): w(H/"Docs"/f"d{i}.txt","edited since")
    w(H/"Docs"/"thesis.txt","my thesis"); cli("backup",db,Bl.root,G.root,"--scan"); cli("need",db)
    shutil.rmtree(Bl.root+"BRODALF"); shutil.copytree(R.root+"BRODALF",Bl.root+"BRODALF"); R.unplug(); G.unplug()
    print("thesis on Blue's disk:",list(Path(Bl.root).rglob("thesis.txt")))
    cli("drives",db); cli("need",db); a=App(db,6); tail(a); dump(a,"40-overcopy"); a.close(); cli("check",db,Bl.root); cli("need",db); cli("status",db); cli("tree",db)
    a=App(db,6); tail(a); dump(a,"41-after-check"); a.close()
def reletter(D,new):
    diskpart([f"select volume {D.letters[0]}",f"remove letter={D.letters[0]}",f"assign letter={new}"]); D.letters=[new]; time.sleep(2)
def wiped_elsewhere():
    H,db,R=mk("five","Red"); Bl=Drive("Blue",mb=3000); cli("drive",db,Bl.root,"Blue",quiet=True); cli("backup",db,Bl.root,quiet=True); cli("need",db)
    print("### Blue emptied (its BRODALF folder deleted), same letter"); os.rename(Bl.root+"BRODALF","C:/keepB") if False else shutil.move(Bl.root+"BRODALF","C:/keepB")
    cli("need",db); shutil.move("C:/keepB",Bl.root+"BRODALF"); cli("check",db,Bl.root,quiet=True); cli("need",db)
    print("### now emptied, and back at the letter M:"); shutil.rmtree(Bl.root+"BRODALF"); w(Bl.root+"holiday films/a.txt","a friend's"); Bl.unplug(); Bl.plug(); reletter(Bl,"M")
    cli("need",db); cli("status",db); cli("drives",db); cli("backup",db,"--plugged"); cli("scan",db); cli("need",db)
    a=App(db,7); tail(a); dump(a,"50-otherletter"); a.close()
    print("### formatted, at M:"); diskpart(["select volume M","format fs=ntfs quick label=FILMS"]); cli("need",db)
    print("### back at its own letter"); 
    a=App(db,5); R.unplug(); time.sleep(4); dump(a,"51-red-away"); tail(a); a.close(); cli("need",db)
def folderdrive():
    H,db,R=mk("six","Red"); Bl=Drive("Blue",mb=3000); f=Bl.root+"Backups"; os.mkdir(f)
    cli("drive",db,f,"Blue"); cli("backup",db,f,quiet=True); cli("need",db)
    a=App(db,6); dump(a,"60-before"); print("### Backups deleted while the window is open"); shutil.rmtree(f); time.sleep(5)
    try: a.button("Scan now")
    except Exception as e: print(e)
    time.sleep(4); dump(a,"61-deleted"); tail(a); a.close(); time.sleep(1)
    a=App(db,7); dump(a,"62-reopened"); tail(a); a.close(); cli("need",db); cli("status",db); cli("backup",db,"--plugged")

def bg(a,b):
    import threading; threading.Thread(target=lambda: a.button(b),daemon=True).start(); time.sleep(3)
def front(a):
    try: a.win.set_focus()
    except Exception as e: print(e)
    time.sleep(1)
def tidied():
    H,db,D=mk("one","Red"); os.remove(H/"Photos/2019/p1.jpg"); w(H/"Docs/d2.txt","edited"); cli("scan",db)
    os.makedirs(D.root+"Backups"); os.rename(D.root+"BRODALF",D.root+"Backups\\BRODALF")
    a=App(db,6); dump(a,"10-moved"); tail(a)
    bg(a,"Put it back"); dump(a,"11-ask"); press(a,("Show the folder",),"12-explorer"); time.sleep(3); a.shot("12b-explorer")
    print("### moved back by hand, then BRODALF to the front"); os.rename(D.root+"Backups\\BRODALF",D.root+"BRODALF")
    a.win.minimize(); time.sleep(2); a.win.restore(); front(a); time.sleep(6); dump(a,"14-back"); tail(a); a.close()
    cli("need",db); cli("restore",db,"C:/o1","--deleted")
    print("### renamed, and with something in its place"); os.rename(D.root+"BRODALF",D.root+"BRODALF photos"); os.makedirs(D.root+"BRODALF\\mine")
    a=App(db,6); bg(a,"Put it back"); dump(a,"15-taken"); a.keys("{ESC}"); a.close()
    shutil.rmtree(D.root+"BRODALF"); os.rename(D.root+"BRODALF photos",D.root+"BRODALF")
    print("### renamed inside"); u=[p for p in Path(D.root+"BRODALF").iterdir() if p.is_dir()][0]; os.rename(u/"Home/Photos/2019",u/"Home/Photos/2019 Italy")
    a=App(db,6); dump(a,"16-inside"); tail(a); a.menu("View->Deleted files..."); time.sleep(1); a.shot("17-deleted"); a.keys("{ESC}"); a.close()
    os.rename(u/"Home/Photos/2019 Italy",u/"Home/Photos/2019"); a=App(db,6); dump(a,"18-inside-back"); tail(a); a.close(); cli("deleted",db); D.unplug()
def wrongly():
    H,db,D=mk("two","Red"); os.remove(H/"Photos/2019/p1.jpg"); cli("scan",db)
    os.makedirs(D.root+"a\\b\\c\\d\\e"); os.rename(D.root+"BRODALF",D.root+"a\\b\\c\\d\\e\\BRODALF")
    a=App(db,6); dump(a,"20-deep"); bg(a,"Set it up again"); dump(a,"21-ask")
    for k in range(5):
        if not a.dialogs(): break
        if not press(a,("Red","Yes","Set it up","Set up","OK","Continue","Back up"),f"22-{k}"): break
    time.sleep(6); dump(a,"23-end"); tail(a); a.close(); cli("deleted",db)
    cli("restore",db,"C:/o3","--deleted","--drive",D.root+"a\\b\\c\\d\\e"); cli("drives",db); cli("deleted",db); D.unplug()
def lost():
    H,db,D=mk("three","Red"); shutil.rmtree("C:/PC/three")
    os.makedirs(D.root+"Backups"); os.rename(D.root+"BRODALF",D.root+"Backups\\BRODALF")
    a=App(None,5)
    press(a,("Recover",),"31-found")
    press(a,("Recover","Yes","Use","Open","Save"),"33"); time.sleep(3)
    for k in range(4):
        if not a.dialogs() or not press(a,("Save","Recover","Yes","OK","Restore"),f"35-{k}"): break
    time.sleep(5); dump(a,"36-recovered"); tail(a); a.close()
    print("DBS",[str(p) for p in Path.home().rglob("*.brodalf")][:5]); D.unplug()
def letterfolder():
    H,db,R=mk("seven","Red"); Bl=Drive("Blue",mb=3000); f=Bl.root+"Backups"; os.mkdir(f)
    cli("drive",db,f,"Blue",quiet=True); cli("backup",db,f,quiet=True); cli("need",db)
    Bl.unplug(); Bl.plug(); reletter(Bl,"N"); cli("need",db); cli("drives",db); a=App(db,6); dump(a,"70-folder-other-letter"); tail(a)
    print("### unplugged Red; Blue there"); R.unplug(); time.sleep(5); dump(a,"71"); a.close(); cli("need",db); Bl.unplug()
for f in (tidied,wrongly,lost,letterfolder,wiped_elsewhere): step(f)
