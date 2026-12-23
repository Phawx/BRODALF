from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5); (D/"Empty folder").mkdir()
db="C:/Users/anna/family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=1300); B=Drive("BLUE",mb=1300)
cli("drive",db,R.root,"Red",quiet=True); cli("drive",db,B.root,"Blue",quiet=True); cli("backup",db,R.root,B.root,quiet=True)
wfile(D/"Folder 0"/"doc 000.txt","edited v2"); (P/"Folder 2").rename(P/"Holiday 2026"); (D/"Folder 3"/"doc 003.txt").unlink()
for i in range(4): wfile(D/"New"/f"n{i}.txt",f"new {i}")
cli("scan",db,quiet=True); cli("backup",db,B.root,quiet=True)     # only Blue has the latest
T={k:v for k,v in tree(src).items()}
shutil.rmtree(src); os.remove(db); B.unplug()
nd=Path("C:/Users/bob/Documents"); nd.mkdir(parents=True,exist_ok=True)
def picker(): return any("Choose where" in w.window_text() or "Choose a folder" in w.window_text() or "Choose the folder" in w.window_text() or "Where is" in w.window_text() or any(c.class_name()=="DUIViewWndClassName" for c in w.descendants()) for w in dlg())
setapp(App(None)); maxi()
@step("recover from red (older)")
def _():
    shot("start"); dd(); cur().menu("File->Recover the database from a backup drive..."); time.sleep(2); dd(); press("Recover it"); time.sleep(1); dd(); pick(nd/"family.brodalf"); time.sleep(2); idle(); shot("opened"); dd()

def quiet_until(n=25):
    "wait until a dialog is up or idle"
    for i in range(n):
        if [w for w in dlg() if w.is_enabled()]: return True
        time.sleep(.4)
@step("restore both roots from Red, as asked")
def _():
    k=0
    for i in range(10):
        quiet_until(20); idle(); d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        shot(f"rr{i}"); dd(); newlog()
        if picker():
            n=nd/("Documents" if k==0 else "Pictures"); k+=1; n.mkdir(exist_ok=True); pick(n)
        elif not (press("Restore it from my backup") or press("Back it up from here") or press("Restore") or press("OK")): break
    time.sleep(1); idle(); shot("restored"); newlog(); body(); head(); cmp(T,str(nd)) if False else None
    print("doc000 now:", (nd/"Documents/Folder 0/doc 000.txt").read_text()[:20], "| New there:", (nd/"Documents/New").exists())
@step("Blue comes from the parents' house")
def _():
    B.plug(); quiet_until(30); time.sleep(1); shot("bl"); dd(); newlog(); 
    for i in range(8):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        if picker(): 
            t=d[0].window_text(); print("   picker",t)
            pick(nd/"family2.brodalf") if "database" in t else pick(nd/"Documents")
        elif not (press("Recover from this drive") or press("Recover it") or press("It is somewhere else") or press("Back it up from here") or press("OK") or press("Yes")): break
        time.sleep(1.5); quiet_until(8); idle(); shot(f"bl{i}"); dd(); newlog()
    head(); body(); shot("bl after"); 
@step("scan, follow the window")
def _():
    print("doc000 now:", (nd/"Documents/Folder 0/doc 000.txt").read_text()[:20], "| New there:", (nd/"Documents/New").exists())
    closeall(); scan("sc"); 
    for i in range(3):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        if picker(): pick(nd/"Pictures")
        elif not press("It is somewhere else"): break
        time.sleep(1.5); idle(); dd()
    closeall(); body(); head(); shot("sc2"); tab(2); body(); tab(3); body(); shot("sc3")
    press("Review it"); time.sleep(1); shot("rev"); dd(); closeall()
@step("follow big button twice")
def _():
    for i in range(2):
        big(); time.sleep(1); shot(f"big{i}"); dd(); menupop(); closemenu(); idle(); newlog(); closeall()
    head(); shot("end"); tab(1); body()
    print("doc000 now:", (nd/"Documents/Folder 0/doc 000.txt").read_text()[:20], "| New there:", (nd/"Documents/New").exists())
