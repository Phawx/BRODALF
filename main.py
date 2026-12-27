from setup import *
S={}; n=[0]
def sh(m): n[0]+=1; show(S["app"],f"{n[0]:02}-{m}")
def good(): return {f"doc {i}.docx":f"document {i} ".encode()*50 for i in range(120)}
def enc(b): return hashlib.sha256(b).digest()*(len(b)//32+1)
def a():
    S["red"]=Drive("Red",mb=1300); S["blue"]=Drive("Blue",mb=1300)
    for p,b in good().items(): w(DOCS/p,b,20)
    cli("new",DB,DOCS,quiet=True); cli("drive",DB,S["red"].root,"Red",quiet=True); cli("drive",DB,S["blue"].root,"Blue",quiet=True)
    cli("backup",DB,"--plugged","--scan"); S["red"].unplug(); S["want"]=tree(DOCS)
    for p,b in good().items(): w(DOCS/p,enc(b))              # ransomware encrypts in place
    cli("backup",DB,S["blue"].root,"--scan"); cli("backup",DB,S["blue"].root,"--accept-changes")   # "I changed these files myself"
    S["blue"].unplug(); wipe_pc(); S["red"].plug()            # Windows installed again; the older drive is at hand
def recover():
    app=S["app"]=App(None,wait=6); app.menu("File->Recover the database from a backup drive..."); time.sleep(3)
    press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(5)
    press(app,"Restore it from my backup drives"); press(app,"Back where it was"); idle(app); time.sleep(3); sh("restored-from-red")
    for i in range(3):
        if app.dialogs(): app.keys("{ESC}"); time.sleep(1)
    diff(S["want"],tree(DOCS),"after restore from Red")
def blue():
    app=S["app"]; S["blue"].plug(); time.sleep(8); sh("blue-plugged-in")
    press(app,"Bring in what this drive knows"); idle(app); time.sleep(3); sh("brought-in")
    press(app,"Bring them up to date"); idle(app); time.sleep(4); sh("brought-up-to-date")
    diff(S["want"],tree(DOCS),"after 'Bring them up to date'"); print(app.texts()[-3500:])
def after():
    app=S["app"]
    for i in range(3):
        if app.dialogs(): app.keys("{ESC}"); time.sleep(1)
    app.keys("^6"); time.sleep(1); sh("restore-tab"); print([c.window_text() for c in app.win.descendants() if c.is_visible()][:80])
    press(app,"Restore everything"); sh("restore-everything")
def control():   # the same, recovered from Blue first
    app=S["app"]
    for i in range(4):
        if app.dialogs(): app.keys("{ESC}"); time.sleep(1)
    app.close(); cli("recover",S["blue"].root,"C:/Users/Public/b.brodalf",quiet=True); cli("restore","C:/Users/Public/b.brodalf","C:/Users/Public/o1")
    cli("recover",S["red"].root,"C:/Users/Public/r.brodalf",quiet=True); cli("take-in","C:/Users/Public/r.brodalf",S["blue"].root); cli("restore","C:/Users/Public/r.brodalf","C:/Users/Public/o2"); diff(S["want"],tree("C:/Users/Public/o2"),"o2")
for s in (a,recover,blue,after,control): step(s)
