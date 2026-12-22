from jlib import *
mkfiles(); DB=HOME/"Desktop"/"Home.brodalf"
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def menu(btn,name=None):
    A[0].win.set_focus(); click(btn); show_popup(); shot(btn.split()[0]+"-menu")
    if name: pick(name)
    else: A[0].keys("{ESC}{ESC}")
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
red=Drive("Red",mb=1300); blue=Drive("Blue",fs="exfat",mb=1300)
cli("drive",DB,red.root,"Red USB",quiet=True); cli("drive",DB,blue.root,"Blue USB",quiet=True); cli("backup",DB,"--plugged",quiet=True)
@step("format blue in Windows while BRODALF is open")
def _():
    start(DB); idle(); esc(); tab(3); shot("before")
    print(ps(f"Format-Volume -DriveLetter {blue.letters[0]} -FileSystem exFAT -NewFileSystemLabel Blue -Force -Confirm:$false")); print(os.listdir(blue.root))
    time.sleep(30); dump("30s-after-format"); A[0].win.minimize(); time.sleep(1); A[0].win.restore(); time.sleep(3); dump("after-restore")
@step("then a scan")
def _():
    esc(); A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle(); time.sleep(3); dump("after-scan")
@step("then refresh / back up menu")
def _():
    esc(); menu("Back up"); 
@step("then back up to blue")
def _():
    wr(DOC/"new one.txt","x"); A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle(); esc(); menu("Back up","Blue USB"); time.sleep(1); idle(); time.sleep(1); dump("backup-to-formatted"); print("LOG",log()); esc(); time.sleep(1); dump("after"); print(os.listdir(blue.root), len(shas(blue.root)))
@step("delete the BRODALF folder of red")
def _():
    shutil.rmtree(red.root+"BRODALF",ignore_errors=True); print(os.listdir(red.root)); A[0].keys("{F5}"); time.sleep(1); idle(); time.sleep(3); dump("red-folder-deleted"); esc()
    A[0].menu("View->&Refresh"); time.sleep(4); dump("refresh"); esc(); A[0].close()
