
from jj import *
PCN=[0]
def scenario(user):
    src=Path(f"C:/Users/{user}old/Files"); D=src/"Documents"; P=src/"Pictures"
    make(D); make(P,30,3,5)
    db=str(src.parent/"family.brodalf")
    cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
    R=Drive("RED"+user[0],mb=1300); B=Drive("BLUE"+user[0],mb=1300)
    cli("drive",db,R.root,"Red",quiet=True); cli("drive",db,B.root,"Blue",quiet=True); cli("backup",db,R.root,B.root,quiet=True)
    # a month later: work goes on; Blue only
    (D/"Folder 0"/"doc 000.txt").write_text("THESIS final chapter, written in the last month\n"*50); 
    for i in range(4): wfile(D/"New"/f"n{i}.txt",f"new {i}")
    cli("scan",db); cli("backup",db,B.root)
    T=tree(src); shutil.rmtree(src); os.remove(db); B.unplug(); 
    nd=Path(f"C:/Users/{user}/Documents"); nd.mkdir(parents=True,exist_ok=True)
    return R,B,T,nd
def en(): return [w for w in dlg() if w.is_enabled()]
def picker(): return any(c.class_name()=="DUIViewWndClassName" for w in dlg() for c in w.descendants())
def quiet_until(n=25):
    for i in range(n):
        if en(): return True
        time.sleep(.4)
def drive_dialogs(rules, nd, dbname, name, maxn=14):
    "answer each dialog with the first rule that fits; the folder asked for is the one named in the question before"
    want="Documents"; last=""
    for i in range(maxn):
        quiet_until(15); idle()
        if not en(): break
        shot(f"{name}{i}"); dd(); newlog()
        txt=" ".join(uiatext(w) for w in en()) if not picker() else ""
        if picker():
            t=en()[0].window_text(); 
            if "database" in t: pick(nd/dbname)
            else: (nd/want).mkdir(exist_ok=True); pick(nd/want)
        else:
            if 'Pictures\"' in txt or '"Pictures"' in txt: want="Pictures"
            elif '"Documents"' in txt: want="Documents"
            if not any(press(r) for r in rules): break
    newlog()
def state(nd,T,name):
    closeall(); tab(1); treesel("Documents"); lvselect(129,"Folder 0"); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 000"); shot(name); body(); head()
    p=nd/"Documents/Folder 0/doc 000.txt"; print("doc 000 on the PC begins:", p.read_text()[:30], "| New folder on the PC:", (nd/"Documents/New").exists())
def first(user):
    global R,B,T,nd
    R,B,T,nd=scenario(user)
    setapp(App(None)); maxi(); time.sleep(1); 
    press("Recover the database") if en() else cur().menu("File->Recover the database from a backup drive...")
    time.sleep(1.5)
    drive_dialogs(["Recover it","Restore it from my backup","Back it up from here"],nd,"family.brodalf",user+"-red")
    shot(user+"-redstate"); body(); head(); B.plug(); quiet_until(30); time.sleep(1)
@step("A: recover from Blue when asked, bring up to date")
def _():
    first("anna")
    quiet_until(15); shot("A-question"); dd()
    drive_dialogs(["Recover from this drive","It is somewhere else"],nd,"family (from Blue).brodalf","annablue")
    shot("A1"); dd(); newlog()
    quiet_until(10)
    if en() and press("Not now"): time.sleep(1); idle(); shot("A2-later"); head(); tab(0); shot("A2-status"); state(nd,T,"A2-files")
    closeall(); press("Bring them up to date"); time.sleep(1); shot("A3-again"); dd(); press("Bring them up to date"); time.sleep(3); idle(); quiet_until(5); shot("A4-done"); dd(); newlog(); head(); state(nd,T,"A5")
    print("New on the PC:", sorted(p.name for p in (nd/"Documents/New").glob("*")), "older left:", [str(p) for p in nd.rglob("*brodalf-older*")])
    closeall(); popup("Back up...","A6"); choose("Every"); end("A7"); closeall(); newlog(); shot("A8"); head(); cur().close(); R.unplug(); B.unplug()
@step("B: keep the open database")
def _():
    first("carl")
    dd(); press("Keep the open database"); time.sleep(1.5); idle(); newlog(); shot("B1"); body(); head()
    closeall(); cur().close(); R.unplug(); B.unplug()
@step("C: ransomware caught halfway, then Restore")
def _():
    global nd
    src=Path("C:/Users/dora/Docs"); make(src)
    db="C:/Users/dora/d.brodalf"
    cli("new",db,src,quiet=True); cli("scan",db,quiet=True)
    R=Drive("REDd",mb=1300); cli("drive",db,R.root,"Red",quiet=True); cli("backup",db,R.root,quiet=True)
    n=0
    for p in sorted(src.rglob("*")):
        if p.is_file() and n<35: p.write_bytes(os.urandom(300)); p.rename(str(p)+".locked"); n+=1
    cli("scan",db); cli("restore-plan",db); cli("restore",db,"C:/Users/dora/plain")
    setapp(App(db)); maxi(); idle(); closeall(); tab(1); treesel("Docs"); 
    for i in range(1,8):
        tab(i); 
        t=cur().texts()
        if "Restore everything" in t: shot("C1-tab"); print(t); break
    press("Restore everything"); time.sleep(1.5); shot("C2-question"); dd(); closeall(); cur().close()
