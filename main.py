from hp import *
files(); D={}
def start(): A[0]=App(None); see("start")
def newdb():
    press("New database"); see("newdb",False)
    press("Add"); see("newdb-add",False)
    typepath(DOCS,"Choose this folder"); see("newdb-after-docs",False)
    if not press("OK",False): press("Next",False)
    see("newdb-next",False)
def save():
    ds=A[0].dialogs()
    if ds:
        typepath(str(DOCS/"My backups.brodalf"),"Save"); see("after-save",False); idle(); see("scanned")
def drive():
    D["r"]=Drive("Red",mb=900); time.sleep(4); see("plugged-red",False)
    press("Set it up as a backup drive"); see("setup-name",False)
    press("OK",False); time.sleep(2); see("setup-next",False)
    press("Back up now"); idle(); see("after-backup"); truth(D["r"])
def tabs():
    for k in range(1,7): tab(k); see(f"tab{k}")
def menus(): print(A[0].menus())
def eject():
    press("Eject"); time.sleep(3); see("ejected",False); print("red there:",os.path.exists(D["r"].root))
def sheet():
    A[0].win.set_focus(); A[0].menu("File->Save a recovery sheet to print..."); see("sheet",False)
def close(): A[0].close(); print("alive",A[0].alive())
for f in (start,newdb,save,drive,tabs,menus,eject,sheet,close): step(f)
