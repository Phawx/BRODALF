from setup import *
# waves: 15 then 45 of 240 files rewritten, each backed up; then the rest: alarm. Windows installed again, as the app says; recover from the drive.
S={}; n=[0]
def sh(m): n[0]+=1; show(S["app"],f"{n[0]:02}-{m}")
def enc(b): return hashlib.sha256(b).digest()*(len(b)//32+1)
def a():
    S["d"]=Drive("Blue",mb=1300); G={f"doc {i}.docx":f"document {i} ".encode()*50 for i in range(240)}
    for p,b in G.items(): w(DOCS/p,b,20)
    cli("new",DB,DOCS,quiet=True); cli("drive",DB,S["d"].root,"Blue",quiet=True); cli("backup",DB,"--plugged","--scan"); S["want"]=tree(DOCS)
    ks=list(G)
    for lo,hi in ((0,15),(15,60),(60,240)):
        for p in ks[lo:hi]: w(DOCS/p,enc(G[p]))
        cli("backup",DB,S["d"].root,"--scan")
    S["d"].unplug(); wipe_pc(); S["d"].plug()
def b():
    app=S["app"]=App(None,wait=6); app.menu("File->Recover the database from a backup drive..."); time.sleep(3)
    press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(5); sh("recovered")
    press(app,"Restore it from my backup drives"); press(app,"Back where it was"); idle(app); time.sleep(4); sh("restored")
    diff(S["want"],tree(DOCS),"after the restore"); print(app.texts()[-2500:])
    for i in range(3):
        if app.dialogs(): app.keys("{ESC}"); time.sleep(1)
    app.keys("^6"); time.sleep(1.5); sh("restore-tab")
for s in (a,b): step(s)
