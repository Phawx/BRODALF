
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
@step("A: recover from Blue when asked")
def _():
    first("anna")
    drive_dialogs(["Recover from this drive","It is somewhere else"],nd,"family (from Blue).brodalf","annablue")
    shot("A1"); body(); head(); state(nd,T,"A2")
    big(); idle(); closeall(); popup("Back up...","A3"); choose("Every"); end("A4"); closeall(); state(nd,T,"A5"); newlog()
    press("Review"); time.sleep(1); shot("A6"); dd(); closeall(); cur().close(); R.unplug(); B.unplug()
@step("B: keep the open database")
def _():
    first("carl")
    dd(); press("Keep the open database"); time.sleep(1.5); idle(); newlog(); shot("B1"); body(); head(); tab(3); body(); 
    popup("Back up...","B2"); choose("Blue"); end("B3"); closeall(); body(); head(); state(nd,T,"B4"); tab(3); body(); shot("B5")
    print("newest thesis on Blue:", [str(p) for p in Path(B.root+"BRODALF").rglob("doc 000*")])
    closeall(); cur().close()
    cli("recover",B.root,r"C:\Users\carl\again.brodalf"); cli("versions",r"C:\Users\carl\again.brodalf","Documents","Folder 0/doc 000.txt"); cli("search",r"C:\Users\carl\again.brodalf","n0.txt")
