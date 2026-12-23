from h import *
W=Path("C:/w"); W.mkdir()
PC=W/"pc"; DB=W/"family.brodalf"
LA=Path(os.environ["LOCALAPPDATA"])/"BRODALF"
P1="first pass 1"
os.environ["BRODALF_PASSPHRASE"]=P1; os.environ["BRODALF_NEW_PASSPHRASE"]=P1
mkfiles(PC/"Docs"); mkfiles(PC/"Pics",40)
R=Drive("RED",mb=1500); G=Drive("GREY",mb=1500)
def logt(a):
    for x in a.win.descendants():
        if x.control_id()==102: print("LOG:",x.window_text()[-2500:].replace("\r\n","\n   "))
@step("setup")
def _():
    c("new",DB,PC/"Docs",PC/"Pics"); c("scan",DB,n=4)
    c("drive",DB,R.root,"Red",n=4);  c("drive",DB,G.root,"Grey","--encrypt","--hide-names",n=4)
    c("backup",DB,"--plugged",n=6); c("check",DB,R.root)
@step("Red encrypted by another PC; warning in the window")
def _():
    global VR
    G.unplug(); enc(R.root)
    a=App(DB,wait=5); idle(a)
    a.button("1 warning"); time.sleep(1); a.shot("w-open"); 
    try:
        w=[x for x in a.win.descendants() if x.class_name()=="BrodalfWarnings"][0]
        from pywinauto import Application
        for e in Application(backend="uia").connect(process=a.p.pid).window(handle=w.handle).descendants(): print("  W:",e.friendly_class_name(),repr(e.window_text()))
        r=w.rectangle(); print(r)
        for e in Application(backend="uia").connect(process=a.p.pid).window(handle=w.handle).descendants():
            if e.window_text().startswith("Set it up"): e.click_input(); break
    except Exception as x: print("warn",x)
    time.sleep(2); dd(a,"w-setup")
    for t in ("Set it up again","It is Red","Set up","Yes","OK","Continue"):
        if a.dialogs() and press(a,t): time.sleep(1); dd(a,"w-setup-"+t[:3]); 
    a.keys("{ESC}"); time.sleep(1); dd(a,"w-setup-end"); logt(a); a.close()
    c("need",DB); c("drive",DB,R.root,"Red","--same","Red","--yes")
    c("drive",DB,R.root,"Red","--wiped","Red","--yes"); c("backup",DB,R.root,n=8); 
    G.plug()
@step("PC partly encrypted, window open")
def _():
    global T; T={r:sums(PC/r) for r in("Docs","Pics")}
    enc(PC/"Docs"/"folder 0"); enc(PC/"Docs"/"folder 1")
    a=App(DB,wait=6); idle(a); dd(a,"pc-enc-1"); 
    a.keys("{ESC}"); time.sleep(.5); dd(a); tx(a,2500); logt(a)
    a.win.set_focus(); a.keys("^6"); time.sleep(1.5); a.shot("pc-enc-restoretab"); tx(a,6000)
    a.keys("^2"); time.sleep(1.5); a.shot("pc-enc-next")
    a.close()
    c("restore",DB,W/"plain"); cmp(T["Docs"],sums(W/"plain"/"Docs"),"plain restore Docs")
    c("restore",DB,W/"chg","--changed"); print(len(sums(W/"chg")))
@step("all of Docs + db encrypted")
def _():
    enc(PC/"Docs"/"folder 2"); shutil.copy(DB,W/"keep.brodalf")
    a=App(DB,wait=6); idle(a); dd(a,"all-enc-1"); a.keys("{ESC}"); time.sleep(.5); dd(a); logt(a); a.close()
    d=DB.read_bytes(); DB.write_bytes(os.urandom(len(d))); 
    a=App(DB,wait=5); dd(a,"db-enc"); a.keys("{ESC}"); time.sleep(1); dd(a); a.close()
    DB.write_bytes(d[:len(d)//2]); a=App(DB,wait=5); dd(a,"db-trunc"); a.close()
@step("PC gone, only Grey, window recover")
def _():
    R.unplug(); shutil.rmtree(PC); DB.unlink(); (W/"keep.brodalf").unlink(); shutil.rmtree(LA,ignore_errors=True)
    a=App(None,wait=4); dd(a); a.keys("{ESC}"); time.sleep(1)
    a.menu("File->Recover the database from a backup drive..."); time.sleep(1.5); dd(a); press(a,"Recover it"); time.sleep(1.5)
    a.keys(str(W/"recovered.brodalf")+"{ENTER}"); time.sleep(3); dd(a,"rec-1")
    for w in a.dialogs():
        for e in w.descendants():
            if e.class_name()=="Edit" and e.is_visible(): e.set_focus(); a.keys("wrong pass{ENTER}"); time.sleep(3); dd(a,"rec-wrong"); e.set_edit_text(""); e.set_focus(); a.keys(P1+"{ENTER}"); break
    time.sleep(4); dd(a,"rec-2"); idle(a); 
    for i in range(4):
        if not a.dialogs(): break
        a.keys("{ESC}"); time.sleep(1.5); dd(a,f"rec-3-{i}")
    tx(a,2500); logt(a); a.shot("rec-main")
    a.win.set_focus(); a.keys("^6"); time.sleep(1); a.shot("rec-restore"); a.close()
    rdb=W/"recovered.brodalf"
    c("restore",rdb,W/"back1")
    for r in T: cmp(T[r],sums(W/"back1"/r),r)
@step("db on a stick pulled; window open")
def _():
    S=Drive("STICK",fs="fat32",mb=300); sd=S.root+"s.brodalf"; P=W/"pc2"; mkfiles(P,300,3)
    c("new",sd,P,n=4); c("scan",sd,n=4); c("drive",sd,G.root,"G2",n=4)
    a=App(sd,wait=5); idle(a); S.unplug(); time.sleep(2); a.shot("stick-1"); dd(a)
    a.button("Scan now"); idle(a); time.sleep(2); dd(a,"stick-2"); a.keys("{ESC}"); time.sleep(1); dd(a)
    try: a.win.set_focus(); a.keys("^3"); time.sleep(1); a.button("Back up to it"); time.sleep(1); idle(a); time.sleep(3); dd(a,"stick-3")
    except Exception as x: print(x)
    a.keys("{ESC}"); time.sleep(1); logt(a)
    a.win.post_message(0x10); time.sleep(3); dd(a,"stick-close"); 
    S.plug(); time.sleep(2); press(a,"Try again"); time.sleep(3); dd(a,"stick-replug"); print("alive",a.alive()); 
    if a.alive(): a.p.kill()
    c("status",sd); c("backup",sd,G.root); c("check",sd,G.root)
    S.unplug(); c("status",sd); c("backup",sd,G.root); S.plug()
    # full stick
    f=open(S.root+"fill","wb")
    try:
        while True: f.write(b"\0"*65536)
    except OSError: pass
    try: f.close()
    except OSError: pass
    f=open(S.root+"fill2","wb",buffering=0)
    try:
        while True: f.write(b"\0"*512)
    except OSError as x: print("full:",x)
    f.close()
    (P/"folder 0"/"file 0.txt").write_text("changed")
    c("status",sd,n=8); c("backup",sd,G.root,"--scan"); c("scan",sd); c("restore",sd,W/"fullback",n=10); print(os.listdir(S.root))
    a=App(sd,wait=5); idle(a); dd(a,"stick-full"); logt(a); a.close(); dd(a,"stick-full-close"); 
print("done",time.time()-T0)
