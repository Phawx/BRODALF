from jlib import *
mkfiles()
@step("first start")
def _():
    start(); dump("first-start"); print(A[0].menus())
@step("new db")
def _():
    click("New database"); dump("newdb",main=False)
    print(A[0].texts(dlgs()[0]))
    click("Add a folder"); dump("addfolder",main=False)
    folder_dialog(DOC); dump("after-add",main=False)
    click("Add a folder"); folder_dialog(PIC); dump("after-add2",main=False)
    click("Next"); dump("savedlg",main=False)
@step("save")
def _():
    folder_dialog(DOC/"My backups.brodalf"); dump("after-save"); idle(); dump("after-scan")
@step("tabs before a drive")
def _():
    for i in range(1,7): tab(i); dump(f"nodrive-tab{i}",main=i>1)
@step("back up without a drive")
def _():
    tab(1); click("Back up"); dump("backup-nodrive",main=False); A[0].keys("{ESC}")
G={}
@step("plug red")
def _():
    G['red']=Drive("Red",mb=1200); time.sleep(4); dump("red-plugged")
    click("Drives"); time.sleep(1); dump("drives-menu",main=False); A[0].keys("{ESC}"); A[0].keys("{ESC}")
    click("Back up"); time.sleep(1); dump("backup-menu-red",main=False); 
@step("set up red")
def _():
    it=[t for t,_,_ in popup_items()]; 
    for t in it:
        if "Red" in t or "Set up" in t or "set up" in t: say("pick",t); pick(t.replace("&","")); break
    else: A[0].keys("{ESC}{ESC}"); tab(3); click("Set up")
    dump("setup1")
    if popups():
        for t,_,_ in popup_items():
            if G['red'].root[:2] in t: pick(t.replace("&","")); break
        dump("setup2",main=False)
@step("setup dialog")
def _():
    d=dlgs(); 
    if d: click("Set up drive"); 
    time.sleep(3); dump("setup3")
@step("rest")
def _():
    if dlgs(): A[0].keys("{ESC}"); 
    idle(); dump("end")
    for i in range(1,7): tab(i); dump(f"setup-tab{i}",main=i>1)
    A[0].close()
