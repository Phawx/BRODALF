from gui import *
import winenv as E, scen, traceback
from scen import *
T0=time.time()
def step(name,f):
    print(f"\n\n######## {name}  t={time.time()-T0:.0f}",flush=True)
    try: return f()
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()
st={}
def build():
    pc,db,(red,blue)=setup(E,"gui"); H=Hist(pc)
    blue.unplug(); E.cli("backup",db,red.root,"--scan",quiet=1); week(pc/"u",1); E.cli("backup",db,red.root,"--scan",quiet=1); red.unplug(); H.snap("w1"); blue.plug(); week(pc/"u",2); E.cli("backup",db,blue.root,"--scan",quiet=1); blue.unplug(); H.snap("w2")
    shutil.move(str(pc),"C:/e4/gone"); red.plug(); st.update(red=red,blue=blue,H=H)
step("build",build)
def recover():
    app=App(None,wait=5); st["app"]=app; dump(app,"start",full=True)
    app.win.post_message(0) 
    if not press(app,r"^Recover the database from a backup"):
        app.menu("File->#0") if False else None
        print(app.menus()[:3000]); 
        it=[i for i in app.win.menu().items()[0].sub_menu().items() if i.text().replace("&","").startswith("Recover")][0]; it.click_input() if False else app.win.post_message(0x111,it.item_id(),0); time.sleep(4)
    dump(app,"recover-found"); press(app,r"^Recover it$",wait=4); dump(app,"recover-save"); 
    Path("C:/e4/new").mkdir(exist_ok=True); savedlg(app,r"C:\e4\new\my.brodalf"); time.sleep(5); idle(app); dump(app,"recovered",full=True); print(maintext(app))
step("recover from Red, the older drive",recover)
def answer_root():
    app=st["app"]
    for i in range(5):
        if not dlgs(app): break
        dump(app,f"dlg{i}")
        if not press(app,r"I cannot find it|Restore it|Restore them|from (your|the) backup drives|^Restore",r"^OK$|^Close$|^Later|^Not now",wait=4): break
        idle(app)
    dump(app,"after-roots",full=True); print(maintext(app))
step("answer what it asks",answer_root)
st["app"].close()
