from story import *
sys.stderr=sys.stdout
import winreg
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(6): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
for i in range(120): w(f"Documents/notes/n{i}.txt",f"note {i} v1\n"*3)
w("Documents/thesis.docx",b"thesis morning"*500)
NEWD=["Set it up","Set up drive","Back up now","OK"]; CK=["Check every copy"]
A={}
def s(): return A["s"]
def state(*names):
    drivecheck(ALL,"state"); pc=tree(PC)
    for k in names: print("ON DRIVES",k,{l:(pc[k] in t.values()) for l,t in Dold.items()})
def edit(n):
    w("Documents/thesis.docx",(f"thesis {n}"*400).encode()); w(f"Documents/new-{n}.docx",(f"new chapter {n}"*400).encode())
    return "Documents/thesis.docx",f"Documents/new-{n}.docx"
def back(): s().app.win.minimize(); time.sleep(1.5); s().app.win.restore(); s().app.win.set_focus()
def menupick(k,name):
    s().app.win.set_focus(); time.sleep(.5); s().app.button("Back up..."); time.sleep(1); s().shot(name+"-menu")
    s().app.keys("{DOWN}"*k+"{ENTER}")
@step
def first():
    cli("new",DBP,PC/"Documents"); A["s"]=S(); s().settle()
    for n,mb,fs in (("Red",1700,"ntfs"),("Blue",1100,"exfat")):
        A[n]=Drive(n,mb=mb,fs=fs); ALL.append(A[n]); time.sleep(3); s().settle(NEWD)
    drivecheck(ALL,"first"); untilgreen(s(),"morning",CK); s().shot("green")
@step
def soon():
    """edited right after a scan, back up from the menu, then the second drive at once"""
    f=edit("soon"); time.sleep(5); back(); time.sleep(4); s().shot("soon-back"); s().say("soon: as of")
    menupick(1,"soon"); time.sleep(.3); s().shot("soon-running"); s().settle(); s().shot("soon-after1"); s().say("soon after one"); state(*f)
    menupick(2,"soon2"); s().settle(); s().shot("soon-after2"); s().say("soon after two"); state(*f)
@step
def look_front():
    """edited, two minutes later the window comes back: it looks by itself"""
    f=edit("front"); time.sleep(125); back(); time.sleep(5); s().shot("look-front"); s().say("look front"); state(*f)
    pressbig(s(),CK); s().shot("look-front-backed-up"); state(*f)
@step
def look_plug():
    """minimized; a drive is plugged in"""
    A["Red"].unplug(); time.sleep(2); s().app.win.minimize(); f=edit("plug"); time.sleep(125); A["Red"].plug(); time.sleep(8)
    s().app.win.restore(); s().app.win.set_focus(); time.sleep(.3); s().shot("look-plug"); s().say("look plug")
    s().app.button("Back up..."); time.sleep(1); s().shot("look-plug-menu"); s().app.keys("{UP}{UP}{ENTER}"); time.sleep(1); s().settle(); s().shot("look-plug-all"); s().say("all drives"); state(*f)
@step
def nothing_changed():
    time.sleep(130); back(); time.sleep(4); s().shot("look-nothing"); s().say("look with nothing changed")
@step
def many_changed():
    """what the scan before the backup finds is asked about"""
    for i in range(110): w(f"Documents/notes/n{i}.txt",os.urandom(300))
    menupick(1,"mass"); time.sleep(3); s().shot("mass"); print("dialogs",[d.window_text() for d in s().app.dialogs()]); s().settle(["Back up anyway"]); s().shot("mass-after"); s().say("mass"); state("Documents/notes/n5.txt")
    untilgreen(s(),"after mass",["Back up anyway"]+CK)
@step
def no_root():
    s().settle(); os.rename(PC/"Documents",PC/"Documents-away"); time.sleep(65)
    menupick(1,"noroot"); time.sleep(3); s().shot("noroot"); s().settle(["Not now","Later"]); s().shot("noroot-after"); s().say("no root")
    os.rename(PC/"Documents-away",PC/"Documents"); time.sleep(1); s().app.button("Scan now") if any(t.replace("&","")=="Scan now" for _,t,_ in s().top()) else None; s().settle(["Not now"]); s().shot("root-again"); s().say("root again")
@step
def many():
    s().app.close(); t=time.time()
    for d in range(1000):
        p=PC/f"Many/d{d//40}/s{d}"; p.mkdir(parents=True,exist_ok=True)
        for i in range(200): (p/f"f{i}.txt").write_bytes(b"%d-%d"%(d,i))
    print("200000 files made in",time.time()-t); BIG=Drive("Big",mb=3000); A["Big"]=BIG
    cli("add",DBP,PC/"Many"); t=time.time(); cli("scan",DBP); print("FIRST SCAN",time.time()-t); cli("drive",DBP,BIG.root,"Big"); t=time.time(); cli("backup",DBP,"Big",timeout=1500); print("FIRST BACKUP",time.time()-t)
    for r in range(3):
        for a in (("scan",DBP),("backup",DBP,"Big"),("backup",DBP,"Big","--scan")):
            t=time.time(); cli(*a,quiet=True); print("TIME",a[0],a[-1],round(time.time()-t,2))
@step
def yields():
    """a look runs over 200,000 files while the person presses something"""
    A["s"]=S(); s().settle(["Not now","Later"],600); s().shot("many-open")
    w("Many/d1/s40/new.txt","new"); time.sleep(125); back(); t=time.time(); time.sleep(1.2)
    seen=[]
    from PIL import ImageGrab
    while time.time()-t<12:
        x=[c.window_text() for c in s().app.win.descendants(class_name="msctls_statusbar32")]; seen.append((round(time.time()-t,1),x)); time.sleep(.3)
    s().shot("many-looked"); s().say("many looked"); 
    w("Many/d1/s41/new.txt","new"); time.sleep(320); back(); t=time.time(); time.sleep(1.6); s().shot("many-look-running")
    b=[c for c in s().app.win.descendants(class_name="Button") if c.is_visible() and c.window_text().startswith("Settings")]
    print("settings button",len(b)); t=time.time(); b[0].click_input(); 
    for i in range(40):
        if s().app.dialogs(): break
        time.sleep(.1)
    print("DIALOG AFTER",round(time.time()-t,2),[d.window_text() for d in s().app.dialogs()]); s().shot("many-settings"); s().app.keys("{ESC}"); time.sleep(10); s().shot("many-look-again"); s().say("looked again")
@step
def stop_it():
    """Stop during the scan before a backup"""
    time.sleep(65); menupick(1,"stop"); ok=False
    for i in range(60):
        for c in s().app.win.descendants(class_name="Button"):
            if c.is_visible() and c.window_text().replace("&","").startswith("Stop") and c.is_enabled(): c.click(); ok=True; break
        if ok: break
        time.sleep(.05)
    print("stopped",ok,i); time.sleep(2); s().shot("stopped"); s().settle(["Back up without"]); s().shot("stopped-after"); s().say("stopped")
@step
def german():
    s().app.close(); cli("backup",DBP,"--plugged","--scan",timeout=900)
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF")
    for l in ("de","es"):
        winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,l); A["s"]=S(); s().settle(["Nicht jetzt","Ahora no"],300); s().shot("lang-"+l); s().say(l); s().app.close()
runall()
