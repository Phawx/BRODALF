from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,30,10)
db=r"C:\Users\anna\family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=2500); cli("drive",db,R.root,"Red",quiet=True); cli("backup",db,R.root,quiet=True)
cli("star",db,"Documents"); cli("star",db,"Pictures","Big")
setapp(App(db,5)); maxi(); idle(); closeall()
def en(): return [w for w in dlg() if w.is_enabled()]
def truth(): 
    fs=[p for p in Path("D:/Dropbox").rglob("*") if p.is_file()]
    print("  TRUTH place:", round(sum(p.stat().st_size for p in fs)/1048576,1),"MB really there;", len([p for p in fs if p.name.startswith(("film","doc"))]),"starred copies")
@step("place with a limit")
def _():
    os.makedirs("D:/Dropbox"); tab(4); press("Add an extra place"); time.sleep(2); pick("D:/Dropbox"); time.sleep(3); dd()
    for w in en():
        for c in w.descendants():
            if c.control_id()==1101: c.set_edit_text("Dropbox folder on the laptop")
            if c.control_id()==1102: c.set_edit_text("0.06")
    press("Add it"); time.sleep(1); shot("lim1"); dd(); press("Back up now"); time.sleep(1); idle(); shot("lim2"); dd(); newlog(); closeall(); tab(4); body(); shot("lim3"); head(); truth()
    press("Back up starred"); end("again"); closeall(); body(); truth()
    lvselect(None,"Dropbox"); press("Description and details"); time.sleep(.7); shot("limd"); dd(); closeall()
    lvselect(None,"Dropbox"); press("Change its size limit"); time.sleep(.6)
    for w in en():
        for c in w.descendants():
            if c.class_name()=="Edit" and c.is_visible(): c.set_edit_text("0.5")
    press("Save"); time.sleep(1); dd(); press("Back up starred"); end("lim4"); closeall(); body(); shot("lim5"); truth()
S=Drive("SMALL",mb=850)
@step("small drive, follow Keep less free")
def _():
    setup_drive(S,"Small","s"); press("Back up now"); end("s1"); closeall(); head(); body(); shot("s2")
    for k in range(4):
        big(); time.sleep(.8); shot(f"kf{k}"); 
        w=[x for x in en() if x.window_text()=="Settings"]
        if w:
            cb=[c for c in w[0].descendants() if c.control_id()==1138][0]; print("   choices",cb.item_texts()); cb.select("256 MB"); press("OK"); time.sleep(1.2); dd(); closeall()
        else: idle(60); closeall()
        newlog(); head(); shot(f"kfa{k}")
vis(S,src=src)
@step("move the file off by hand: drive copies deleted in Explorer")
def _():
    base=next(Path(S.root+"BRODALF").glob("*-*-*")); shutil.rmtree(base/"Documents"); S.unplug(); time.sleep(1); S.plug(); time.sleep(5); shot("gonecopies"); dd(); newlog(); closeall(); body(); head(); big(); idle(); closeall(); newlog(); head()
vis(S,src=src)
@step("same drive letter, other stick with the same label")
def _():
    S.unplug(); S2=Drive("SMALL",mb=850); time.sleep(4); shot("twin"); dd(); closeall(); S.plug(); time.sleep(4); shot("twin2"); dd(); newlog(); closeall(); tab(3); body(); popup("Back up...","twm")
