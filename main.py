from gui import *
import traceback, shutil, sqlite3, msvcrt, winreg
T0=time.time(); st={}
def step(name,f):
    print(f"\n\n######## {name}  t={time.time()-T0:.0f}",flush=True)
    try: return f()
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()
def lang(c):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,c)
W=Path("C:/q2"); PC=W/"Docs"; DB=W/"d.brodalf"
def tree(p): p=Path(p); return {str(f.relative_to(p)):f.read_bytes() for f in p.rglob("*") if f.is_file()}
def same(a,what):
    b=tree(PC); a=tree(a); print("SAME" if a==b else "DIFFERS", what, len(a), "of", len(b), sorted(set(b)-set(a))[:5], flush=True)
def on(d,rel): return next(Path(d.root+"BRODALF").rglob(rel))
def setup():
    (PC/"Trip").mkdir(parents=True)
    for i in range(15): (PC/"Trip"/f"p{i}.jpg").write_text(f"picture {i}"*50); (PC/f"d{i}.txt").write_text(f"document {i}"*50)
    st["r"]=Drive("Red"); st["b"]=Drive("Blue")
    cli("new",DB,PC); cli("target",DB,2); cli("scan",DB)
    for n,d in (("Red",st["r"]),("Blue",st["b"])): cli("drive",DB,d.root,n)
    cli("backup",DB,"Red")
step("set up",setup)
def away():
    r=st["r"]; p=on(r,"Trip")
    os.rename(p,str(p)+"-x"); cli("status",DB); os.rename(str(p)+"-x",p)
    cli("restore-plan",DB); cli("status",DB,quiet=True)
    os.rename(p,str(p)+"-x"); cli("status",DB,quiet=True); os.rename(str(p)+"-x",p)
    print("restore",cli("restore",DB,W/"o1")); same(W/"o1","a restore after a folder was away")
step("away and back",away)
def access():
    r=st["r"]; a=on(r,"p1.jpg"); b=on(r,"p2.jpg")
    ps(f'icacls "{a}" /deny "*S-1-1-0:(R)"')
    ps_hold=subprocess.Popen(["powershell","-NoProfile","-Command",f'$f=[IO.File]::Open("{b}","Open","Read","None"); Start-Sleep 600'])
    time.sleep(6)
    cli("check",DB,"Red"); cli("status",DB); cli("drives",DB); cli("need",DB)
    cli("restore",DB,W/"o2"); 
    ps(f'icacls "{a}" /remove:d "*S-1-1-0"'); ps_hold.kill(); time.sleep(2)
    cli("restore",DB,W/"o3"); same(W/"o3","a restore once they can be read"); cli("status",DB)
step("no permission, and open in another program",access)

def hold(names):
    """Reading these copies fails: their first bytes are locked"""
    ps1=";".join(f'$f{n}=[IO.File]::Open("{on(st["r"],x)}","Open","ReadWrite","ReadWrite,Delete"); $f{n}.Lock(0,100)' for n,x in enumerate(names))
    st["h"]=subprocess.Popen(["powershell","-NoProfile","-Command",ps1+"; Start-Sleep 900"]); time.sleep(6)
def goto(app,rx):
    for m in app.win.menu().items():
        sm=m.sub_menu()
        if not sm: continue
        for i in sm.items():
            if re.search(rx,i.text().replace("&","")) and not i.sub_menu(): app.win.post_message(0x111,i.item_id(),0); time.sleep(2.5); return print("*",i.text())
    print("no menu",rx)
def logtext(app): print("LOG", "\n".join(c.window_text() for c in app.win.descendants() if "BRODALF"!=c.window_text() and "plugged in." in c.window_text())[-4000:])
def rest(app,name,dest):
    goto(app,r"^Restore\t|^Restore$"); 
    print([c.window_text() for c in app.win.descendants(class_name="Button") if c.is_visible()])
    pm(app,r"^Restore everything"); time.sleep(2)
    for i in range(7):
        if not app.dialogs(): break
        L=dtexts(app); showd(app,f"{name}-{i}")
        if any(t.startswith("Select Folder") or t.startswith("Folder:") for k,t,c in L):
            os.makedirs(dest,exist_ok=True)
            for k,t,c in L:
                if k=="Edit" and "Folder" in (c.window_text() or ""): pass
            app.keys("%d"); app.keys(dest.replace("(","{(}")+"{ENTER}"); time.sleep(1.5); pd(app,r"^Choose this folder|^Select Folder"); idle(app); continue
        if not pd(app,r"^Restore everything",r"^Restore \d|^Restore",r"^Continue|^OK|^Close"): break
        idle(app)
    idle(app); app.shot(name+"-done"); logtext(app)
def win_away():
    r=st["r"]; p=on(r,"Trip")
    os.rename(p,str(p)+"-x"); cli("status",DB,quiet=True); os.rename(str(p)+"-x",p)
    lang("en"); app=st["app"]=App(DB,wait=6); rest(app,"away",r"C:\q2\w1"); 
    app.close(); print([t for t in os.listdir("C:/q2/w1")] if os.path.isdir("C:/q2/w1") else "no folder"); 
    d=Path("C:/q2/w1"); d=d/"Docs" if (d/"Docs").is_dir() else d
    if d.is_dir(): same(d,"window restore after a folder was away")
step("window: the folder was away",win_away)
def win_errors():
    hold([f"p{i}.jpg" for i in range(6)])
    app=st["app"]=App(DB,wait=6)
    pm(app,r"^Check drive"); time.sleep(1.5); app.keys("{DOWN}{DOWN}{ENTER}"); time.sleep(3); showd(app,"check"); pd(app,r"^Check every|^Read|^Every|^OK|^Check"); idle(app); time.sleep(2); app.shot("check-done"); showd(app,"check-done"); logtext(app)
    goto(app,r"^Status of every"); app.shot("status"); showd(app,"status"); pd(app,r"^Close"); 
    pm(app,r"^Drives"); time.sleep(2); showd(app,"drives"); pd(app,r"^Close"); app.keys("{ESC}")
    goto(app,r"^Next backup"); app.shot("next"); 
    goto(app,r"^Files at ris"); showd(app,"risk"); pd(app,r"^Close")
    rest(app,"errors",r"C:\q2\w2"); app.close()
    cli("status",DB); cli("need",DB)
step("window: read errors",win_errors)
def win_again():
    st["h"].kill(); time.sleep(3)
    for l in ("de","es"):
        lang(l); app=App(DB,wait=6); goto(app,r"^Status (jedes|aller)|^Laufwerksstatus|^Estado de"); app.shot(l+"-status"); showd(app,l+"-status"); pd(app,r"^Schlie|^Cerrar"); app.close()
    lang("en"); app=App(DB,wait=6); rest(app,"again",r"C:\q2\w3"); app.shot("again"); app.close(); cli("status",DB); cli("check",DB,"Red"); cli("status",DB)
step("window: the drive reads again",win_again)
