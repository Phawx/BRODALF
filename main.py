from jj import *
src=Path("C:/Users/Public/Anna"); make(src/"Documents"); make(src/"Pictures",40,4,8)
db=str(src.parent/"family.brodalf")
setapp(App(None)); 
@step("new by window")
def _():
    maxi(); press("New database"); press("Add a folder"); shot("pick"); pick(src/"Documents"); press("Add a folder"); pick(src/"Pictures"); shot("roots"); dd()
    press("Next"); shot("where"); pick(db); idle(); shot("opened"); dd(); body()
@step("dialogs left")
def _():
    closeall(); 
    for i in range(1,7): tab(i); shot(f"tab{i}"); body()
R=Drive("RED",mb=2500)
@step("plug red")
def _():
    time.sleep(4); shot("red plugged"); dd()
    press("Set it up"); shot("s1"); dd(); 
    d=dlg()
    if d: press("OK") or press("Set it up")
    time.sleep(1); shot("s2"); dd(); press("Back up now"); time.sleep(1); shot("s3"); dd(); idle(); shot("s4"); dd(); closeall(); body()
vis(R,src=src)
print(ps(f"Get-ChildItem -Recurse -Depth 3 {R.root} | select -exp FullName | select -first 60"))
@step("tabs after")
def _():
    for i in range(1,7): tab(i); shot(f"tab{i}"); body()
B=Drive("BLUE",mb=1500)
@step("plug blue")
def _():
    time.sleep(4); shot("blue"); go(["Set it up","OK","Back up now"],"blue"); time.sleep(1); idle(); shot("blue done"); dd(); closeall(); 
    tab(3); shot("drives"); body(); A=cur(); A.win.set_focus(); toolbar("Back up..."); shot("menu"); menupop(); A=cur(); A.keys("{ESC}{ESC}"); toolbar("Check drive"); shot("menu2"); menupop(); A.keys("{ESC}{ESC}"); press("Files at risk"); shot("risk"); dd(); closeall(); toolbar("Drives"); shot("drv"); dd(); menupop(); A.keys("{ESC}"); closeall(); press("Settings"); shot("settings"); dd(); closeall()
vis(R,B,src=src)
@step("changes, red only")
def _():
    B.unplug(); time.sleep(3); shot("blue out"); dd()
    for i in range(5): wfile(src/"Documents"/"Folder 1"/f"new {i}.txt","new "*50+str(i))
    wfile(src/"Documents"/"Folder 0"/"doc 000.txt","edited v2")
    (src/"Pictures"/"Folder 2").rename(src/"Pictures"/"Holiday 2026")
    (src/"Documents"/"Folder 3"/"doc 003.txt").unlink()
    press("Scan now"); idle(); shot("scanned"); dd(); closeall(); tab(1); body(); tab(2); shot("next"); body(); tab(3); body(); A=cur(); A.win.set_focus(); toolbar("Back up..."); shot("menu"); menupop()
    cur().keys("{ESC}{ESC}"); tab(2); shot("nx")
    cli("status",db); cli("need",db)
