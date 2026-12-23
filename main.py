from jj import *
import winreg, ctypes, jj
def reg(name,typ,v):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,name,0,typ,v)
def lang(c): reg("Language",winreg.REG_SZ,c)
def theme(v): reg("Appearance",winreg.REG_DWORD,v)
src16=open("scen.py",encoding="utf-8").read(); exec(src16)
SW=ctypes.windll.user32
def start(db,wait=4,size=(1224,811)):
    setapp(App(db,wait=wait)); idle(); closeall(); time.sleep(.5)
def quit_():
    closeall(); jj.A.close()

@step("A1: both roots left for now; Blue plugged in and the open one kept")
def _():
    global R,B,T,nd
    R,B,T,nd=scenario("cora")
    setapp(App(None)); time.sleep(1); shot("nodb"); press("Recover the database") if en() else cur().menu("File->Recover the database from a backup drive..."); time.sleep(1.5)
    drive_dialogs(["Recover it","Leave it for now"],nd,"family.brodalf","cora-red")
    shot("cora-red-left"); body(); head(); newlog()
    B.plug(); quiet_until(30); time.sleep(1); dd(); press("Keep the open database"); time.sleep(1); closeall(); shot("cora-kept"); body(); head()
    toolbar("Back up"); shot("cora-menu"); menupop(); closemenu()
    for w in (1000,): jj.A.win.move_window(20,20,w,640); time.sleep(1); shot("cora-small")
    press("1 more"); press("2 more"); press("3 more"); time.sleep(1); shot("cora-more")
    quit_()
    for l in ("de","es"):
        lang(l); start(str(nd/"family.brodalf")); shot("cora-"+l); toolbar("Sichern" if l=="de" else "Hacer copia"); shot("cora-menu-"+l); closemenu(); quit_()
    lang("en"); R.unplug(); B.unplug()
@step("C: recover from Blue, then restore into the same folders")
def _():
    first("anna")
    drive_dialogs(["Recover from this drive","Restore to ","Restore it from my backup","Back it up from here"],nd,"family (from Blue).brodalf","annablue")
    shot("C1"); body(); head(); tab(6); body(); shot("C3"); 
    press("Compare the"); shot("C4"); dd(); closeall()
    press("Clear this list"); shot("C5"); body(); quit_(); R.unplug(); B.unplug()
@step("b4-2: a root never backed up, away")
def _():
    Z=Drive("CAMERA",mb=300); 
    for i in range(30): wfile(Z.root+f"DCIM/IMG_{i}.jpg",rnd(3000))
    db=r"C:\w\cam.brodalf"; os.makedirs(r"C:\w",exist_ok=True)
    cli("new",db,Z.root+"DCIM"); cli("scan",db); Z.unplug()
    for l in ("en","de","es"):
        lang(l); setapp(App(db,wait=5)); idle(); time.sleep(1); shot("never-dlg-"+l); dd(); closeall(); shot("never-"+l); body(); quit_()
    # with some of them backed up
    Z.plug(); N=Drive("SMALL",mb=400); cli("drive",db,N.root,"Small"); cli("backup",db,N.root)
    for i in range(5): wfile(Z.root+f"DCIM/new_{i}.jpg",rnd(3000))
    cli("scan",db); Z.unplug(); lang("en"); setapp(App(db,wait=5)); idle(); time.sleep(1); shot("some-dlg"); dd(); closeall(); shot("some"); body(); quit_(); N.unplug()
