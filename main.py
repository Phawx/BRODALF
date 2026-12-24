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
def s0():
    pc,db,(red,)=setup(E,"gui",("Red",)); H=Hist(pc); E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w1"); st.update(red=red,H=H,pc=pc)
step("build",s0)
def s3():
    # copies away for a moment, then whole again at their place; only Red
    red=st["red"]; d=Path(r"C:\e4\one.brodalf"); shutil.rmtree(st["pc"]); base=next(red.root.glob("BRODALF/*/BRODALF.media")).parent
    E.cli("recover",red.root,d,quiet=1); (base/"Pictures"/"Trip 1").rename(base/"Pictures"/"Rome"); E.cli("restore",d,"C:/e4/r1",lines=8); red.unplug(); red.plug(); (base/"Pictures"/"Rome").rename(base/"Pictures"/"Trip 1"); red.unplug(); red.plug()
    w=st["H"]["w1"][2]; held=tree(base); print("whole at own place:",len([k for k,v in w.items() if v in set(held.values())]),"of",len(w)); E.cli("restore",d,"C:/e4/r1",lines=8)
    app=st["app"]=App(d,wait=6); talk(app,"open1",r"^Leave it",r"^Close|^OK",n=3); mt(app,"trip1 back")
    mi(app,"View","Restore"); mt(app,"restoretab"); pm(app,r"^Restore everything|^Restore all"); talk2=0
    for i in range(6):
        if not app.dialogs(): break
        L=dtexts(app)
        if any(t.startswith("Select Folder") or t.startswith("Folder:") for k,t,c in L): os.makedirs(r"C:\e4\r2",exist_ok=True); folder(app,r"C:\e4\r2"); idle2(app); continue
        showd(app,f"rest{i}")
        if not pd(app,r"another folder|Choose a folder|other folder|folder of|Choose where",r"^Restore|^Continue|^OK|^Close"): break
        idle2(app)
    mt(app,"restored r2",2500); diff(w,tree("C:/e4/r2") if os.path.isdir("C:/e4/r2") else {},"window restore, copies whole on Red")
    app.close(); E.cli("check",d,red.root,lines=6); E.cli("restore",d,"C:/e4/r3",lines=8); diff(w,tree("C:/e4/r3"),"after a check")
step("copies that were away and are back",s3)
st["red"].unplug()
def r2():
    P={"BRODALF_PASSPHRASE":"correct horse 1","BRODALF_NEW_PASSPHRASE":"correct horse 1"}
    pc=E.W/"enc"; world(pc/"u"); db=pc/"main.brodalf"; E.cli("new",db,pc/"u"/"Documents",pc/"u"/"Pictures",quiet=1); E.cli("option",db,"reserve_mb","5MB",quiet=1); E.cli("passphrase",db,env=P,quiet=1); s=E.D("Safe"); E.cli("drive",db,s.root,"Safe","--encrypt","--hide-names",env=P,quiet=1); E.cli("encrypt-database",db,"on",env=P,quiet=1)
    r,o=E.cli("recovery-key",db,"--sheet",E.W/"sheet.html","--yes",env=P,hide=1,lines=2); KEY=re.search(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}",o).group(0); E.cli("backup",db,s.root,"--scan",env=P,quiet=1); want=tree(pc/"u"); shutil.move(str(pc),"C:/e4/goneenc")
    reg=Path(os.environ["LOCALAPPDATA"])/"BRODALF"; [x.unlink() for x in reg.glob("last*")]
    app=st["app"]=App(None,wait=6); (pd(app,r"^Recover the database from") if app.dialogs() else mi(app,"File","Recover the database",wait=5)); time.sleep(4); showd(app,"enc0"); pd(app,r"^Recover it$",wait=4)
    Path("C:/e4/ne").mkdir(exist_ok=True); savedlg(app,r"C:\e4\ne\enc.brodalf"); time.sleep(2); showd(app,"enc1"); pd(app,r"^Use the recovery key"); showd(app,"enc2")
    def key(k):
        ed=[c for w in app.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible()]; print("edits",len(ed)); ed[0].set_edit_text(k); time.sleep(.5); pd(app,r"^OK$",wait=5)
    key(KEY[:-1]+("A" if KEY[-1]!="A" else "B")); showd(app,"enc-wrong"); key(KEY.lower()); talk(app,"enc-roots",r"^Restore it from my backup",r"^Back where|^Restore|^Put",r"^Continue|^OK|^Yes",n=9); mt(app,"enc restored",2000); diff(want,tree(pc/"u"),"encrypted drive, new PC, recovery key in the window")
step("encrypted drive on a new PC with the recovery key",r2)

try: st["app"].close()
except Exception: pass
