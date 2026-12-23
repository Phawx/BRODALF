from jj import *
src=Path("C:/Users/Public/Anna"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,40,10)   # 400 MB of films
db=str(src.parent/"family.brodalf")
cli("new",db,D,P,quiet=True); cli("scan",db)
R=Drive("OLDRED",mb=900)
setapp(App(db,5)); maxi(); idle()
@step("small drive")
def _():
    shot("open"); dd(); 
    if dlg(): setup_drive(R,"Old Red","red")
    press("Back up now"); end("red-done"); closeall(); tab(3); shot("drives"); body(); head()
vis(R,src=src)
B=Drive("BLUE",mb=2500)
@step("blue bigger")
def _():
    setup_drive(B,"Blue","blue"); press("Back up now"); end("blue-done"); closeall(); body(); head(); tab(2); shot("next"); body()
vis(R,B,src=src)
@step("follow big button")
def _():
    big(); shot("big1"); dd(); menupop()
    end("big1b"); closeall(); body(); head()
G=Drive("GREEN",mb=2500)
@step("green")
def _():
    setup_drive(G,"Green","green"); press("Back up now"); end("green-done"); closeall(); body(); head(); shot("green main")
vis(R,B,G,src=src)
@step("red dies: unplugged, mark broken")
def _():
    R.unplug(); time.sleep(2); tab(3); lvselect(None,"Old Red"); popup("More","more"); choose("Mark"); shot("mark1"); dd()
    press("Broken") or press("Mark it") ; time.sleep(1); shot("mark2"); dd(); 
    for i in range(3):
        if dlg(): press("Broken") or press("It is broken") or press("Mark") or press("OK"); time.sleep(1); shot(f"mark3{i}"); dd()
    closeall(); body(); head(); shot("after mark")
    cli("need",db); cli("sets",db); cli("drives",db)
@step("found again")
def _():
    R.plug(); time.sleep(4); shot("red back"); dd(); newlog(); closeall(); body(); head()
@step("blue corrupt: check")
def _():
    n=0
    for b,ds,fs in os.walk(B.root+"BRODALF"):
        for f in fs:
            p=os.path.join(b,f)
            if f.startswith("film") and n<2:
                st=os.stat(p); 
                with open(p,"r+b") as h: h.seek(5000); h.write(b"XXXXXXXXXXXX")
                os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); n+=1; print("corrupted",p)
            elif f.startswith("doc 01") and n<4: os.remove(p); n+=1; print("removed",p)
    popup("Check drive","check menu"); choose("Blue"); time.sleep(1); shot("check"); dd(); menupop()
    choose("Check every") if not dlg() else press("Check every"); end("checked"); closeall(); body(); head(); shot("after check")
    tab(2); shot("next"); body()
    big(); shot("big fix"); dd(); end("fixed"); closeall(); head(); body()
vis(B,G,src=src)
@step("wiped green")
def _():
    print(ps(f"Format-Volume -DriveLetter {G.letters[0]} -FileSystem NTFS -NewFileSystemLabel GREEN -Force -Confirm:$false"))
    cur().win.minimize(); time.sleep(1); cur().win.restore(); cur().win.set_focus(); time.sleep(3); shot("green wiped"); dd(); body(); head()
    cur().app; G.unplug(); time.sleep(2); G.plug(); time.sleep(4); shot("green wiped replug"); dd()
    d=dlg()
    if d: press("Set it up again") or press("Set it up"); time.sleep(1); shot("w2"); dd(); press("It is Green") or press("Set it up"); time.sleep(1); shot("w3"); dd(); press("Set up drive"); press("Back up now"); end("w4"); closeall(); body(); head()
vis(R,B,G,src=src)
@step("end")
def _():
    cli("sets",db); cli("status",db); cur().close()
