from jlib import *
mkfiles(); G={}; DB=HOME/"Desktop"/"Home.brodalf"; VID=HOME/"Videos"
for i in range(50): wr(VID/f"clip {i:02d}.mp4", random.randbytes(1<<20)*40)
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def menu(btn,name=None):
    A[0].win.set_focus(); click(btn); show_popup(); shot(btn.split()[0]+"-menu")
    if name: pick(name)
    else: A[0].keys("{ESC}{ESC}")
def cmp(d,n,roots=(DOC,PIC,VID)):
    m=[x for x in missing(d.root,roots) if "My Videos" not in x and "My Pictures" not in x and ".lock" not in x]; say(f"BYTES on {n}: {len(m)} source files not there", m[:6])
cli("new",DB,DOC,PIC,VID,quiet=True); cli("scan",DB,quiet=True)
red=Drive("Red",mb=5000); blue=Drive("Blue",fs="exfat",mb=5000)
cli("drive",DB,red.root,"Red USB",quiet=True); cli("drive",DB,blue.root,"Blue USB",quiet=True); cli("backup",DB,"Blue USB",quiet=True)
@step("unplug blue while red is backed up")
def _():
    start(DB); idle(); esc(); tab(3); menu("Back up","Red USB"); time.sleep(3); blue.unplug(); time.sleep(6); dump("blue-out-during-red"); idle(110); time.sleep(3); dump("red-done"); esc(); cmp(red,"Red")
@step("second drive with a taken label")
def _():
    g=G['g']=Drive("Red USB",fs="exfat",mb=1300); time.sleep(5); dump("clash0",main=False); click("Set it up"); time.sleep(2); dump("clash1",main=False); click("Set up drive"); time.sleep(2); dump("clash2",main=False); A[0].keys("{ENTER}"); time.sleep(2); dump("clash3",main=False); esc(); g.unplug(); time.sleep(3)
@step("blue comes back wiped")
def _():
    blue.plug(); time.sleep(5); esc(); blue.unplug(); time.sleep(3)
    diskpart([f'select vdisk file="{blue.vhd}"',"attach vdisk","select partition 1","format fs=exfat quick label=Blue"]); time.sleep(6); dump("blue-wiped"); 
    for i in range(6):
        d=dlgs()
        if not d: break
        tx=dtext(d[0]); done=False
        for b in ("Set it up again","It is Blue USB","Yes","Set it up as a backup drive","Set up drive","Back up now","OK"):
            if b in tx:
                try: click(b); done=True; break
                except Exception: pass
        if not done: A[0].keys("{ENTER}")
        time.sleep(2.5); dump(f"wiped-{i}",main=False)
        if not dlgs(): break
    idle(110); time.sleep(1); dump("wiped-done"); esc(); cmp(blue,"Blue after wipe")
@step("scan while a file vanishes, close during scan")
def _():
    for i in range(12): wr(VID/f"big {i}.mp4", random.randbytes(1<<20)*150)
    A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(.6); shot("scanning"); A[0].win.post_message(0x10); time.sleep(1.5); dump("close-in-scan",main=False)
    if dlgs(): click("Stop and close"); time.sleep(4)
    say("alive",A[0].alive())
    if A[0].alive(): A[0].close()
    start(DB); time.sleep(1); shot("reopen-scan"); idle(110); dump("reopened-after-scan-stop")
@step("restore everything to a new folder")
def _():
    esc(); tab(6); click("Restore everything"); time.sleep(1.5); dump("restore-q",main=False)
    T=Path("C:/Back again"); T.mkdir(exist_ok=True)
    if fdlg(): folder_dialog(T)
    for i in range(4):
        time.sleep(1.5); d=dlgs()
        if not d: break
        dump(f"restore-{i}",main=False)
        if fdlg(): folder_dialog(T); continue
        tx=dtext(d[0])
        for b in ("Restore what the plugged-in","Restore now","Restore","Choose a folder","OK"):
            if b in tx:
                try: click(b); break
                except Exception: pass
    idle(110); time.sleep(1); dump("restored"); esc()
    have=set(shas(T).values()); m=[p for r in(DOC,PIC,VID) for p,h in shas(r).items() if h not in have and "\\My " not in p]; say("restored: missing",len(m),m[:15])
@step("end")
def _(): esc(); A[0].close(); cli("status",DB); cli("drives",DB)
