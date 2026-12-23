from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5)
db="C:/Users/anna/family.brodalf"; PW="correct horse battery"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
setapp(App(db,5)); maxi(); idle()
R=Drive("RED",mb=1300)
def edits(w,vals):
    es=[c for c in w.descendants() if c.is_visible() and c.is_enabled() and c.class_name()=="Edit"]
    print("   edits",[(e.control_id()) for e in es])
    for e,v in zip(es,vals): e.set_edit_text(v)
def passes(maxn=4,name="p"):
    for i in range(maxn):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: return
        w=d[0]; ids=[c.control_id() for c in w.descendants() if c.is_visible()]
        shot(f"{name}{i}"); dd()
        if 1011 in ids: edits(w,[PW,PW]); time.sleep(.6); shot(f"{name}{i}f"); press("Set passphrase",w) or press("OK",w) or press("Set",w) or press("Unlock",w) or press("Continue",w)
        else:
            if not (press("Back up now",w) or press("Later",w) or press("Not now",w) or press("OK",w) or press("Close",w) or press("Continue",w)): return
        time.sleep(1.2); idle(40)
@step("encrypted drive by window")
def _():
    setup_drive(R,"Red locked","enc",passw=PW,hide=False); passes(6,"e"); end("enc done"); closeall(); body(); head(); shot("enc main")
print("plain contents on drive:", len(set(tree(src).values()) & onsum(R)), "of", len(tree(src)))
print(ps(f"Get-ChildItem -Recurse -Depth 3 {R.root} | select -exp FullName | select -first 25"))
B=Drive("BLUE",mb=1300)
@step("plain blue")
def _():
    setup_drive(B,"Blue","blue"); press("Back up now"); passes(3,"b"); end("blue done"); closeall(); tab(5); shot("encryption tab"); body(allb=True); tab(3); body()
vis(B,src=src)

@step("recovery sheet")
def _():
    press("Make the recovery sheet"); time.sleep(1); shot("sheet"); dd(); press("Put a recovery key on it"); time.sleep(1); dd(); pick("C:/Users/anna/sheet.txt"); time.sleep(1); shot("sheet2"); dd()
    for i in range(3):
        if [w for w in dlg() if w.is_enabled()]: press("OK") or press("Close") or press("I have") or press("Done"); dd()
    closeall(); head()
    for p in Path("C:/Users/anna").glob("*"): 
        print(p, p.stat().st_size if p.is_file() else "")
        if p.name.startswith("sheet"):
            import re; t=p.read_text("utf-8","replace"); print(re.sub(r"[A-Z0-9]{4,}(-[A-Z0-9]{4,}){3,}","[recovery key redacted]",t)[:3500])
@step("star + place")
def _():
    os.makedirs("D:/Dropbox")
    tab(1); treesel("Documents"); lvselect(129,"Folder 0"); press("Star it"); time.sleep(.5); press("Not now")
    treesel("Pictures"); lvselect(129,"Big"); press("Star it"); dd(); closeall(); tab(4); body()
    press("Add an extra place"); time.sleep(1); shot("place1"); dd()
    pick("D:/Dropbox"); time.sleep(1); shot("place2"); dd()
    for w in dlg():
        if w.is_enabled(): 
            es=[c for c in w.descendants() if c.is_visible() and c.class_name()=="Edit"]
            print([(e.control_id(),e.window_text()) for e in es]); 
            if es: es[0].set_edit_text("Dropbox folder on the laptop")
            for e in es:
                if e.control_id()==1120: e.set_edit_text("0.02")
    shot("place3"); dd(); press("Add") or press("OK") or press("Set up"); time.sleep(1); shot("place4"); dd()
    if dlg(): press("Back up") or press("OK"); time.sleep(1); passes(3,"pl")
    end("place done"); closeall(); tab(4); shot("star tab"); body(allb=True); head()
    print(ps("Get-ChildItem -Recurse D:\\Dropbox | select -exp FullName | select -first 40"))
@step("raise limit")
def _():
    lvselect(None,"Dropbox"); press("Change its size limit"); time.sleep(.6); shot("limit"); dd()
    for w in dlg():
        es=[c for c in w.descendants() if c.is_visible() and c.class_name()=="Edit"]
        
        for e in es:
            if e.control_id()==1120: e.set_edit_text("1")
    press("OK") or press("Save"); time.sleep(.6); dd(); press("Back up starred files"); time.sleep(1); passes(3,"q"); end("place2 done"); closeall(); body(); shot("star tab2")
print(ps("Get-ChildItem -Recurse D:\\Dropbox | select -exp FullName | select -first 60"))
@step("place gone")
def _():
    os.rename("D:/Dropbox","D:/Dropbox moved"); time.sleep(1); cur().win.minimize(); time.sleep(.5); cur().win.restore(); cur().win.set_focus(); press("Refresh"); time.sleep(2); shot("gone"); dd(); body(); head()
    os.rename("D:/Dropbox moved","D:/Dropbox")
@step("encrypt a folder on plain drive")
def _():
    tab(1); treesel("Documents"); lvselect(129,"Folder 1"); press("Encrypt it"); time.sleep(1); shot("encf"); dd(); 
    press("Encrypt") if dlg() else None; time.sleep(1); shot("encf2"); dd(); closeall(); tab(5); shot("enc tab"); body(); tab(1); lvselect(129,"Folder 1"); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 007"); shot("enc file"); body(); tab(2); body()
    wfile(D/"Folder 1"/"doc 001.txt","secret new"); scan("s"); closeall(); popup("Back up...","mb"); choose("Every") ; passes(3,"z"); end("bk"); closeall(); body(); head()
print("plain secret on blue?", hashlib.sha256(b"secret new").hexdigest() in onsum(B))
@step("reopen; new pc with encrypted only")
def _():
    closeall(); cur().close(); T=tree(src); 
    global TT; TT=T
    os.rename(db,db+".old"); shutil.rmtree(os.path.expandvars(r"%LOCALAPPDATA%\BRODALF"),ignore_errors=True); B.unplug(); os.rename(src,"C:/Users/anna/hidden")
    setapp(App(None)); maxi(); press("Recover the database"); time.sleep(2); shot("n0"); dd()
    for i in range(6):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        ids=[c.control_id() for c in d[0].descendants() if c.is_visible()]
        if any(c.class_name()=="DUIViewWndClassName" for w in d for c in w.descendants()): pick("C:/Users/anna/new.brodalf")
        elif 1011 in ids: edits(d[0],[PW]); press("OK",d[0]) or press("Unlock",d[0]) or press("Open",d[0])
        else: press("Open it") or press("Recover") or press("Use") or press("OK") or press("Yes") or press("Save") or press("Not now") or press("Close")
        time.sleep(1.5); idle(); shot(f"n1{i}"); dd()
    closeall(); body(); head(); shot("n2")
@step("restore all")
def _():
    tab(6); press("Restore everything"); time.sleep(1); dd(); press("Only the files") if not any("Choose where" in w.window_text() for w in dlg()) else None; o=Path("C:/back"); o.mkdir(); pick(o); time.sleep(1); shot("nr"); 
    for i in range(3):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: break
        dd(); ids=[c.control_id() for c in d[0].descendants() if c.is_visible()]
        if 1011 in ids: edits(d[0],[PW]); press("OK",d[0]) or press("Unlock",d[0]) or press("Restore",d[0])
        else: press("Restore") or press("Continue") or press("OK")
        time.sleep(1); idle(); shot(f"nr{i}")
    end("nrend"); closeall(); body(); cmp(TT,o)
