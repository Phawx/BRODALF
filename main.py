from setup import *
S={}; n=[0]
def sh(m): n[0]+=1; show(S["app"],f"{n[0]:02}-{m}")
def esc(k=4):
    for i in range(k):
        if S["app"].dialogs(): S["app"].keys("{ESC}"); time.sleep(1)
def enc(b): return hashlib.sha256(b).digest()*(len(b)//32+1)
def red_blue():
    S["d"].unplug(); S["app"].close(); time.sleep(2); wipe_pc()
    S["red"]=Drive("Red",mb=1300); S["blue"]=Drive("Blue",mb=1300); G={f"doc {i}.docx":f"document {i} ".encode()*50 for i in range(120)}
    for p,b in G.items(): w(DOCS/p,b,20)
    cli("new",DB,DOCS,quiet=True); cli("drive",DB,S["red"].root,"Red",quiet=True); cli("drive",DB,S["blue"].root,"Blue",quiet=True)
    cli("backup",DB,"--plugged","--scan"); S["red"].unplug()
    for i in range(4): w(DOCS/f"doc {i}.docx",f"document {i} written on ".encode()*50,2)
    cli("backup",DB,S["blue"].root,"--scan",quiet=True); S["want"]=tree(DOCS)
    for p,b in G.items(): w(DOCS/p,enc(b))
    cli("backup",DB,S["blue"].root,"--scan"); cli("backup",DB,S["blue"].root,"--accept-changes")
    S["blue"].unplug(); wipe_pc(); S["red"].plug()
def recover_red():
    app=S["app"]=App(None,wait=6); esc(); app.menu("File->Recover the database from a backup drive..."); time.sleep(3)
    press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(5)
    press(app,"Restore it from my backup drives"); press(app,"Back where it was"); idle(app); time.sleep(3); sh("restored-from-red"); esc(3)
    S["old"]=tree(DOCS); diff(S["want"],S["old"],"after restore from Red (4 are older)")
def blue():
    app=S["app"]; S["blue"].plug(); time.sleep(8)
    press(app,"Bring in what this drive knows"); idle(app); time.sleep(3); sh("brought-in"); diff(S["old"],tree(DOCS),"nothing taken away")
    press(app,"Not now"); time.sleep(2); sh("not-now")
    press(app,"Look at them"); time.sleep(2)
    press(app,"Take the files as they were before"); time.sleep(1); sh("asked-clean"); 
    if app.dialogs(): press(app,"It is clean","This PC is clean","Yes"); 
    idle(app); time.sleep(4); sh("as-before"); diff(S["want"],tree(DOCS),"as they were before the change")
    esc(); app.keys("^6"); time.sleep(1.5); sh("restore-tab"); app.close(); time.sleep(2)
def waves():
    wipe_pc() if PC.exists() else os.makedirs(PC); S["d"]=Drive("Green",mb=1300); G={f"doc {i}.docx":f"document {i} ".encode()*50 for i in range(240)}
    for p,b in G.items(): w(DOCS/p,b,20)
    cli("new",DB,DOCS,quiet=True); cli("drive",DB,S["d"].root,"Green",quiet=True); cli("backup",DB,"--plugged","--scan"); S["want"]=tree(DOCS)
    ks=list(G)
    for lo,hi in ((0,15),(15,60),(60,240)):
        for p in ks[lo:hi]: w(DOCS/p,enc(G[p]))
        cli("backup",DB,S["d"].root,"--scan")
    S["d"].unplug(); wipe_pc(); S["d"].plug()
def rec():
    app=S["app"]=App(None,wait=6); sh("begin"); esc(); time.sleep(1); app.menu("File->Recover the database from a backup drive..."); time.sleep(3)
    press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(5); sh("waves-recovered")
def as_last():
    rec(); app=S["app"]; press(app,"Restore it from my backup drives"); time.sleep(1); sh("waves-asked")
    press(app,"Restore it as it was backed up last"); press(app,"Back where it was"); idle(app); time.sleep(4); sh("waves-as-backed-up-last"); esc(); sh("waves-window")
    diff(S["want"],tree(DOCS),"as backed up last"); press(app,"I made that change"); time.sleep(2); sh("waves-mine"); app.close(); time.sleep(2); wipe_pc()
def as_before():
    rec(); app=S["app"]; press(app,"Restore it from my backup drives"); time.sleep(1)
    press(app,"Restore it as it was before"); time.sleep(1); press(app,"Back where it was"); idle(app); time.sleep(4); sh("waves-as-before"); esc(); sh("waves-before-window")
    diff(S["want"],tree(DOCS),"as before"); diff(S["want"],tree(DOCS),"as before, in the end")
for s in (waves,as_last,as_before,red_blue,recover_red,blue): step(s)
