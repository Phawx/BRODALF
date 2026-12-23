from h import *
W=Path("C:/w"); W.mkdir()
PC=W/"pc"; DB=W/"family.brodalf"
LA=Path(os.environ["LOCALAPPDATA"])/"BRODALF"
os.environ["BRODALF_PASSPHRASE"]="first pass 1"; os.environ["BRODALF_NEW_PASSPHRASE"]="first pass 1"
mkfiles(PC/"Docs"); mkfiles(PC/"Pics",40)
R=Drive("RED",mb=1500); B=Drive("BLUE",fs="exfat",mb=1500); G=Drive("GREY",mb=1500)
@step("setup")
def _():
    c("new",DB,PC/"Docs",PC/"Pics"); c("scan",DB)
    c("drive",DB,R.root,"Red"); c("drive",DB,B.root,"Blue","--encrypt"); c("drive",DB,G.root,"Grey","--encrypt","--hide-names")
    c("backup",DB,"--plugged"); c("check",DB,R.root); c("check",DB,B.root); c("check",DB,G.root)
    c("target",DB,"3")
G.unplug()
@step("Red encrypted by another PC; PC files fine")
def _():
    enc(R.root)
    c("need",DB); c("sets",DB)
    a=App(DB,wait=5); idle(a); dd(a,"red-enc-1"); tx(a)
    for k in ("^2","^3"): a.win.set_focus(); a.keys(k); time.sleep(1); a.shot("red-enc-tab"+k[1])
    tx(a,9000)
    for t in ("Set it up again","Set up again"):
        try: a.button(t); time.sleep(2); dd(a,"red-enc-setup"); break
        except Exception as x: print(x)
    if a.dialogs():
        for t in ("OK","Set it up","Yes","Continue"):
            if press(a,t): break
        time.sleep(2); dd(a,"red-enc-setup2"); a.keys("{ESC}")
    a.close(); c("need",DB); c("sets",DB)
@step("Blue: copies encrypted in place, same names, ID file kept")
def _():
    n=0
    for d,ds,fs in os.walk(B.root+"BRODALF"):
        for f in fs:
            if f=="BRODALF.media": continue
            q=os.path.join(d,f); s=os.path.getsize(q); open(q,"wb").write(os.urandom(min(s,1<<20)+64)); n+=1
    print("overwrote",n)
    B.unplug(); B.plug()
    c("need",DB); c("backup",DB,"--plugged","--scan"); c("sets",DB)
    a=App(DB,wait=5); idle(a); dd(a,"blue-enc-1"); tx(a); a.close()
    c("check",DB,B.root); c("need",DB)
@step("PC and database gone: only Grey (hidden names) left, window recover")
def _():
    global T; T={r:sums(PC/r) for r in("Docs","Pics")}
    R.unplug(); B.unplug(); G.plug()
    shutil.rmtree(PC); DB.unlink(); shutil.rmtree(LA,ignore_errors=True)
    a=App(None,wait=4); dd(a,"rec-0")
    a.keys("{ESC}"); time.sleep(1); dd(a)
    print(a.menus()[:900])
    try: a.menu("File->Recover the database from a backup drive...")
    except Exception as x: print(x)
    time.sleep(2); dd(a,"rec-1")
    for i in range(8):
        ds=a.dialogs()
        if not ds: break
        txt=" ".join(w.window_text() for w in ds)
        ed=[e for w in ds for e in w.descendants() if e.class_name()=="Edit" and e.is_visible()]
        if ed and ("assphrase" in txt or any("assphrase" in x.window_text() for w in ds for x in w.descendants())):
            ed[0].set_edit_text("first pass 1"); time.sleep(.3)
            if not press(a,"OK") and not press(a,"Unlock"): a.keys("{ENTER}")
        elif ed and "Save" in txt or "ecover" in txt and ed:
            ed[-1].set_edit_text(str(W/"recovered.brodalf")); time.sleep(.3)
            if not press(a,"Save"): a.keys("{ENTER}")
        else:
            for t in ("Recover","Use","Look","Continue","OK","Yes"):
                if press(a,t): break
            else: a.keys("{ENTER}")
        time.sleep(3); dd(a,f"rec-2-{i}")
        if (W/"recovered.brodalf").exists() and not a.dialogs(): break
    idle(a); time.sleep(2); dd(a,"rec-3"); tx(a); 
    a.win.set_focus(); a.keys("^6"); time.sleep(1); a.shot("rec-restore-tab"); tx(a,7000)
    a.close()
    rdb=W/"recovered.brodalf"
    if rdb.exists():
        c("restore",rdb,W/"back1")
        for r in T: cmp(T[r],sums(W/"back1"/r),r)
print("done",time.time()-T0)
