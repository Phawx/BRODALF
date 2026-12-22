from jlib import *
from datetime import datetime
ps("Set-TimeZone -Id 'Eastern Standard Time'")
mkfiles(); G={}; REAL=time.time(); M0=time.monotonic()
os.utime(DOC/"Notes.txt",(1784550000,1784550000)) # July 2026
def day(n):
    t=datetime.fromtimestamp(REAL+(time.monotonic()-M0)+n*86400); print(ps(f"Set-Date -Date '{t:%Y-%m-%d %H:%M:%S}' | Out-Null").strip()); say("DAY",n)
ps("Stop-Service w32time -Force")
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def menu(btn,name=None):
    A[0].win.set_focus(); click(btn); show_popup(); shot(btn.split()[0]+"-menu")
    if name: pick(name)
    else: A[0].keys("{ESC}{ESC}")
def cmp(d,n):
    m=[x for x in missing(d.root) if ".lock" not in x and ".brodalf" not in x]; say(f"BYTES on {n}: {len(m)} source files not there", m[:6])
def big():
    A[0].win.set_focus(); time.sleep(.3); b=ctl(125); say("BIG",b.window_text()); b.click_input(); time.sleep(1)
def add(p,ok=True):
    click("Add a folder"); folder_dialog(p); time.sleep(.7); dump("added-"+Path(p).name[:12].replace(":",""),main=False)
DB=HOME/"Desktop"/"Home.brodalf"
try:
    @step("wizard: nested folders, a whole drive")
    def _():
        start(); click("New database"); add(DOC/"Taxes"); add(DOC); 
        if len(dlgs())>1: A[0].keys("{ENTER}"); time.sleep(.5); dump("nested-after",main=False)
        add(DOC)
        if len(dlgs())>1: A[0].keys("{ENTER}")
        l=[c for c in dlgs()[0].descendants() if c.class_name()=="ListBox"][0]; print("LB",l.item_texts()); 
    @step("wizard next")
    def _():
        for _ in range(3):
            l=[c for c in dlgs()[-1].descendants() if c.class_name()=="ListBox"]
            if l and l[0].item_count(): l[0].select(0); click("Remove")
        add(DOC); add(PIC); click("Next"); folder_dialog(DB); time.sleep(2); idle(); dump("wizard-done"); esc()
    @step("big button Set up a drive: choose D: (Temp)")
    def _():
        big(); it=show_popup(); shot("setup-menu"); pick("(D:)") ; time.sleep(2); dump("setup-D",main=False)
        for i in range(2):
            if dlgs():
                tx=dtext(dlgs()[0])
                for b in ("Set up drive","Back up now"):
                    if b in tx: click(b); time.sleep(2); dump(f"setup-D{i}",main=False); break
        idle(); dump("setup-D-done"); esc(); tab(3); dump("D-local"); print(ps("Get-Partition | ft DiskNumber,DriveLetter,Size"))
    @step("red via question, then name clash")
    def _():
        red=G['red']=Drive("Backup",mb=1300); time.sleep(5); click("Set it up"); time.sleep(2); click("Set up drive"); time.sleep(2); click("Back up now"); time.sleep(1); idle(); esc(); dump("red-ok")
        b2=G['b2']=Drive("Backup",fs="exfat",mb=1300); time.sleep(5); dump("second-same-label",main=False); click("Set it up"); time.sleep(2); dump("clash-name",main=False); click("Set up drive"); time.sleep(2); dump("clash",main=False)
        if "Back up now" in dtext(dlgs()[0]): click("Back up now")
        else: esc()
        time.sleep(1); idle(); dump("clash-done"); esc(); cmp(red,"first Backup"); cmp(b2,"second Backup")
    @step("timezone")
    def _():
        tab(1); print("\n".join(x for x in lv(ctl(129)))); print(ps(f"(Get-Item '{DOC}\\Notes.txt').LastWriteTime.ToString()")); shot("tz")
    @step("left open: big button after 2 days, unscanned files")
    def _():
        wr(DOC/"a.txt","scanned change"); A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle(); esc()
        wr(DOC/"written later.docx",random.randbytes(40000)); wr(DOC/"Budget 2026.xlsx",random.randbytes(82000)); day(2); time.sleep(5); shot("left-open")
        big(); time.sleep(1); 
        if dlgs(): dump("big-q",main=False)
        idle(); dump("left-open-done1"); esc(); big(); time.sleep(1); idle(); dump("left-open-done2"); esc(); cmp(G['red'],"first"); cmp(G['b2'],"second"); tab(3); shot("left-open-local"); print("LOG",log())
        A[0].menu("Tools->Back up to &every plugged-in drive"); time.sleep(2); dump("every-stale",main=False); idle(); esc()
    @step("wipe one and plug again")
    def _():
        b=G['b2']; A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle(); esc(); b.unplug(); time.sleep(3); b.plug(); 
        print(ps(f"Format-Volume -DriveLetter {b.letters[0]} -FileSystem exFAT -NewFileSystemLabel Backup -Force -Confirm:$false")); time.sleep(5); dump("wiped"); 
        if dlgs(): dump("wiped-q",main=False); A[0].keys("{ENTER}"); time.sleep(2); dump("wiped-q2",main=False); 
        esc(); idle(); dump("wiped-after")
    @step("second window on the same database")
    def _():
        p=subprocess.Popen([EXE,str(DB)]); time.sleep(6); shot("second-window")
        from pywinauto import Application
        try:
            for w in Application(backend="win32").connect(process=p.pid).windows():
                if w.is_visible(): print("  2nd:",w.class_name(),repr(w.window_text()),[c.window_text() for c in w.descendants() if c.window_text()][:12])
        except Exception as e: say("second",e)
        p.kill()
    @step("small and maximised window")
    def _():
        esc(); tab(3); A[0].win.maximize(); time.sleep(1.5); shot("max-local"); tab(1); shot("max-files"); A[0].win.restore(); A[0].win.move_window(50,50,820,620); time.sleep(1.5); shot("small-files"); tab(3); shot("small-local"); tab(2); shot("small-next"); A[0].close()
finally: day(0)
