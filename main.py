from lab import *; from story_setup import *; import traceback, datetime
def step(name,f):
    print("=====",name,flush=True)
    try: return f()
    except Exception: traceback.print_exc()
def clock(days): ps(f"Set-Date (Get-Date).AddDays({days})"); print("clock now",datetime.datetime.now())
def dlgs(a,n):
    a.shot(n)
    for w in a.dialogs():
        print("DIALOG",repr(w.window_text()),w.class_name())
        try:
            for e in a.uia(w).descendants(): 
                x=e.window_text()
                if x: print("   ",e.element_info.control_type,repr(x[:900]))
        except Exception as e: print("uia",e)
def log(a):
    for c in a.win.descendants(class_name="Edit"):
        if c.control_id()==102: print("LOG",c.window_text()[-2500:])
ps("Set-Service w32time -StartupType Disabled; Stop-Service w32time")
def life(tag,partial):
    r=random.Random(11); W=Path("C:/"+tag); W.mkdir(); D=W/"Documents"; (D/"Private").mkdir(parents=True); db=W/"life.brodalf"
    for i in range(100): k=["docx","jpg","txt","pdf"][i%4]; (D/f"a{i:03}.{k}").write_bytes(make(k,r))
    for i in range(20): (D/"Private"/f"p{i:02}.docx").write_bytes(make("docx",r))
    cli("new",db,D); red=Drive(tag); cli("drive",db,red.root,tag); cli("backup",db,red.root,"--scan"); clock(7)
    for i in range(20): (D/"Private"/f"p{i:02}.docx").unlink(); (D/"Private"/f"p{i:02}.docx.gpg").write_bytes(b"\x8c\x0d\x04"+r.randbytes(9000))
    cli("backup",db,red.root,"--scan"); clock(45); (D/"new.txt").write_bytes(text(r)); cli("backup",db,red.root,"--scan"); clock(1); good=table(D)
    for p in [p for p in D.rglob("*") if p.is_file()]:
        if not partial or r.random()<.2 or (p.suffix==".gpg" and r.random()<.3): p.write_bytes(r.randbytes(p.stat().st_size))
    app=App(db,wait=8); step("opened",lambda:dlgs(app,tag+"-1-open"))
    step("backup",lambda:(app.button("Back up"),time.sleep(2),app.keys("{DOWN}{ENTER}"),time.sleep(12),dlgs(app,tag+"-2-after-backup"),log(app)))
    if app.dialogs(): step("close dialog",lambda:(app.keys("{ESC}"),time.sleep(2),dlgs(app,tag+"-2b")))
    step("restore tab",lambda:(app.menu("View->Restore\tCtrl+6") if 0 else app.keys("^6"),time.sleep(2),dlgs(app,tag+"-3-restore-tab"),print(app.texts()[-2500:])))
    step("restore everything",lambda:(app.button("Restore everything"),time.sleep(4),dlgs(app,tag+"-4-restore-all")))
    for k in range(6):
        ds=app.dialogs()
        if not ds: break
        t=" ".join(x.window_text() for x in ds); kids=[c.window_text() for w in ds for c in w.descendants() if c.window_text()]
        print("ROUND",k,t,kids[:30])
        if any(c.class_name()=="Edit" for w in ds for c in w.descendants()) and any("Folder" in (x or "") or "folder" in (x or "") for x in kids):
            app.keys(str(W/"back")+"{ENTER}") if 0 else step("folder dialog",lambda:folder(app,W/"back"))
        else: app.keys("{ENTER}")
        time.sleep(4); dlgs(app,f"{tag}-5-round{k}")
    time.sleep(8); dlgs(app,tag+"-6-end"); log(app)
    for out in W.glob("back*"):
        for base in [out,out/"Documents"]:
            if base.exists():
                g=table(base); print("RESULT",base,"good files",len(good),"missing",[p for p in good if p not in g][:30],"wrong",[p for p in good if p in g and g[p]!=good[p]][:30])
    print("CLI for comparison"); cli("restore",db,W/"cliback","--before-change"); g=table(W/"cliback"); print("CLI RESULT missing",[p for p in good if p not in g][:30],"wrong",[p for p in good if p in g and g[p]!=good[p]][:30])
    try: app.close()
    except Exception: traceback.print_exc()
    red.unplug()
def folder(app,to):
    to.mkdir(exist_ok=True)
    w=[w for w in app.dialogs() if any(c.class_name()=="Edit" for c in w.descendants())][0]
    e=[c for c in w.descendants(class_name="Edit") if c.is_visible()][-1]; e.set_text(str(to)); time.sleep(.5); app.shot("folder-"+to.parent.name); app.keys("{ENTER}"); time.sleep(3)
    if any(w.handle==x.handle for x in app.dialogs()): app.keys("{ENTER}")
step("life whole",lambda:life("whole",False))
step("life part",lambda:life("part",True))
