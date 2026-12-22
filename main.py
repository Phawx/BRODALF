from jlib import *
from datetime import datetime,timedelta
mkfiles(); G={}; DB=HOME/"Documents"/"My backups.brodalf"; REAL=time.time(); M0=time.monotonic()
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
def scan():
    A[0].win.set_focus(); A[0].keys("{F5}"); time.sleep(1); idle()
def cmp(d,n):
    m=missing(d.root); say(f"BYTES on {n}: {len(m)} source files not there", m[:6])
def warn():
    for c in A[0].win.descendants():
        if c.class_name()=="BrodalfWarnings": print("  WARN",repr(c.window_text()))
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
red=Drive("Red",mb=1300); blue=Drive("Blue",fs="exfat",mb=1300)
cli("drive",DB,red.root,"Red USB",quiet=True); cli("drive",DB,blue.root,"Blue USB",quiet=True); cli("backup",DB,"--plugged",quiet=True)
try:
    @step("day1 check red via big button")
    def _():
        start(DB); idle(); esc(); A[0].win.set_focus(); time.sleep(.5)
        b=ctl(125); say("BIG",b.window_text()); b.click_input(); time.sleep(1.5); dump("bigcheck",main=False)
        if popups(): A[0].keys("{DOWN}{ENTER}")
        elif dlgs():
            for t in ("Check every copy","Check"):
                try: click(t); break
                except Exception: pass
        time.sleep(1); idle(); dump("day1-checked"); print("LOG",log()); esc(); blue.unplug(); red.unplug(); time.sleep(3)
    @step("day3: app left open, new files, plug red, big button without scanning")
    def _():
        wr(DOC/"Contract.docx",random.randbytes(50000)); wr(DOC/"Notes.txt","new notes\n")
        day(3); time.sleep(70); shot("day3-idle-open")
        red.plug(); time.sleep(6); dump("day3-red-plugged"); esc()
        menu("Back up","Red USB"); time.sleep(1); idle(); dump("day3-backup-noscan"); cmp(red,"Red day3 (no scan)"); esc()
    @step("day9 close and reopen")
    def _():
        A[0].close(); red.unplug(); day(9); start(DB); idle(); dump("day9-open"); esc(); print("LOG",log()); warn()
        blue.plug(); time.sleep(6); dump("day9-blue-in",main=False); esc(); menu("Back up","Blue USB"); time.sleep(1); idle(); dump("day9-blue-done"); cmp(blue,"Blue day9"); esc()
    @step("day20 rename a 120-file folder, edit 10")
    def _():
        day(20); os.rename(DOC/"Letters",DOC/"Old letters"); 
        for i in range(10): wr(DOC/f"Taxes/2024/receipt {4+5*(i%8)}.pdf",random.randbytes(50000+i))
        scan(); dump("day20-scan"); esc(); menu("Back up","Blue USB"); time.sleep(1); idle(); dump("day20-done"); cmp(blue,"Blue day20"); print("LOG",log()); esc()
    @step("day25 locked file and mass change")
    def _():
        day(25); f=open(DOC/"Budget 2026.xlsx","r+b"); import msvcrt
        h=ctypes.windll.kernel32.CreateFileW(str(DOC/"Contract.docx"),0xC0000000,0,None,3,0,None); say("lock",h)
        for i in range(120): wr(DOC/f"Old letters/letter {i:03d}.txt.locked",random.randbytes(2000)); (DOC/f"Old letters/letter {i:03d}.txt").unlink(missing_ok=True)
        scan(); dump("day25-scan"); esc(); warn(); menu("Back up","Blue USB"); time.sleep(2); dump("day25-ransom"); 
    @step("day25 show changed")
    def _():
        if dlgs(): click("Show the changed files"); time.sleep(1); dump("day25-changed",main=False)
        esc(); idle(); dump("day25-after"); print("LOG",log())
    @step("day25 undo by hand: put them back? accept instead")
    def _():
        menu("Back up","Blue USB"); time.sleep(2); 
        if dlgs(): click("Back up anyway")
        time.sleep(1); 
        if dlgs(): dump("day25-anyway-q",main=False)
        idle(); dump("day25-anyway-done"); cmp(blue,"Blue day25"); esc()
    @step("day40 swap letters: red comes with blue's letter")
    def _():
        l=blue.letters[0]; blue.unplug(); time.sleep(3); day(40)
        diskpart([f'select vdisk file="{red.vhd}"',"attach vdisk"]); time.sleep(3)
        diskpart([f"select volume {red.letters[0]}",f"assign letter={l}"]) if False else diskpart([f'select vdisk file="{red.vhd}"',"list partition","select partition 1" if True else "",f"remove letter={red.letters[0]}",f"assign letter={l}"])
        red.letters=[l]; time.sleep(6); dump("day40-red-as-blue"); esc(); warn(); print("LOG",log())
        menu("Back up"); scan(); menu("Back up","Red USB"); time.sleep(2); dump("day40-q",main=False)
        if dlgs():
            for t in ("Back up anyway","Back up now"):
                try: click(t); break
                except Exception: pass
        time.sleep(1); idle(); dump("day40-red-done"); cmp(red,"Red day40"); esc()
    @step("deleted list via warnings")
    def _():
        A[0].menu("View->Deleted f&iles..."); time.sleep(1); dump("deleted",main=False); esc(); tab(3); dump("day40-local")
    @step("dialog up while the drive is pulled")
    def _():
        g=Drive("Green",mb=1300); time.sleep(5); dump("green-q",main=False); g.unplug(); time.sleep(3); dump("green-pulled",main=False)
        if dlgs(): click("Set it up"); time.sleep(3); dump("green-setup-gone",main=False)
        for i in range(3):
            if dlgs():
                tx=dtext(dlgs()[0])
                for b in ("Set up drive","Back up now","OK"):
                    if b in tx: click(b); time.sleep(2); dump(f"green-setup-gone{i}",main=False); break
        esc(); print("LOG",log())
    @step("day400")
    def _():
        A[0].close(); day(400); start(DB); idle(); dump("day400"); esc(); cli  ; A[0].close(); cli("status",DB); cli("need",DB)
finally:
    day(0)
