from jj import *
import winreg, jj, glob, subprocess
def reg(name,typ,v):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,name,0,typ,v)
def lang(c): reg("Language",winreg.REG_SZ,c)
def theme(v): reg("Appearance",winreg.REG_DWORD,v)
def quit_(): closeall(); jj.A.close()
def start(db,wait=4): setapp(App(db,wait=wait)); idle(); closeall(); time.sleep(.5)
W=Path(r"C:\w"); W.mkdir(exist_ok=True)
E={"BRODALF_NEW_PASSPHRASE":"correct horse 9","BRODALF_PASSPHRASE":"correct horse 9"}
@step("no database: greyed buttons")
def _():
    for th in (1,2):
        theme(th); setapp(App(None,wait=4)); closeall(); shot(f"nodb-theme{th}"); quit_()
    theme(1)
DB=str(W/"Family.brodalf"); H=W/"Home"
@step("encrypt after a backup; changed file")
def _():
    global K,RW
    make(H/"Documents"); make(H/"Pictures",30,1)
    K=Drive("KINGSTON",mb=1200); RW=Drive("RED",mb=1200)
    for a in (("new",DB,H/"Documents",H/"Pictures"),("passphrase",DB),("scan",DB),("drive",DB,K.root,"KINGSTON"),("drive",DB,RW.root,"Red WD"),("backup",DB,"--plugged"),("encrypt-folder",DB,"Documents","Folder 1")): cli(*a,env=E,quiet=True)
    (H/"Documents"/"Folder 1"/"doc 007.txt").write_text("edited"*50)
    (H/"Documents"/"Folder 0"/"doc 000.txt").write_text("edited"*50)
    cli("scan",DB,env=E); cli("encrypted-folders",DB,env=E)
    for l,th in (("en",1),("de",1),("es",1),("en",2)):
        lang(l); theme(th); start(DB)
        t=f"{l}{th}"
        tab(5); shot("enc-"+t)
        tab(1); treesel("Documents"); lvselect(129,"Folder 0"); cur().keys("{ENTER}"); time.sleep(1); shot("files-changed-"+t)
        treesel("Documents"); lvselect(129,"Folder 1"); shot("files-enc-folder-"+t); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 013"); shot("files-enc-"+t)
        quit_()
    lang("en"); theme(1)

@step("small window; checked in the tab at 1366x768")
def _():
    for l in ("de","es"):
        lang(l); start(DB); jj.A.win.move_window(0,0,1000,640); time.sleep(1); tab(5); shot("small-enc-"+l); quit_()
    lang("en")
