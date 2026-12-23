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
@step("restore root from drives")
def _():
    press("Restore it from my backup"); time.sleep(1.5); shot("rr1"); dd()
    if picker(): 
        n=nd/"Documents"; n.mkdir(exist_ok=True); pick(n)
    for i in range(6):
        time.sleep(1); idle(); shot(f"rr2{i}"); dd(); newlog()
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        if picker(): n=nd/f"P{i}"; n.mkdir(exist_ok=True); pick(n)
        else: press("Restore") or press("OK") or press("Continue") or press("Yes") or press("Recover")
    closeall(); head(); body(); shot("after rr")
    print([str(p) for p in Path("C:/Users").glob("*/*/*") if "runner" not in str(p)][:40])
@step("blue comes home")
def _():
    B.plug(); time.sleep(5); shot("bl"); dd(); press("Recover from this drive"); 
    for i in range(6):
        time.sleep(1.5); idle(); shot(f"bl{i}"); dd(); newlog()
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        if picker(): pick(nd/"family2.brodalf")
        elif not (press("Recover") or press("Restore it from my backup") or press("Restore") or press("OK") or press("Yes") or press("Continue")): break
    closeall(); head(); body(); shot("bl after")
@step("scan and see")
def _():
    scan("sc"); closeall(); body(); head(); tab(3); body(); tab(6); body(); shot("sc6")
    for r in ("C:/Users/anna/Files","C:/Users/bob/Documents"):
        if os.path.exists(r): cmp(T,r)
@step("back up all")
def _():
    popup("Back up...","mb"); choose("Every"); end("bk"); closeall(); body(); head()
    print({k:len([1 for v in T.values() if v in onsum(k2)]) for k,k2 in (("red",R),("blue",B))}, len(T))
