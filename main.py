from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5)
db=r"C:\Users\anna\family.brodalf"; PW="correct horse battery"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
def en(): return [w for w in dlg() if w.is_enabled()]
def picker(): return any(c.class_name()=="DUIViewWndClassName" for w in dlg() for c in w.descendants())
def pw():
    for w in en():
        es=[c for c in w.descendants() if c.is_visible() and c.is_enabled() and c.class_name()=="Edit"]
        for e in es: e.set_edit_text(PW)
    time.sleep(.5)
setapp(App(db,5)); maxi(); idle(); closeall(); newlog()
R=Drive("RED",mb=1300)
@step("encrypted, hidden")
def _():
    setup_drive(R,"Red secret","e",passw=PW,hide=True); pw(); press("Set passphrase"); time.sleep(1); press("Back up now"); time.sleep(1); press("Later"); end("e1"); closeall(); newlog()
B=Drive("BLUE",mb=1300)
@step("blue, then clone it")
def _():
    setup_drive(B,"Blue","b"); press("Back up now"); end("b1"); closeall()
    C=Drive("COPY",mb=1300); time.sleep(4); dd(); closeall(); shutil.copytree(B.root+"BRODALF",C.root+"BRODALF"); C.unplug(); time.sleep(2); C.plug(); time.sleep(6); shot("clone"); dd(); newlog(); 
    for i in range(4):
        if not en(): break
        if not (press("Make") or press("Yes") or press("Set it up as") or press("Keep both") or press("OK") or press("Set up drive")): break
        time.sleep(1.5); idle(); shot(f"clone{i}"); dd()
    newlog(); closeall(); tab(3); body(); head(); shot("clone end"); C.unplug(); time.sleep(3); newlog(); body(); head()
@step("deleted folder restored from the window")
def _():
    T=tree(D/"Folder 4"); shutil.rmtree(D/"Folder 4"); scan("del"); closeall(); press("Review"); time.sleep(1)
    for w in en():
        for c in w.descendants():
            if c.class_name()=="SysListView32": c.set_focus(); c.item(0).click_input(); cur().keys("^a"); cur().keys("+{END}")
    time.sleep(.5); shot("sel"); press("Restore selected"); time.sleep(1); dd(); pick(D); time.sleep(1); shot("d2"); dd()
    if en(): press("Restore")
    time.sleep(1); idle(); newlog(); closeall(); shot("d3"); print("back:", os.path.exists(D/"Folder 4") and len(tree(D/"Folder 4")), [str(p) for p in Path(D).iterdir()]); scan("d4"); closeall(); head()
@step("new PC, encrypted drive only")
def _():
    global T; T=tree(src); closeall(); cur().close(); os.remove(db); shutil.rmtree(src); B.unplug()
    setapp(App(None)); maxi(); press("Recover the database") if en() else cur().menu("File->Recover the database from a backup drive..."); time.sleep(2)
    for i in range(12):
        for k in range(12):
            if en(): break
            time.sleep(.4)
        idle(); 
        if not en(): break
        shot(f"n{i}"); dd(); ids=[c.control_id() for w in en() for c in w.descendants() if c.is_visible()]
        if picker(): pick(r"C:\Users\anna\new.brodalf")
        elif 1011 in ids: pw(); press("OK")
        elif not (press("Recover it") or press("Leave it for now")): break
        time.sleep(1.2)
    newlog(); tab(6); press("Restore everything"); time.sleep(1); dd(); press("Only the files"); o=Path("C:/back"); o.mkdir(); pick(o); time.sleep(1); shot("r"); dd(); press("Restore 9") or press("Restore to"); time.sleep(1); idle(); newlog(); dd(); closeall(); head(); cmp(T,o)
