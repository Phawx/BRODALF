from setup import *
S={}; n=[0]
def sh(m): n[0]+=1; show(S["app"],f"{n[0]:02}-{m}")
def a():
    fill(); w(DOCS/"only on the drive.txt","deleted from the PC later",10)
    S["red"]=Drive("Red",mb=1300)
    cli("new",DB,DOCS,PICS,quiet=True); cli("drive",DB,S["red"].root,"Red",quiet=True); cli("backup",DB,"--plugged","--scan",quiet=True)
    os.remove(DOCS/"only on the drive.txt"); w(DOCS/"Letters/letter 1.txt","letter 1 second"); cli("backup",DB,"--plugged","--scan")
    S["want"]=tree(DOCS)
def moved():   # the person tidies the drive in Explorer
    r=Path(S["red"].root); os.makedirs(r/"Backups"); os.rename(r/"BRODALF",r/"Backups/BRODALF")
    app=S["app"]=App(DB,wait=9); sh("moved-open"); print(app.texts()[:3500])
def opened(app):
    if app.dialogs():
        sh("start-dialog")
        for i in range(3):
            if app.dialogs(): app.keys("{ESC}"); time.sleep(1.5)
def movedonly():
    r=Path(S["red"].root); os.makedirs(r/"Backups"); os.rename(r/"BRODALF",r/"Backups/BRODALF")
def setup_again():
    app=S["app"]; press(app,"Set it up again"); sh("set-up-again")
    for i in range(3):
        if not app.dialogs(): break
        if not press(app,"Red","Set up","Yes","OK","Not now","Close","Cancel"): break
        idle(app); sh(f"su{i}")
    
    for i in range(4):
        if app.dialogs(): app.keys("{ESC}"); time.sleep(1)
    try: app.menu("Tools->Restore deleted files..."); time.sleep(3); sh("deleted-after")
    except Exception as e: print(e)
    app.p.kill(); app.p.wait()
    print([str(p) for p in Path(S["red"].root).glob("*/*")],[str(p) for p in Path(S["red"].root).glob("*/*/*")])
def lost():    # now with the PC lost and only that drive (its folder still in Backups)
    r=Path(S["red"].root)
    if (r/"BRODALF").exists(): shutil.rmtree(lp(r/"BRODALF"))
    wipe_pc(); app=S["app"]=App(None,wait=6)
    opened(app); app.menu("File->Recover the database from a backup drive..."); time.sleep(4); sh("lost-recover")
    if press(app,"Choose a folder","Look in a folder","Pick","Choose","Yes","OK"): sh("lost-pick")
    for d in app.dialogs():
        try: d.child_window(control_id=1152).set_edit_text(str(r/"Backups")); time.sleep(1); app.keys("{ENTER}"); time.sleep(3)
        except Exception as e: print("pick:",e)
    sh("lost-picked"); press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(6); sh("lost-recovered")
    for i in range(6):
        if not app.dialogs(): break
        if not press(app,"Back where it was","Restore it from my","Restore what","Restore","Continue","OK","Close","Cancel"): app.keys("{ESC}")
        idle(app); sh(f"lost-r{i}")
    print("back on the PC:",len(tree(PC)) if PC.exists() else 0,"files"); print(app.texts()[-4500:]); app.p.kill(); app.p.wait()
def edited():  # folder back in place; files edited right on the drive while there was no PC
    r=Path(S["red"].root); os.rename(r/"Backups/BRODALF",r/"BRODALF"); shutil.rmtree(lp(PC),ignore_errors=True); os.makedirs(PC,exist_ok=True)
    for q in r.glob("BRODALF/*/Docs/Letters/letter 2?.txt"):
        if q.name in("letter 21.txt","letter 22.txt"): open(q,"a").write("\r\nNEW WORK, written on the drive"); print("edited",q)
    app=S["app"]=App(None,wait=6); opened(app); app.menu("File->Recover the database from a backup drive..."); time.sleep(3); press(app,"Recover it"); time.sleep(2)
    app.keys("My backups (second){ENTER}"); time.sleep(6); sh("ed-recovered")
    for i in range(8):
        if not app.dialogs(): break
        if not press(app,"Back where it was","Restore it from my","Restore","Continue","OK","Close"): app.keys("{ESC}")
        idle(app); sh(f"ed-r{i}")
    diff(S["want"],tree(DOCS),"after restore"); 
    app.keys("^6"); time.sleep(1); sh("ed-restore-tab"); print(app.texts()[-6000:]); press(app,"Show what went wrong"); sh("ed-wrong")
for s in (a,movedonly,lost,edited): step(s)
