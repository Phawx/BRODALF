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
def many():
    for d in range(400):
        p=PC/f"Documents/many/d{d}"; p.mkdir(parents=True,exist_ok=True)
        for i in range(100): (p/f"f{i}.txt").write_bytes(b"%d-%d"%(d,i)*400)
    def stopnow():
        for i in range(200):
            for c in s().app.win.descendants(class_name="Button"):
                if c.is_visible() and c.window_text().replace("&","").startswith("Stop") and c.is_enabled(): time.sleep(.3); c.click(); return True
            time.sleep(.02)
    menupick(1,"stop"); print("stopped",stopnow()); time.sleep(3); s().shot("stopped"); s().settle([]); s().shot("stop-declined"); s().say("stopped, declined"); state("Documents/many/d399/f99.txt")
    menupick(1,"stop2"); print("stopped",stopnow()); time.sleep(3); s().settle(["Back up without"],300); s().shot("stop-without"); s().say("stopped, backed up without"); state("Documents/many/d0/f0.txt","Documents/many/d399/f99.txt")
    menupick(1,"then"); s().settle([],300); s().shot("then"); s().say("then backed up"); state("Documents/many/d399/f99.txt")
@step
def new_drive():
    """a third drive set up: what changed since the last scan is on it"""
    f=edit("third"); A["Third"]=Drive("Third",mb=1500); ALL.append(A["Third"]); time.sleep(4); s().settle(NEWD,300); s().shot("third"); s().say("third"); state(*f)
runall()
