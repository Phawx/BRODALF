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
def window_away():
    r=st["r"]; p=on(r,"Trip")
    os.rename(p,str(p)+"-x"); cli("status",DB); os.rename(str(p)+"-x",p)
    lang("en"); app=st["app"]=App(DB,wait=6); showd(app,"start") ; pd(app,r"^Close|^Not now")
    app.shot("away-main"); print(maintext(app))
    pm(app,r"^Restore"); time.sleep(2); print(maintext(app)); pm(app,r"^Restore everything"); time.sleep(2); showd(app,"away-restore"); pd(app,r"^Cancel|^Close"); app.close()
step("window: the folder was away",window_away)
def mark():
    c=sqlite3.connect(DB); print(c.execute("UPDATE copies SET state='unreadable' WHERE path_on_media LIKE '%Trip%'").rowcount, c.execute("UPDATE media SET standing=standing|1024 WHERE label='Red'").rowcount); c.commit(); c.close()
    cli("status",DB); cli("need",DB)
def tour(l):
    lang(l); app=st["app"]=App(DB,wait=6)
    if app.dialogs(): showd(app,l+"-start"); pd(app,r"^Close|^Not now|^Schlie|^Nicht jetzt|^Cerrar|^Ahora no")
    app.shot(l+"-main"); print(maintext(app))
    if l=="en":
        print(app.menus())
    ids=[]
    for m in app.win.menu().items():
        sm=m.sub_menu()
        if not sm: continue
        for i in sm.items():
            if re.search(r"^(Drives|Laufwerke|Unidades|At risk|Files at risk|What needs|What to do|Gefährdet|Dateien|En riesgo)",i.text().replace("&","")): ids.append((i.text(),i.item_id()))
    print(ids)
    for n,(t,i) in enumerate(ids):
        app.win.post_message(0x111,i,0); time.sleep(2); print("*",t); app.shot(f"{l}-view{n}"); print(maintext(app)[:5000]); showd(app,f"{l}-dlg{n}"); pd(app,r"^Close|^Cancel|^Schlie|^Abbrechen|^Cerrar|^Cancelar"); app.keys("{ESC}")
    app.close()
def errs():
    step("mark",mark)
    for l in ("en","de","es"): step("window "+l, lambda: tour(l))
step("read errors",errs)
def chk():
    lang("en"); app=App(DB,wait=6); pd(app,r"^Close|^Not now")
    a=on(st["r"],"p1.jpg"); ps(f'icacls "{a}" /deny "*S-1-1-0:(R)"')
    pm(app,r"^Check"); time.sleep(3); showd(app,"check"); pd(app,r"^Check every|^Read|^Every|^OK|^Check"); time.sleep(2); idle(app); showd(app,"check-done"); app.shot("check-main"); print(maintext(app)); app.close()
    cli("status",DB)
step("check in the window",chk)
