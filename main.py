from jlib import *
mkfiles(); G={}; DB=HOME/"Documents"/"My backups.brodalf"; VID=HOME/"Videos"
for i in range(50): wr(VID/f"clip {i:02d}.mp4", random.randbytes(1<<20)*40)
R=(DOC,PIC,VID)
def cmp(d,n):
    m=[x for x in missing(d.root,R) if "My Videos" not in x and "My Pictures" not in x and "My backups" not in x]; say(f"BYTES on {n}: {len(m)} source files not there", m[:6])
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def menu(btn,name=None):
    A[0].win.set_focus(); click(btn); show_popup(); shot(btn.split()[0]+"-menu")
    if name: pick(name)
    else: A[0].keys("{ESC}{ESC}")
def warn():
    for c in A[0].win.descendants():
        if c.class_name()=="BrodalfWarnings": print("  WARN",repr(c.window_text())); r=c.rectangle(); from pywinauto import mouse; mouse.click(coords=(r.left+50,r.top+12)); time.sleep(1); shot("warnings-open")
cli("new",DB,DOC,PIC,VID,quiet=True); cli("scan",DB,quiet=True)
red=Drive("Red",mb=5000); blue=Drive("Blue",fs="exfat",mb=5000); small=Drive("Small",mb=1500)
for d,n in((red,"Red USB"),(blue,"Blue USB"),(small,"Small stick")): cli("drive",DB,d.root,n,quiet=True)
@step("every drive; pull blue mid way of its own backup")
def _():
    start(DB); idle(); esc(); warn(); menu("Back up","Every plugged-in"); time.sleep(3); shot("every-running"); blue.unplug(); time.sleep(4); dump("every-blue-pulled"); 
@step("goes on?")
def _():
    idle(110); time.sleep(1); dump("every-end"); print("LOG",log()); esc(); idle(100); tab(3); dump("every-end2"); cmp(red,"Red"); cmp(small,"Small")
    warn(); menu("Back up")
@step("blue back, Back up again button")
def _():
    blue.plug(); time.sleep(6); dump("blue-back"); esc()
    try: click("Back up again")
    except Exception: menu("Back up","Blue USB")
    time.sleep(1.5); shot("again-running"); idle(110); dump("again-done"); cmp(blue,"Blue"); esc(); warn(); 
    for i in (1,2): tab(i); shot(f"again-tab{i}")
@step("pull during check")
def _():
    menu("Check drive","Blue USB"); time.sleep(1); dump("check-q",main=False)
    if popups(): show_popup(); A[0].keys("{DOWN}{ENTER}")
    elif dlgs():
        for t in ("Check every copy","Check"):
            try: click(t); break
            except Exception: pass
    time.sleep(2); shot("checking"); blue.unplug(); time.sleep(4); dump("check-pulled"); print("LOG",log()); esc(); idle(); tab(3); dump("check-pulled-local"); blue.plug(); time.sleep(5); dump("blue-back2"); esc()
@step("check fully")
def _():
    menu("Check drive","Blue USB"); time.sleep(1)
    if popups(): A[0].keys("{DOWN}{ENTER}")
    elif dlgs():
        for t in ("Check every copy","Check"):
            try: click(t); break
            except Exception: pass
    time.sleep(1); idle(110); dump("checked"); esc()
@step("stop button mid backup, then kill mid backup")
def _():
    for i in range(6): wr(VID/f"new {i}.mp4", random.randbytes(1<<20)*150)
    A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle(100); esc(); menu("Back up","Red USB"); time.sleep(1.5); click("Stop"); time.sleep(2); dump("stopped"); idle(); esc(); 
    menu("Back up","Red USB"); time.sleep(2); shot("before-kill"); A[0].p.kill(); time.sleep(1); start(DB); time.sleep(2); idle(100); dump("after-kill"); print("LOG",log()); esc(); warn()
    menu("Back up","Red USB"); time.sleep(1); idle(100); dump("after-kill-done"); cmp(red,"Red"); print("tmp:",[str(p) for p in Path(red.root).rglob("*.brodalf-tmp")]); esc()
@step("fill the drive from outside during a backup")
def _():
    free=shutil.disk_usage(blue.root).free; say("blue free",free>>20)
    wr(blue.root+"other/holiday.bin",b"\1"*(1<<20)*max(0,((free>>20)-900))); time.sleep(2)
    menu("Back up"); menu("Back up","Blue USB"); time.sleep(1); idle(100); dump("blue-nearly-full"); esc(); warn(); print("LOG",log()); cmp(blue,"Blue"); tab(2); shot("nearlyfull-tab2")
@step("restore holiday deleted folder")
def _():
    shutil.rmtree(PIC/"Holiday"); A[0].keys("{F5}"); time.sleep(1); idle(); dump("holiday-gone"); esc(); warn()
    red.unplug(); blue.unplug(); small.unplug(); time.sleep(3); shot("all-out")
    A[0].menu("View->Deleted f&iles..."); time.sleep(1); dump("deleted",main=False)
    d=dlgs()[0]; l=[c for c in d.descendants() if c.class_name()=="SysListView32"][0]; l.get_item(0).select(); time.sleep(.3); click("Restore selected"); time.sleep(1.5); dump("deleted-restore",main=False); esc(); esc()
@step("quit")
def _():
    A[0].close(); print("alive",A[0].alive()); cli("status",DB); cli("need",DB)
