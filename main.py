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
def s1():
    pc,db,(red,blue)=setup(E,"gui"); H=Hist(pc)
    blue.unplug(); E.cli("backup",db,red.root,"--scan",quiet=1); week(pc/"u",1); E.cli("backup",db,red.root,"--scan",quiet=1); red.unplug(); H.snap("w1"); blue.plug(); week(pc/"u",2); E.cli("backup",db,blue.root,"--scan",quiet=1); blue.unplug(); H.snap("w2")
    shutil.move(str(pc),"C:/e4/gone"); red.plug(); st.update(red=red,blue=blue,H=H,pc=pc)
    app=st["app"]=App(None,wait=5); recover(app,r"C:\e4\new\my.brodalf"); talk(app,"roots",r"^Restore it from my backup",r"^Back where|^Restore|^Put",r"^Continue|^OK|^Yes",n=9); mt(app,"restored from Red")
    diff(H["w1"][2],tree(pc/"u"),"restored by the window, vs w1 (Red's)")
step("recover from the old drive and restore",s1)
def s2():
    app,H,pc=st["app"],st["H"],st["pc"]; put(pc/"u/Documents/after.txt",b"made after"); st["blue"].plug(); time.sleep(6); talk(app,"blue",r"^Bring in",r"^Bring them up",r"^OK|^Close|^Continue",n=6); mt(app,"blue in")
    if pm(app,r"Bring them up to date|Bring up to date"): talk(app,"uptodate",r"^Bring them up",r"^OK|^Close",n=5); mt(app,"up to date")
    diff(H["w2"][2],tree(pc/"u"),"after the newer drive, vs w2")
step("the newer drive turns up",s2)
def s3():
    # copies away for a moment, then whole again at their place; only Red
    app=st["app"]; app.close(); st["blue"].unplug(); red=st["red"]; d=Path(r"C:\e4\one.brodalf"); shutil.rmtree(st["pc"]); base=next(red.root.glob("BRODALF/*/BRODALF.media")).parent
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
st["blue"].unplug(); st["app"].close()
print("PC folder still there:",st["pc"].exists()); shutil.rmtree(st["pc"],ignore_errors=True)
def s4():
    red=st["red"]; base=next(red.root.glob("BRODALF/*/BRODALF.media")).parent; cats=sorted(base.glob("catalog-*")); print([c.name for c in cats]); x=bytearray(cats[-1].read_bytes()); x[len(x)//2:len(x)//2+512]=bytes(512); cats[-1].write_bytes(x)
    app=st["app"]=App(None,wait=6); showd(app,"start4"); pd(app,r"^Cancel$|^Close$"); recover(app,r"C:\e4\four\four.brodalf"); talk(app,"four",r"^Restore it from my backup",r"^Back where|^Restore|^Put",r"^Continue|^OK|^Yes",n=9); mt(app,"four restored",2500)
    w=st["H"]["w1"][2]; diff(w,tree(st["pc"]/"u"),"restored from the older database copy"); pm(app,r"^Scan now"); idle2(app); talk(app,"four-scan",r"^OK|^Close|^Leave",n=3); mt(app,"four scanned",2500); app.close()
    app=st["app"]=App(r"C:\e4\four\four.brodalf",wait=6); talk(app,"four-again",r"^OK|^Close|^Leave",n=3); mt(app,"four opened again",2500); pm(app,r"^\d+ warnings?: show"); mt(app,"four unfolded",2500); print("PRESS",pm(app,r"^Don't show this again")); time.sleep(2); mt(app,"four dealt with",2500)
    app.close(); d=r"C:\e4\four\four.brodalf"; E.cli("status",d); E.cli("need",d); E.cli("search",d,"new w1")
step("the newest database copy on Red is damaged",s4)
try: st["app"].close()
except Exception: pass
