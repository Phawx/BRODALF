from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5)
db=r"C:\Users\anna\family.brodalf"; PW="correct horse battery"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=1300); cli("drive",db,R.root,"Red",quiet=True); cli("backup",db,R.root,quiet=True)
cli("star",db,"Documents","Folder 0"); cli("star",db,"Pictures","Big")
setapp(App(db,5)); maxi(); idle(); closeall()
def en(): return [w for w in dlg() if w.is_enabled()]
@step("place with a limit")
def _():
    os.makedirs("D:/Dropbox"); tab(4); press("Add an extra place"); time.sleep(1); pick("D:/Dropbox"); time.sleep(1)
    for w in en():
        for c in w.descendants():
            if c.control_id()==1101: c.set_edit_text("Dropbox folder on the laptop")
            if c.control_id()==1102: c.set_edit_text("0.012")
    press("Add it"); time.sleep(1); shot("lim1"); dd(); press("Back up now"); end("lim2"); closeall(); tab(4); body(); shot("lim3"); head()
    print(sum(p.stat().st_size for p in Path("D:/Dropbox").rglob("*") if p.is_file())/1e6,"MB really there", [str(p) for p in Path("D:/Dropbox").rglob("*.mp4")])
    lvselect(None,"Dropbox"); press("Change its size limit"); time.sleep(.6)
    for w in en():
        for c in w.descendants():
            if c.class_name()=="Edit" and c.is_visible(): c.set_edit_text("0.05")
    press("Save"); time.sleep(1); dd(); press("Back up starred"); end("lim4"); closeall(); body(); shot("lim5")
    print(sum(p.stat().st_size for p in Path("D:/Dropbox").rglob("*") if p.is_file())/1e6,"MB really there")
B=Drive("BLUE",mb=1300)
@step("test first")
def _():
    setup_drive(B,"Blue","blue"); press("Test it first"); time.sleep(1.5); dd(); 
    for i in range(3):
        if en() : shot(f"t{i}"); dd(); press("Test") or press("Start") or press("OK") or press("Fill")
        time.sleep(1); idle(110)
    newlog(); shot("tw"); dd(); body(); head()
    closeall(); B.unplug(); time.sleep(2); B.plug(); time.sleep(4); shot("tr"); dd(); press("Read") ; time.sleep(1); idle(110); shot("tr2"); dd(); newlog()
    press("Back up"); time.sleep(1); idle(); closeall(); newlog(); body(); head(); shot("tdone")
vis(B,src=src)
@step("file in use and a file that shrinks")
def _():
    f=D/"Folder 2"/"doc 002.txt"; f.write_text("changed while open"); 
    import ctypes
    h=ctypes.windll.kernel32.CreateFileW(str(f),0x80000000|0x40000000,0,None,3,0,None)
    scan("use"); shot("inuse"); dd(); closeall(); body(); head(); tab(1); 
    popup("Back up...","u"); choose("Every"); end("ub"); closeall(); head(); tab(2); body()
    ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(h)); scan("free"); closeall(); head(); big(); idle(); big(); idle(); closeall(); head(); shot("freed")
vis(R,B,src=src)
@step("deleted files: review, forget, restore")
def _():
    shutil.rmtree(D/"Folder 4"); (P/"Big"/"film 1.mp4").unlink(); scan("del"); closeall(); head(); press("Review"); time.sleep(1); shot("rev"); dd(); 
    press("Restore") ; time.sleep(1); shot("rev2"); dd(); closeall(); tab(6); press("Restore deleted files"); time.sleep(1); shot("rd"); dd(); 
    for i in range(3):
        if not en(): break
        if any(c.class_name()=="DUIViewWndClassName" for w in dlg() for c in w.descendants()): o=Path("C:/undel"); o.mkdir(exist_ok=True); pick(o)
        else: press("Restore") or press("OK") or press("Close")
        time.sleep(1); idle(); dd(); newlog()
    print(len(tree("C:/undel")) if os.path.exists("C:/undel") else None, "restored of 11")
@step("hidden names drive")
def _():
    closeall(); G=Drive("GREEN",mb=1300); setup_drive(G,"Green secret","g",passw=PW,hide=True)
    for w in en():
        es=[c for c in w.descendants() if c.is_visible() and c.is_enabled() and c.class_name()=="Edit"]
        for e in es: e.set_edit_text(PW)
    time.sleep(.5); press("Set passphrase"); time.sleep(1); dd(); press("Back up now"); time.sleep(1); dd(); press("Later"); end("g done"); closeall(); body(); head()
    names=[p.name for p in Path(G.root+"BRODALF").rglob("*")]; print("names readable:", [n for n in names if "doc" in n or "film" in n][:5], names[:12])
@step("small window")
def _():
    a=cur(); a.win.restore(); a.win.move_window(20,20,1000,640); time.sleep(1)
    for i in range(1,7): tab(i); shot(f"small{i}")
    a.menu("View->Appearance->Dark"); time.sleep(1); 
    for i in (1,3,5): tab(i); shot(f"dark{i}")
