from gui import *
import winenv as E, scen, traceback
from scen import *
T0=time.time(); st={}
def step(name,f):
    print(f"\n\n######## {name}  t={time.time()-T0:.0f}",flush=True)
    try: return f()
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()
def recover(app,to,which=None):
    mi(app,"File","Recover the database",wait=5)
    for i in range(4):
        L=dtexts(app); 
        if any("File name" in t for k,t,c in L): break
        showd(app,"recover"); 
        if not pd(app,r"^Recover it$",r"^Recover$|^OK$",wait=4): break
    Path(to).parent.mkdir(parents=True,exist_ok=True); savedlg(app,to); time.sleep(3)

def restab(app,name,dest,btn=r"^Restore everything|^Restore all"):
    mi(app,"View","Restore"); mt(app,name+"-tab",1500); pm(app,btn); idle2(app)
    for i in range(7):
        if not app.dialogs(): break
        L=dtexts(app)
        if any(t.startswith("Select Folder") or t.startswith("Folder:") for k,t,c in L): os.makedirs(dest,exist_ok=True); folder(app,dest); idle2(app); continue
        showd(app,f"{name}-{i}")
        if not pd(app,r"another folder|Choose a folder|other folder|folder of|Choose where|elsewhere",r"^Restore|^Continue|^OK|^Close|PC is clean"): break
        idle2(app)
    mt(app,name+"-done",2500)
def r1():
    pc,db,(red,blue)=setup(E,"ran"); H=Hist(pc); E.cli("backup",db,red.root,"--scan",quiet=1); E.cli("backup",db,blue.root,quiet=1); H.snap("clean"); st.update(pc=pc,db=db,red=red,blue=blue,H=H); red.unplug()
    for p in [p for p in (pc/"u").rglob("*") if p.is_file()]: p.write_bytes(bytes(b^0x5a for b in p.read_bytes())+b"LOCK")
    app=st["app"]=App(db,wait=6); talk(app,"ransom",r"^Close|^Not now",n=2); mt(app,"after scan",600); pm(app,r"^Review the changed"); time.sleep(3); showd(app,"review"); mi(app,"Tools","Back up to every"); idle2(app)
    for i in range(6):
        if not app.dialogs(): break
        showd(app,f"mass{i}")
        if not pd(app,r"^Back up these",r"^Back up anyway",r"I changed these",r"^Yes|^OK"): break
        idle2(app)
    mt(app,"after anyway",2500)
step("ransomware, then its changes are backed up in the window",r1)
def r1b():
    app=st["app"]
    from pywinauto.keyboard import send_keys
    b=allhash(st["blue"].root); print("encrypted now on Blue:",len([1 for v in tree(st["pc"]/"u").values() if v in b]))
    if len([1 for v in tree(st["pc"]/"u").values() if v in b])<100: print("not yet: by the command line, as the person could"); app.close(); E.cli("backup",st["db"],st["blue"].root,"--accept-changes"); st["app"]=app=App(st["db"],wait=6); talk(app,"re",r"^Close|^Cancel|^OK|^Later",n=3)
    restab(app,"all",r"C:\e4\all"); diff(st["H"]["clean"][2],tree("C:/e4/all"),"Restore everything after it vs the clean files")
    mi(app,"Tools","Restore what is selected"); idle2(app); showd(app,"sel"); pd(app,r"^Cancel|^Close")
step("what the window offers a day later",r1b)
def r2():
    app=st["app"]; app.close(); P={"BRODALF_PASSPHRASE":"correct horse 1","BRODALF_NEW_PASSPHRASE":"correct horse 1"}
    pc=E.W/"enc"; world(pc/"u"); db=pc/"main.brodalf"; E.cli("new",db,pc/"u"/"Documents",pc/"u"/"Pictures",quiet=1); E.cli("option",db,"reserve_mb","5MB",quiet=1); E.cli("passphrase",db,env=P,quiet=1); st["blue"].unplug(); s=E.D("Safe"); E.cli("drive",db,s.root,"Safe","--encrypt","--hide-names",env=P,quiet=1); E.cli("encrypt-database",db,"on",env=P,quiet=1)
    r,o=E.cli("recovery-key",db,"--sheet",E.W/"sheet.html","--yes",env=P,hide=1,lines=2); KEY=re.search(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}",o).group(0); E.cli("backup",db,s.root,"--scan",env=P,quiet=1); want=tree(pc/"u"); shutil.move(str(pc),"C:/e4/goneenc")
    reg=Path(os.environ["LOCALAPPDATA"])/"BRODALF"; [x.unlink() for x in reg.glob("last*")]; app0=0
    app=st["app"]=App(None,wait=6); pd(app,r"^Recover the database from") if app.dialogs() else mi(app,"File","Recover the database",wait=5); time.sleep(4); showd(app,"enc0"); pd(app,r"^Recover it$",wait=4); showd(app,"enc1"); pd(app,r"Use the recovery key",wait=2); showd(app,"enc2")
    ed=[c for w in app.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible()]; print("edits",len(ed)); ed[0].set_edit_text(KEY[:-1]+("A" if KEY[-1]!="A" else "B")); time.sleep(1); pd(app,r"^OK$|^Unlock|^Open",wait=3); showd(app,"enc-wrong"); 
    ed=[c for w in app.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible()]; ed[0].set_edit_text(KEY); time.sleep(1); pd(app,r"^OK$|^Unlock|^Open",wait=4); showd(app,"enc3"); Path("C:/e4/ne").mkdir(exist_ok=True); savedlg(app,r"C:\e4\ne\enc.brodalf"); talk(app,"enc-roots",r"^Restore it from my backup",r"^Back where|^Restore|^Put",r"^Continue|^OK|^Yes",n=9); mt(app,"enc restored",2000); diff(want,tree(pc/"u"),"encrypted drive, new PC, recovery key in the window")
step("encrypted drive on a new PC with the recovery key",r2)
def r3():
    st["app"].close(); db=Path("C:/e4/dam/d.brodalf"); db.parent.mkdir(); b=Path(st["db"]).read_bytes(); db.write_bytes(b[:len(b)//2]); st["blue"].plug()
    app=st["app"]=App(db,wait=5); showd(app,"damaged"); pd(app,r"^Recover it"); time.sleep(3); showd(app,"damaged2"); pd(app,r"^154 files in",r"^Recover it$",wait=4); pd(app,r"^Recover it$",r"^OK$",wait=3) if not any("File name" in t for k,t,c in dtexts(app)) else 0; showd(app,"damaged3"); savedlg(app,r"C:\e4\dam\d2.brodalf"); talk(app,"dam",r"^Close|^OK|^Leave|^Cancel",n=3); mt(app,"dam-done",1500)
step("a cut database opened in the window",r3)
try: st["app"].close()
except Exception: pass
