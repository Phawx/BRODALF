from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,12,10)
db=r"C:\Users\anna\family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=2500); cli("drive",db,R.root,"Red",quiet=True); cli("backup",db,R.root,quiet=True)
def en(): return [w for w in dlg() if w.is_enabled()]
setapp(App(db,5)); maxi(); idle(); closeall(); newlog()
S=Drive("SMALL",mb=620)
@step("small drive, follow Keep less free")
def _():
    setup_drive(S,"Small","s"); press("Back up now"); time.sleep(1); idle(); shot("s1"); dd(); closeall(); tab(3); head(); body(); shot("s2")
    for k in range(4):
        big(); time.sleep(.8); shot(f"kf{k}"); dd()
        w=[x for x in en() if x.window_text()=="Settings"]
        if w:
            cb=[c for c in w[0].descendants() if c.control_id()==1138][0]; print("   choices",cb.item_texts()); cb.select("256 MB" if k==0 else "128 MB"); press("OK"); time.sleep(1.2); dd(); closeall()
        else: idle(60); closeall()
        newlog(); head(); shot(f"kfa{k}")
        if not [c for c in cur().win.descendants(class_name="Button") if c.is_visible() and c.control_id()==125 and not c.window_text().startswith("Check")]: break
vis(S,src=src)
@step("copies deleted in Explorer")
def _():
    base=[p for p in Path(S.root+"BRODALF").iterdir() if p.is_dir()][0]; shutil.rmtree(base/"Documents"); S.unplug(); time.sleep(1); S.plug(); time.sleep(5); shot("gonecopies"); dd(); newlog(); closeall(); body(); head(); big(); time.sleep(1); idle(); dd(); closeall(); newlog(); head(); shot("gc2")
vis(S,src=src)
@step("whole BRODALF folder deleted while plugged in, then the ID file only")
def _():
    base=[p for p in Path(R.root+"BRODALF").iterdir() if p.is_dir()][0]; (base/"BRODALF.media").unlink(); R.unplug(); time.sleep(1); R.plug(); time.sleep(5); shot("noid"); dd(); newlog(); closeall(); body(); head(); shot("noid2")
    press("Set it up again"); time.sleep(1)
    for i in range(5):
        if not en(): break
        shot(f"again{i}"); dd()
        press("Yes") or press("It is Red") or press("Its copies") or press("Set up drive") or press("Back up now") or press("OK"); time.sleep(1.2); idle()
    newlog(); closeall(); body(); head(); shot("noid3")
vis(R,S,src=src)
@step("drive cloned")
def _():
    shutil.copytree; C=Drive("COPY",mb=2500); shutil.copytree(R.root+"BRODALF",C.root+"BRODALF"); time.sleep(1); C.unplug(); C.plug(); time.sleep(5); shot("clone"); dd(); newlog(); body(); head()
    for i in range(4):
        if not en(): break
        press("Make") or press("Keep both") or press("Set up") or press("OK"); time.sleep(1.5); idle(); shot(f"clone{i}"); dd()
    newlog(); closeall(); body(); head()
@step("read-only drive and Not now, never ask")
def _():
    closeall(); print(ps(f"Get-Partition -DriveLetter {S.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $true")); (D/"new one.txt").write_text("x"*100); scan("ro"); closeall(); popup("Back up...","rom"); choose("Small"); time.sleep(1); idle(); shot("ro1"); dd(); newlog(); closeall(); head(); body()
    print(ps(f"Get-Partition -DriveLetter {S.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $false"))
