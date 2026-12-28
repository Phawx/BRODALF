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
def reletter(D,new):
    diskpart([f"select volume {D.letters[0]}",f"remove letter={D.letters[0]}",f"assign letter={new}"]); D.letters=[new]; time.sleep(2)
def bg(a,b):
    import threading; threading.Thread(target=lambda: a.button(b),daemon=True).start(); time.sleep(3)
def front(a):
    try: a.win.set_focus()
    except Exception as e: print(e)
    time.sleep(1)

def closeall(a):
    for k in range(4):
        if a.dialogs(): a.keys("{ESC}"); time.sleep(.6)
def folderdrive():
    H,db,R=mk("six","Red"); Bl=Drive("Blue",mb=3000); f=Bl.root+"Backups"; os.mkdir(f)
    cli("drive",db,f,"Blue",quiet=True); cli("backup",db,f,quiet=True)
    a=App(db,6); shutil.rmtree(f); time.sleep(4); a.button("Scan now"); time.sleep(4); dump(a,"60-deleted")
    bg(a,"Set it up again"); dump(a,"61-ask")
    for k in range(4):
        if not a.dialogs() or not press(a,("Blue","Yes","Set it up","OK","Back up"),f"62-{k}"): break
    time.sleep(6); dump(a,"63-end"); tail(a); a.close(); cli("need",db); R.unplug(); Bl.unplug()
def plugged():
    H,db,D=mk("one","Red"); os.remove(H/"Photos/2019/p1.jpg"); cli("scan",db,quiet=True)
    os.makedirs(D.root+"Backups"); os.rename(D.root+"BRODALF",D.root+"Backups\\BRODALF"); D.unplug()
    a=App(db,6); dump(a,"70-away"); D.plug(); time.sleep(8); dump(a,"71-plugged-moved"); closeall(a); tail(a)
    print("### at another letter"); D.unplug(); D.plug(); reletter(D,"M"); time.sleep(6); dump(a,"72-other-letter"); closeall(a)
    bg(a,"Put it back"); dump(a,"73-ask"); closeall(a); a.close()
    u=Path(D.root+"Backups\\BRODALF"); os.rename(u,D.root+"BRODALF"); u=[p for p in Path(D.root+"BRODALF").iterdir() if p.is_dir()][0]
    os.rename(u/"Home/Photos/2019",u/"Home/Photos/2019 Italy")
    a=App(db,6); a.button("2 warnings") if False else None; a.menu("View->Deleted files..."); time.sleep(1); a.shot("74-deleted"); a.keys("{ESC}"); time.sleep(1)
    try: a.win.click_input(coords=(100,310)); time.sleep(1); a.shot("75-warnings")
    except Exception as e: print(e)
    a.close(); os.rename(u/"Home/Photos/2019 Italy",u/"Home/Photos/2019")
    print("### emptied while away, plugged in with the window open"); shutil.rmtree(D.root+"BRODALF"); D.unplug()
    a=App(db,6); D.plug(); time.sleep(8); dump(a,"76-emptied"); closeall(a); dump(a,"77"); tail(a); a.close(); D.unplug()
def older():
    H,db,D=mk("two","Red"); os.remove(H/"Photos/2019/p1.jpg"); cli("scan",db,quiet=True)
    os.makedirs(D.root+"a\\b\\c\\d\\e"); os.rename(D.root+"BRODALF",D.root+"a\\b\\c\\d\\e\\BRODALF")
    cli("drive",db,D.root,"--wiped","Red","--yes"); cli("backup",db,D.root,quiet=True)
    a=App(db,6); front(a); a.keys("^3") if False else None
    import threading; threading.Thread(target=lambda: a.menu("Tools->Set up an external or removable drive..."),daemon=True).start(); time.sleep(2); print(a.menus()); a.shot("80-menu"); a.keys("{UP}{ENTER}"); time.sleep(3); dump(a,"81-picker")
    a.keys(D.root+"a\\b\\c\\d\\e{ENTER}"); time.sleep(2); dump(a,"82"); a.keys("{ENTER}") if any("Select" in t.window_text() or "Choose" in t.window_text() for t in a.dialogs()) else None; time.sleep(2); dump(a,"83")
    press(a,("Have them count",),"84"); time.sleep(5); dump(a,"85-end"); tail(a); closeall(a); a.close(); cli("drives",db); cli("deleted",db); D.unplug()
def words():
    import winreg
    H,db,D=mk("nine","Red"); os.makedirs(D.root+"Backups"); os.rename(D.root+"BRODALF",D.root+"Backups\\BRODALF")
    a=App(db,4); a.close(); r=[l for l in open(HERE/"key.txt")][0].strip()
    for l in ("de","es"):
        k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,l); k.Close()
        a=App(db,6); a.shot("90-"+l); bg(a,{"de":"Zurücklegen","es":"Devolverla"}[l]); a.shot("91-"+l); closeall(a); a.close()
for f in (folderdrive,plugged,older,words): step(f)
