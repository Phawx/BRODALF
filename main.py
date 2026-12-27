from story import *
PWD="correct horse"
def drive_dialogs(a,name,path=None,steps=9,wait=4):
    """answers whatever comes: a passphrase box gets the passphrase, a file dialog the path, else the default button"""
    seen=0
    for i in range(steps):
        ds=a.dialogs(); a.shot(f"{name}-{i}")
        if not ds: seen+=1
        if seen>1: break
        for d in ds: print(f"--- {name} {i}:",a.texts(d)[:2500])
        if ds:
            d=ds[0]; ed=[c for c in d.descendants() if c.class_name()=="Edit" and c.is_visible()]
            t=" ".join(c.window_text() for c in d.descendants())
            if "File &name" in t or "File name" in t or any(c.class_name()=="DUIViewWndClassName" for c in d.descendants()): d.set_focus(); time.sleep(.3); a.keys((path or "")+"{ENTER}")
            elif ed and "assphrase" in t: ed[0].set_focus(); time.sleep(.2); a.keys(PWD.replace(" ","{SPACE}")+"{ENTER}")
            else:
                try:
                    u=a.uia(d); names=[x.window_text() for x in u.descendants(control_type="Button")]+[x.window_text() for x in u.descendants(control_type="Text")]; print("   uia:",names)
                except Exception as e: print("uia",e)
                d.set_focus(); a.keys("{ENTER}")
        time.sleep(wait)
def image():
    os.environ.update({"BRODALF_NEW_PASSPHRASE":PWD,"BRODALF_PASSPHRASE":PWD}); top=W/"img"; pc=top/"pc"; (pc/"docs").mkdir(parents=True); db=top/"my.brodalf"
    for i in range(1,8): (pc/f"docs/o{i}.txt").write_text(f"file {i} first")
    r=Drive("Red",fs="ntfs",mb=1500); cli("new",db,pc/"docs",quiet=True); cli("scan",db,quiet=True); cli("target",db,1,quiet=True); cli("passphrase",db,quiet=True)
    cli("drive",db,r.root,"Red","--encrypt","--hide-names",quiet=True); cli("backup",db,r.root)
    shutil.copytree(pc,top/"image/pc"); shutil.copy2(db,top/"image/my.brodalf")
    for w in range(2,6): time.sleep(2.6); (pc/"docs/o1.txt").write_text(f"file 1 week {w}"); cli("backup",db,r.root,"--scan",quiet=True)
    shutil.move(str(pc),str(top/"pc-before-image")); shutil.move(str(db),str(top/"before-image.brodalf")); shutil.copytree(top/"image/pc",pc); shutil.copy2(top/"image/my.brodalf",db)
    time.sleep(2.6); (pc/"docs/n.txt").write_text("new after the image"); cli("backup",db,r.root,"--scan"); cli("need",db)
    shutil.move(str(pc),str(top/"lost-pc")); shutil.move(str(db),str(top/"lost.brodalf")); n=top/"new.brodalf"
    cli("recover",r.root,n); cli("restore",n,top/"r"); print("o1.txt on the lost PC:",(top/"lost-pc/docs/o1.txt").read_text(),"| restored:",(top/"r/o1.txt").read_text())
    a=App(None,wait=5)
    try: 
        for d in a.dialogs():
            u=a.uia(d)
            for x in u.descendants(control_type="Button"):
                if x.window_text().startswith("Recover"): print("pressing",x.window_text()); x.click_input(); break
    except Exception: traceback.print_exc(file=sys.stdout)
    time.sleep(4); drive_dialogs(a,"rec",path=str(top/"win.brodalf")); print(a.texts()[:200]); 
    print("\n".join(l[:1500] for l in a.texts().split("\n") if any(x in l for x in("id=125","id=123","id=102","id=160"))))
    a.p.kill(); cli("versions",top/"win.brodalf","docs","o1.txt"); r.delete()
    os.environ.pop("BRODALF_PASSPHRASE"); os.environ.pop("BRODALF_NEW_PASSPHRASE")
step("image",image)
def restorecut():
    rnd=random.Random(77); top=W/"rc"; pc=top/"pc"; make(pc,300,40,30,rnd); db=top/"w.brodalf"; r=Drive("Red",fs="exfat",mb=9000)
    cli("new",db,pc/"docs",pc/"pics",quiet=True); cli("scan",db,quiet=True); cli("drive",db,r.root,"Red",quiet=True); cli("backup",db,r.root,quiet=True); want=tree(pc)
    out=top/"out"; C="C:\\"
    p=bg("restore",db,out); when(p,C,300); r.unplug(); done(p); r.plug()
    p=bg("restore",db,out); when(p,C,200); kill(p); done(p)
    got=tree(out); print("torn under a real name:",[k for k in got if k in want and got[k]!=want[k]][:5]); cli("restore",db,out); got=tree(out); compare("restore cut twice",want,got)
    # the PC's own folder is emptied, and the restore into it is cut; then a scan and a backup come first
    shutil.rmtree(pc/"pics"); (pc/"pics").mkdir(); os.remove(pc/"docs/f0/n1.txt")
    p=bg("restore",db,pc/"pics","--root","pics"); when(p,C,300); kill(p); done(p)
    cli("backup",db,r.root,"--scan"); cli("need",db); cli("deleted",db); cli("restore",db,pc/"pics","--root","pics"); cli("scan",db); compare("own folder",want,tree(pc)); cli("need",db)
    # window: check cut by unplugging
    a=App(db,wait=6); a.button("Check drive"); time.sleep(1.5); a.shot("chk0"); a.keys("{DOWN}{ENTER}"); time.sleep(.8); a.shot("chk1"); 
    for d in a.dialogs(): print(a.texts(d)[:1500])
    r.unplug(); time.sleep(4); a.shot("chk2"); r.plug(); time.sleep(5); a.keys("{ESC}"); time.sleep(2); a.shot("chk3"); print("\n".join(l[:1500] for l in a.texts().split("\n") if any(x in l for x in("id=125","id=102","id=160")))); a.p.kill()
    cli("status",db); cli("check",db,r.root); r.delete()
step("restorecut",restorecut)
