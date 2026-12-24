from gui import *
import winenv as E, scen, traceback, shutil, winreg
from scen import *
T0=time.time(); st={}
def step(name,f):
    print(f"\n\n######## {name}  t={time.time()-T0:.0f}",flush=True)
    try: return f()
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()
def lang(c):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,c)
def enc(l):
    for p in l: p.write_bytes(bytes(b^0x5a for b in p.read_bytes())+b"LOCK")
def rest(app,name,btn,choice,dest):
    """press btn, answer the dialog with choice (None: look only), restore into dest"""
    mi(app,"View","Restore") or 0; pm(app,btn); time.sleep(2)
    for i in range(7):
        if not app.dialogs(): break
        L=dtexts(app)
        if any(t.startswith("Select Folder") or t.startswith("Folder:") for k,t,c in L): os.makedirs(dest,exist_ok=True); folder(app,dest); idle2(app); continue
        showd(app,f"{name}-{i}")
        if i==0 and choice is None: pd(app,r"^Close|^Cancel"); return
        if not pd(app,choice or "xx",r"PC is clean",r"^Only the files",r"^Restore \d|^Restore",r"^Continue|^OK"): break
        choice=None; idle2(app)
    idle2(app); time.sleep(2); mt(app,name+"-done",2500)
def r1():
    pc,db,(red,blue)=setup(E,"ran"); H=Hist(pc); E.cli("backup",db,red.root,"--scan",quiet=1); E.cli("backup",db,blue.root,quiet=1); H.snap("clean"); st.update(pc=pc,db=db,red=red,blue=blue,H=H); red.unplug()
    fs=[p for p in (pc/"u").rglob("*") if p.is_file()]
    enc(fs[:15]); E.cli("backup",db,blue.root,"--scan",lines=5); H.snap("between"); enc(fs[15:])
    lang("en"); app=st["app"]=App(db,wait=6); talk(app,"ransom",r"^Close|^Not now",n=2); mi(app,"Tools","Back up to every"); idle2(app)
    for i in range(6):
        if not app.dialogs(): break
        showd(app,f"mass{i}")
        if not pd(app,r"^Back up these",r"^Back up anyway",r"I changed these",r"^Yes|^OK"): break
        idle2(app)
    time.sleep(3); mt(app,"after anyway",2500)
    mi(app,"View","Restore"); time.sleep(1); mt(app,"restore tab",900)
step("ransomware, then its changes are backed up in the window",r1)
def r2():
    app=st["app"]; H=st["H"]
    rest(app,"everything",r"^Restore everything",r"^Restore everything as it was before",r"C:\e4\all"); diff(H["clean"][2],tree("C:/e4/all"),"Restore everything as it was before")
    rest(app,"changed",r"^Restore the changed files",r"^Restore the changed files as they were before",r"C:\e4\chg"); diff(H["clean"][2],tree("C:/e4/chg"),"The changed files as they were")
    rest(app,"last",r"^Restore everything",r"^Restore everything as it was backed up last",r"C:\e4\last"); diff(H["clean"][2],tree("C:/e4/last"),"as backed up last (all differ)")
step("a day later",r2)
def r3(c,btns):
    st["app"].close(); lang(c); app=st["app"]=App(st["db"],wait=6); 
    if app.dialogs(): showd(app,c+"-start"); pd(app,r"^Close|^Schlie|^Cerrar|^Nicht jetzt|^Ahora no")
    for m in app.win.menu().items()[2:4]:
        for i in m.sub_menu().items():
            if re.search(r"^Wiederherst|^Restaur",i.text().replace("&","")) : app.win.post_message(0x111,i.item_id(),0); time.sleep(1.5); break
        if app.dialogs(): pd(app,r"^Close|^Schlie|^Cerrar|^Abbrechen|^Cancelar")
    mt(app,c+"-tab",900)
    for n,b in enumerate(btns): pm(app,b); time.sleep(2); showd(app,f"{c}-dialog{n}"); pd(app,r"^Close|^Schlie|^Cerrar|^Abbrechen|^Cancelar"); time.sleep(1)
step("German",lambda:r3("de",[r"^Alles wiederherstellen",r"^Geänderte Dateien wied"]))
step("Spanish",lambda:r3("es",[r"^Restaurar todo",r"^Restaurar los archivos cambiados"]))
try: st["app"].close()
except Exception: pass
