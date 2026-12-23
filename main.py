from hp import *
files(8); D={}
def a_start(): A[0]=App(None); newdb([DOCS,PICS])
def b_red_pull():
    D["r"]=Drive("Red",mb=1500); time.sleep(4)
    t=time.time(); pulled=False
    for i in range(14):
        ds=A[0].dialogs()
        if ds:
            see("setup-red",False)
            for p in ("Set it up as a backup drive","Set up drive","Back up now","OK"):
                if any(c.class_name()=="Button" and c.window_text().replace("&","").startswith(p) for w in ds for c in w.descendants()):
                    press(p,False); 
                    if p=="Back up now": pulled=True
                    break
        if pulled: break
        time.sleep(.7)
    # pull once a video copy has begun
    for i in range(200):
        v=list(Path(D["r"].root).glob("BRODALF/*/Pictures/Video/*"))+list(Path(D["r"].root).glob("BRODALF/*/Pictures*/Video/*"))
        if len(v)>=2: break
        time.sleep(.05)
    see("mid-backup",False); D["r"].unplug(); print("PULLED"); time.sleep(3); see("pulled")
    tab(3); see("pulled-local-backups")
def c_replug():
    flow(["OK","Close"],20); D["r"].plug(); time.sleep(5); see("replugged"); truth(D["r"])
    flow(["Continue","Back up now","Not now"],20,"replug-ask")
    tab(1)
    press("Back up to Red") or press("Continue") or every()
    see("resume",False); flow(["Back up anyway","OK"],100,"resume"); see("red-done"); truth(D["r"])
def d_eject():
    press("Eject"); time.sleep(3); see("eject",False); flow(["OK"],10)
    if os.path.exists(D["r"].root): D["r"].unplug()
    time.sleep(4); tab(1); see("no-drive")
def e_blue():
    D["b"]=Drive("Blue",mb=1500,fs="exfat"); time.sleep(4); flow(SETUP,120,"blue"); see("blue-done"); truth(D["b"])
def f_change():
    (DOCS/"letter to Anna.docx").write_bytes(b"new letter"*900); mk(DOCS/"brand new.txt",5000,777)
    (DOCS/"Taxes/tax 03.pdf").unlink(); (DOCS/"Work/2026/note 001.docx").rename(DOCS/"Work/2026/renamed note.docx")
    press("Scan now"); flow(["OK","Close"],60,"scan"); see("changed"); truth(D["b"]); tab(2); see("next-backup")
    press("Files at risk"); see("at-risk",False); flow(["Close"],10)
def g_backup2():
    tab(1); press("Back up to Blue") or every(); see("bk2",False); flow(["Back up","OK"],60,"bk2"); see("blue-2"); truth(D["b"])
    D["r"].plug(); time.sleep(5); see("both-in"); truth(D["r"],D["b"]); flow(["Back up now","OK"],20,"red-in"); 
    press("Back up to Red") or every(); flow(["Back up","OK"],60); see("both-done"); truth(D["r"],D["b"])
def h_check():
    v=[p for p in (Path(D["b"].root)/"BRODALF").rglob("tax 05.pdf")][0]; b=bytearray(v.read_bytes()); b[100]^=255; st=v.stat(); v.write_bytes(b); os.utime(v,ns=(st.st_atime_ns,st.st_mtime_ns)); print("damaged",v)
    tab(3); see("before-check")
    for k in (1,2):
        A[0].win.set_focus(); press("Check drive"); see("check-menu",False); A[0].keys("{DOWN %d}{ENTER}"%k); time.sleep(1); flow(["Check every copy","OK"],60,"check%d"%k); see("checked%d"%k)
    tab(1); every(); flow(["Back up","OK"],60,"repair"); see("repaired"); truth(D["r"],D["b"])
def restore(name,start):
    start(); see(name,False)
    for q in range(4):
        w=[c.window_text() for w in A[0].dialogs() for c in w.descendants(class_name="Button")]
        if any(t.startswith("Choose this") for t in w): folder("C:\\"+name); break
        press("Restore it too",False) or press("Restore",False) or press("OK",False); time.sleep(1)
    see(name+"-plan",False); flow(["Restore","Start","Yes","OK"],80,name); see(name+"-done"); cmp("C:\\"+name); print([p.name for p in Path("C:\\"+name).iterdir()])
def i_restore_all():
    tab(6); restore("restored",lambda: press("Restore everything"))
def i2_eject():
    tab(1); see("pre-eject"); D["b"].unplug(); time.sleep(4); see("blue-out")
def j_restore_sel():
    tab(1); A[0].win.set_focus(); restore("restoredone",lambda: A[0].menu("Tools->Restore what is selected..."))
def k_reopen():
    A[0].close(); print("alive",A[0].alive()); 
    db=next(Path(os.environ["LOCALAPPDATA"]).glob("BRODALF/*.brodalf"),None); print(db,[p.name for p in db.parent.iterdir()] if db else "")
    cli("status",db); A[0]=App(None,5); see("reopen",False); flow(["Open","OK"],40,"reopen"); see("reopened"); tab(3); see("reopened-drives")
    A[0].close(); A[0]=App(db,6); see("open-by-file")
for f in (a_start,b_red_pull,c_replug,d_eject,e_blue,f_change,g_backup2,h_check,i_restore_all,i2_eject,j_restore_sel,k_reopen): step(f)
