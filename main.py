from jlib import *
mkfiles(); G={}; DB=HOME/"Documents"/"My backups.brodalf"; VID=HOME/"Videos"
for i in range(60): wr(VID/f"clip {i:02d}.mp4", random.randbytes(1<<20)*40)
cli("new",DB,DOC,PIC,VID); cli("scan",DB)
red=Drive("Red",mb=5000); blue=Drive("Blue",fs="exfat",mb=5000); small=Drive("Small",mb=1500)
cli("drive",DB,red.root,"Red USB"); cli("drive",DB,blue.root,"Blue USB"); cli("drive",DB,small.root,"Small stick"); 
R=(DOC,PIC,VID)
def cmp(d,n):
    m=missing(d.root,R); say(f"BYTES on {n}: {len(m)} source files not there", m[:6])
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def backup(name):
    A[0].win.set_focus(); click("Back up"); show_popup(); shot("menu"); pick(name)
@step("open, back up red, pull it mid-job")
def _():
    start(DB); idle(); dump("open",main=False); esc()
    backup("Red USB"); time.sleep(2.5); shot("running-red"); red.unplug(); time.sleep(4); dump("red-pulled-midjob"); idle(30); time.sleep(3); dump("red-pulled-after"); print("LOG",log())
@step("tabs after pull")
def _():
    esc(); 
    for i in (1,2,3): tab(i); shot(f"pulled-tab{i}")
    cli("status",DB)
@step("replug red")
def _():
    red.plug(); time.sleep(6); dump("red-replugged"); esc(); cmp(red,"Red after pull")
    print("tmp:",[str(p) for p in Path(red.root).rglob("*.brodalf-tmp")])
@step("continue red")
def _():
    try: backup("Red USB")
    except Exception as e: say(e)
    time.sleep(1); idle(100); dump("red-continued"); esc(); cmp(red,"Red"); print("LOG",log())
@step("backup to all with small too small")
def _():
    blue_there=os.path.exists(blue.root); say("blue there",blue_there)
    click("Back up"); it=show_popup(); shot("all-menu")
    a=[t for t,s,_ in it if "All" in t]
    pick(a[0].replace("&","")) if a else pick("Blue USB")
    time.sleep(1.5); shot("all-running"); idle(110); time.sleep(1); dump("all-done"); print("LOG",log())
    cmp(blue,"Blue"); cmp(small,"Small")
@step("esc and look")
def _():
    esc()
    for i in (1,2,3): tab(i); dump(f"all-tab{i}")
    click("Back up"); show_popup(); shot("menu-after-full"); A[0].keys("{ESC}{ESC}"); cli("sets",DB); cli("need",DB); cli("status",DB)
@step("close mid backup")
def _():
    for i in range(8): wr(VID/f"new {i}.mp4", random.randbytes(1<<20)*150)
    click("Scan now"); time.sleep(1); idle(100); dump("newvid-scan"); esc()
    backup("Red USB"); time.sleep(2); A[0].win.post_message(0x10); time.sleep(1.5); dump("close-midjob"); 
    say("alive",A[0].alive())
@step("close: answer yes")
def _():
    if A[0].alive() and dlgs():
        for t in ("Stop it and close","Stop and close","Stop","Close","Yes","OK"):
            try: click(t); say("pressed",t); break
            except Exception as e: pass
    time.sleep(6); say("alive",A[0].alive()); shot("closed")
    if A[0].alive(): A[0].close()
@step("reopen")
def _():
    start(None); time.sleep(2); idle(); dump("reopened"); print("LOG",log()); esc(); cmp(red,"Red after stop")
@step("kill mid job, reopen")
def _():
    backup("Red USB"); time.sleep(1.5); shot("before-kill"); A[0].p.kill(); time.sleep(1); start(None); time.sleep(3); idle(); dump("after-kill"); print("LOG",log()); esc()
@step("pull during check")
def _():
    click("Check drive"); show_popup(); shot("checkmenu"); pick("Blue USB"); time.sleep(1); dump("check-q",main=False)
    if popups(): show_popup(); A[0].keys("{DOWN}{ENTER}")
    if dlgs(): click("Check every copy")
    time.sleep(1.5); shot("checking"); blue.unplug(); time.sleep(3); dump("check-pulled"); idle(20); time.sleep(2); dump("check-pulled2"); print("LOG",log()); esc(); cli("status",DB); blue.plug(); time.sleep(5); dump("blue-back")
@step("end")
def _(): esc(); A[0].close(); print("alive",A[0].alive())
