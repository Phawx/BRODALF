from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5)
db="C:/Users/anna/family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=1500); B=Drive("BLUE",mb=1500)
cli("drive",db,R.root,"Red",quiet=True); cli("drive",db,B.root,"Blue",quiet=True); cli("backup",db,R.root,B.root,quiet=True)
B.unplug()
setapp(App(db,5)); maxi(); idle()
@step("add a root by window")
def _():
    make(src/"Music",20,2,4); tab(1); press("Add backup root"); shot("add"); dd(); pick(src/"Music"); time.sleep(1); idle(); shot("added"); dd(); closeall(); body(); head()
@step("add folder inside a root; add parent")
def _():
    press("Add backup root"); pick(D/"Folder 1"); time.sleep(1); shot("inside"); dd(); closeall(); 
    press("Add backup root"); pick(src); time.sleep(1); shot("parent"); dd(); closeall()
@step("rename a root's folder")
def _():
    (src/"Pictures").rename(src/"My photos"); scan("renamed root"); shot("rr"); 
    for i in range(3):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        r=press("Say where") or press("Choose where") or press("It is") 
        if not r: break
        time.sleep(1.2); shot(f"rr{i}"); dd(); pick(src/"My photos"); time.sleep(1.5); idle(); dd()
    closeall(); body(); head(); shot("rr main")
@step("change where by menu")
def _():
    cur().menu("Tools->Change where a backup root is..."); time.sleep(1); shot("ch"); dd(); menupop(); choose("Pictures"); time.sleep(1); shot("ch1"); dd(); 
    pick(src/"My photos"); time.sleep(1.5); idle(); shot("ch2"); dd(); closeall(); scan("ch3"); closeall(); body(); head()
@step("move folder between roots; delete root folder")
def _():
    shutil.move(D/"Folder 5", src/"Music"/"Folder 5"); scan("moved"); closeall(); body(); head()
    popup("Back up...","mb"); choose("Red"); end("bk red"); closeall(); body(); head()
vis(R,src=src)
@step("pulled out in the middle of a backup")
def _():
    B.plug(); time.sleep(4); dd(); closeall()
    for i in range(12): wfile(src/"Music"/"big"/f"b{i}.wav", rnd(25<<20))
    scan("bigscan"); closeall(); popup("Back up...","mb2"); choose("Blue"); time.sleep(.5); shot("running")
    try: B.unplug()
    except Exception as e: print("unplug",e)
    time.sleep(1); end("pulled"); shot("pulled2"); body(); head(); closeall()
    B.plug(); time.sleep(4); shot("back in"); dd(); body(); head(); big(); time.sleep(1); end("again"); closeall(); body(); head()
vis(B,src=src)
print("tmp left:", [str(p) for p in Path(B.root).rglob("*.brodalf-tmp")])
@step("ransomware")
def _():
    for b,ds,fs in os.walk(src/"Documents"):
        for f in fs: wfile(Path(b)/f, rnd(900))
    scan("rans"); shot("rans"); dd(); closeall(); body(); head(); popup("Back up...","mr"); choose("Red"); time.sleep(1); shot("mass"); dd()
    press("Show the changed files"); time.sleep(1); shot("massl"); dd(); press("Restore all of these"); time.sleep(1); dd(); o=Path("C:/asbefore"); o.mkdir(); pick(o); time.sleep(1); idle(); shot("massr"); dd(); closeall(); body()
    print(len(tree(o)),"files restored")
@step("lost stick")
def _():
    B.unplug(); time.sleep(2); tab(3); lvselect(None,"Blue"); press("More"); shot("mm"); choose("Mark lost"); time.sleep(1); shot("ml"); dd()
    press("Mark") or press("Lost") or press("It is lost"); time.sleep(1); shot("ml2"); dd(); closeall(); body(); head()
@step("full rename/case + clock on a year")
def _():
    closeall(); cur().close()
    print(ps("Stop-Service w32time -ErrorAction SilentlyContinue; Set-Date (Get-Date).AddDays(400)"))
    try:
        setapp(App(db,5)); maxi(); idle(); time.sleep(2); shot("year on"); dd(); closeall(); body(); head(); tab(3); shot("yo drives"); body()
        R.unplug(); time.sleep(2); R.plug(); time.sleep(4); shot("yo plug"); dd(); closeall(); cur().close()
    finally: print(ps("Set-Date (Get-Date).AddDays(-400)"))
