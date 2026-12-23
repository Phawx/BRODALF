from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5)
db=r"C:\Users\anna\family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=1500); B=Drive("BLUE",mb=1500)
cli("drive",db,R.root,"Red",quiet=True); cli("drive",db,B.root,"Blue","--location","Parents' house",quiet=True); cli("backup",db,R.root,B.root,quiet=True); cli("check",db,"Red"); cli("check",db,"Blue",quiet=True)
B.unplug()
@step("400 days on, Blue away all the time, Red used")
def _():
    print(ps("Stop-Service w32time -ErrorAction SilentlyContinue; Set-Date (Get-Date).AddDays(400)"))
    try:
        setapp(App(db,5)); maxi(); idle(); time.sleep(1); shot("y1"); dd(); newlog(); closeall(); body(); head()
        press("Check Red"); time.sleep(1); dd(); press("Check every copy"); end("y1 checked"); closeall(); 
        wfile(D/"Folder 0"/"doc 000.txt","edited a year later"); scan("y1scan"); closeall(); popup("Back up...","y1m"); choose("Red"); end("y1b"); closeall()
        tab(3); shot("y1 drives"); body(); head(); press("Files at risk"); shot("y1 risk"); dd(); closeall(); tab(1); lvselect(129,"Folder 0"); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 006"); shot("y1 file"); body()
        cur().menu("View->Status of every drive..."); time.sleep(1); shot("y1 status"); dd(); closeall()
        # undo the edit, so that nothing at all waits
        closeall(); cur().close()
    finally: print(ps("Set-Date (Get-Date).AddDays(-400)"))
@step("take in the parent")
def _():
    B.plug(); time.sleep(2); setapp(App(db,5)); maxi(); idle(); closeall(); newlog(); big(); end("b0"); closeall()
    make(src/"Letters",10,0); tab(1); press("Add backup root"); pick(src); time.sleep(1); press("Make them part"); time.sleep(1); idle(); shot("taken"); dd(); closeall(); body(); head(); tab(2); body()
    popup("Back up...","mm"); choose("Every"); end("bk"); closeall(); head(); tab(1); body(); shot("taken2")
vis(R,B,src=src)
for d in (R,B): print(sorted(set(tree(d.root+"BRODALF").values()).__len__() for _ in [0]), sum(1 for p in Path(d.root+"BRODALF").rglob("*") if p.is_file()))
@step("stop a root / rename file by case / long names / odd names")
def _():
    (src/"Letters"/"Folder 0").rename(src/"Letters"/"FOLDER 0"); wfile(src/"Letters"/"Grüße ß 日本 & co.txt","x"); 
    os.rename(D/"Folder 1"/"doc 001.txt", D/"Folder 1"/"DOC 001.TXT")
    scan("case"); closeall(); body(); popup("Back up...","mm2"); choose("Every"); end("bk2"); closeall(); head()
@step("two small drives that share the load")
def _():
    R.unplug(); B.unplug(); time.sleep(1); closeall(); cur().close()
    s2=Path("C:/Users/eva/Videos"); 
    for i in range(45): wfile(s2/f"clip {i:02d}.mp4", rnd(10<<20))
    db2=r"C:\Users\eva\eva.brodalf"; cli("new",db2,s2,quiet=True); cli("scan",db2,quiet=True); cli("target",db2,"1")
    setapp(App(db2,5)); maxi(); idle(); closeall()
    A1=Drive("ONE",mb=800); setup_drive(A1,"One","one"); press("Back up now"); end("one done"); closeall(); body(); head()
    A1.unplug(); time.sleep(2); shot("one out"); head()
    A2=Drive("TWO",mb=800); setup_drive(A2,"Two","two"); press("Back up now"); end("two done"); closeall(); tab(3); body(); head(); shot("two main")
    vis(A1 if False else A2,src=s2)
    tab(6); press("Restore everything"); time.sleep(1); o=Path("C:/evaback"); o.mkdir(); pick(o); dd(); press("Restore"); end("eva r1"); closeall(); body()
    A2.unplug(); A1.plug(); time.sleep(4); shot("one in"); dd(); press("Restore..."); time.sleep(1); shot("rbtn"); dd(); press("Continue the restore"); end("eva r2"); closeall(); body(); cmp(tree(s2),o)
    # now the bigger drive
    A3=Drive("THREE",mb=2500); setup_drive(A3,"Three big","three"); press("Back up now"); end("three done"); closeall(); tab(3); body(); head(); shot("three")
    lvselect(None,"One"); popup("More","mo"); choose("Mark lost"); time.sleep(1); shot("lost one"); dd(); press("Cancel")
