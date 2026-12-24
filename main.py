import sys; from e2lib import *
import lab
sys.stderr=sys.stdout
R=random.Random(7)
DOC=Path.home()/"Documents"/"Papers"; PCD=Drive("Data",mb=1500); PIC=Path(PCD.root)/"Photos"
def mk(p,n): p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(R.randbytes(n))
for y in (2024,2025,2026):
    for i in range(25): mk(PIC/f"{y}"/f"IMG_{y}_{i:03}.jpg", R.randint(50_000,900_000))
for t in ("Taxes","Letters","Work/Plans"):
    for i in range(20): mk(DOC/t/f"{t[:3]}{i:02}.docx", R.randint(2000,60000))
ROOTS=[DOC,PIC]; T=Truth(); DB=Path.home()/"family.brodalf"
def s_new():
    global app
    app=A2(None); app.state("s1 start")
    app.press("New database"); app.state("s1 newdb"); print(app.texts(app.dlg()[0]) if app.dlg() else "")
def s_new2():
    app.press("Add"); app.state("s1 add"); app.path_dialog(DOC,"Choose"); app.state("s1 added")
    app.press("Add"); app.path_dialog(PIC,"Choose"); app.state("s1 added2",shot=True); print(app.texts(app.dlg()[0]) if app.dlg() else ""); app.lists()
def s_new3():
    print([ (b.window_text()) for w in app.dlg() for b in w.descendants(class_name="Button")])
    app.press("Create","Choose where","Next","OK","Save"); app.state("s1 save where"); app.path_dialog(DB,"Save"); app.idle(); app.state("s1 after new")
def s_drive():
    global red
    red=Drive("Red",mb=1000); time.sleep(4); app.state("s1 red in")
    print(app.texts(app.dlg()[0]) if app.dlg() else "")
    app.press("Set it up"); app.state("s1 red setup"); print(app.texts(app.dlg()[0]) if app.dlg() else "")
    app.press("Set up","OK","Set it up"); time.sleep(2); app.state("s1 red setup2"); app.press("Back up now"); app.idle(); app.state("s1 red done"); T.say(ROOTS,[red])
def s_rest():
    for t in ("next","local","restore","files"): app.tab(t); app.state("s1 tab "+t,log=0); app.lists(12)
    app.press("Files at risk"); app.state("s1 risk"); print(app.texts(app.dlg()[0]) if app.dlg() else ""); app.lists()
    print(app.menus()); print(app.texts())
for f in (s_new,s_new2,s_new3,s_drive,s_rest): step(f.__name__); attempt(f)
cli("status",DB); app.close()
