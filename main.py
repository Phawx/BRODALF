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
        tab(5); shot("enc-"+t); body() if th==1 else None
        tab(1); treesel("Documents"); lvselect(129,"Folder 0"); cur().keys("{ENTER}"); time.sleep(1); shot("files-changed-"+t)
        treesel("Documents"); lvselect(129,"Folder 1"); shot("files-enc-folder-"+t); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 013"); shot("files-enc-"+t); body() if l=="en" else None
        quit_()
    lang("en"); theme(1)
@step("restore on the command line: slashes; sheet; help")
def _():
    out=W/"back"; cli("restore",DB,out,env=E); (out/"Documents"/"Folder 0"/"doc 000.txt").write_text("other"); wfile(H/"Documents"/"brand new.txt","n"); cli("scan",DB,env=E); cli("restore",DB,out,env=E); cli("help","backup")
    F=Drive("TINY",fs="fat32",mb=40); cli("restore",DB,F.root+"r",env=E); F.unplug()
@step("database on a stick that goes")
def _():
    S=Drive("STICK",fs="fat32",mb=300); sd=S.root+"s.brodalf"; P=W/"pc2"; make(P,40,0)
    cli("new",sd,P); cli("scan",sd); cli("drive",sd,K.root,"K2")
    start(sd); S.unplug(); time.sleep(3); closeall(); tab(3); press("Back up to it"); time.sleep(2); idle(); time.sleep(4); shot("stick"); dd(); closeall(); newlog(); shot("stick2"); body(); S.plug(); time.sleep(3); quit_()
    lang("de"); start(sd); S.unplug(); time.sleep(3); closeall(); tab(3); press("Darauf sichern"); time.sleep(2); idle(); time.sleep(4); closeall(); shot("stick-de"); S.plug(); time.sleep(3); quit_(); lang("en")
@step("installer")
def _():
    nsis=next((p for p in (r"C:\Program Files (x86)\NSIS\makensis.exe",r"C:\Program Files\NSIS\makensis.exe") if os.path.exists(p)),None); print("nsis",nsis)
    if not nsis: print(ps("choco install nsis -y --no-progress | Select -Last 3")); nsis=r"C:\Program Files (x86)\NSIS\makensis.exe"
    app=Path(CLI).parent; setup=str(W/"setup.exe")
    r=subprocess.run([nsis,"-V2","-DVERSION=0.27.0",f"-DBINDIR={app}",f"-DOUTFILE={setup}",str(HERE/"src-app"/"installer"/"brodalf.nsi")],capture_output=True,text=True); print(r.returncode,r.stdout[-800:],r.stderr[-800:])
    q=r'cmd /c "assoc .brodalf & ftype BRODALF.Database"; reg query HKCU\Software\Classes\.brodalf /s; reg query HKCU\Software\Classes\BRODALF.Database /s'
    print("BEFORE",ps(q))
    print("install exit",subprocess.run([setup,"/S"]).returncode); time.sleep(3); print("INSTALLED",ps(q))
    # a double-click, as Explorer does it
    from pywinauto import Desktop
    os.startfile(DB); time.sleep(6)
    print("windows",[(w.window_text(),w.process_id()) for w in Desktop(backend="win32").windows(class_name="BrodalfMain")])
    print(ps(r"Get-Process brodalf | Select-Object Path | Format-List"))
    from PIL import ImageGrab; ImageGrab.grab().save(OUT/"90-doubleclick.png")
    subprocess.run(["explorer",str(W)]); time.sleep(4); ImageGrab.grab().save(OUT/"91-explorer.png")
    print(ps("Get-Process brodalf | Stop-Process -Force")); time.sleep(2)
    print("uninstall",subprocess.run([os.path.expandvars(r"%LOCALAPPDATA%\Programs\BRODALF\uninstall.exe"),"/S"]).returncode); time.sleep(6)
    print("AFTER",ps(q)); print(os.path.exists(os.path.expandvars(r"%LOCALAPPDATA%\Programs\BRODALF")))
    # another program's claim on the extension is left alone
    subprocess.run([setup,"/S"]); time.sleep(3); ps(r"Set-ItemProperty 'HKCU:\Software\Classes\.brodalf' '(default)' 'Other.App'")
    subprocess.run([os.path.expandvars(r"%LOCALAPPDATA%\Programs\BRODALF\uninstall.exe"),"/S"]); time.sleep(6); print("OTHER KEPT",ps(q))
