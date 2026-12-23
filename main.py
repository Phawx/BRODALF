from jj import *
src=Path("C:/Users/Public/Anna"); make(src/"Documents"); make(src/"Pictures",40,4,8)
D=src/"Documents"; P=src/"Pictures"
db=str(src.parent/"family.brodalf")
setapp(App(None)); maxi()
@step("newdb")
def _(): newdb([D,P],db); shot("open"); tab(1); body()
R=Drive("RED",mb=1300)
@step("red")
def _():
    setup_drive(R,"Red WD 1TB","red"); press("Back up now"); end("red-done"); closeall(); body(); shot("main after red")
vis(R,src=src); print(ps(f"Get-ChildItem -Recurse -Depth 3 {R.root} | select -exp FullName | select -first 30"))
B=Drive("BLUE",mb=1500)
@step("blue")
def _():
    setup_drive(B,"Blue Seagate","blue"); press("Back up now"); end("blue-done"); closeall(); 
    tab(3); shot("drives tab"); body(); tab(2); body(); 
vis(R,B,src=src)
@step("menus")
def _():
    a=cur()
    popup("Back up...","m-backup"); a.keys("{ESC}{ESC}"); popup("Check drive","m-check"); a.keys("{ESC}{ESC}"); popup("Drives","m-drives"); a.keys("{ESC}{ESC}"); closeall()
    press("Files at risk"); shot("risk"); dd(); closeall(); press("Settings"); shot("settings"); dd(); closeall()
@step("rotate: blue out, changes")
def _():
    B.unplug(); time.sleep(3); shot("blue out"); dd(); newlog()
    for i in range(5): wfile(D/"Folder 1"/f"new {i}.txt","new "*50+str(i))
    wfile(D/"Folder 0"/"doc 000.txt","edited v2")
    (P/"Folder 2").rename(P/"Holiday 2026")
    (D/"Folder 3"/"doc 003.txt").unlink()
    press("Scan now"); end("scanned"); closeall(); tab(1); shot("files after change"); body(); tab(2); shot("next"); body(); tab(3); body()
    popup("Back up...","m-backup2"); choose("Red"); end("backed red"); closeall(); body(); tab(1); shot("after red 2")
vis(R,B,src=src)
@step("week 3: red out, blue in")
def _():
    R.unplug(); time.sleep(2); B.plug(); time.sleep(4); shot("blue in"); dd(); closeall(); tab(3); body(); tab(2); body()
    wfile(D/"Folder 0"/"doc 000.txt","edited v3 longer")
    # back up straight without scan
    popup("Back up...","m3"); choose("Blue"); end("blue 2"); closeall(); body(); shot("w3")
    cli("status",db); cli("need",db)
vis(R if False else B,src=src)
@step("drive details")
def _():
    tab(3); lvselect(None,"Blue"); shot("sel blue"); body(allb=True); popup("More","more"); choose("Name"); shot("details"); dd(); closeall()
@step("a file's details")
def _():
    tab(1); a=cur()
    for c in a.win.descendants():
        if c.class_name()=="SysListView32" and c.control_id()==129: lvw=c
    lvselect(129,"Folder 0"); a.keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 000"); time.sleep(1); shot("file details"); body()
@step("restore selected file")
def _():
    a=cur(); (D/"Folder 0"/"doc 000.txt").unlink()
    press("Restore..."); time.sleep(1); shot("restore1"); dd(); menupop()
