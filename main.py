import sys; sys.stderr=sys.stdout
from e2lib import *
PCD=Drive("Data",mb=5000); PIC=Path(PCD.root)/"Photos"; make_pc(PIC); T=Truth(); ROOTS=[DOC,PIC]
P=("Back where it was","Put ","Restore it too","Restore them too","Restore ","Continue","Choose this folder","Yes")
def a_first():
    global app,red,blue,WANT
    app=FT(None); newdb(app,PIC); red=setup_drive(app,"Red",3000); red.unplug(); blue=setup_drive(app,"Blue",3000)
    for i in range(10): mk(PIC/"2027"/f"N{i:02}.jpg",200000)
    fs=sorted((DOC/"Taxes").iterdir())
    for p in fs[:5]: p.write_bytes(R.randbytes(30000))
    (DOC/"Letters").rename(DOC/"Letters old"); (DOC/"Work/Plans/Wor03.docx").unlink()
    app.press("Scan now"); app.go("newer scanned"); app.big(); app.go("newer on blue only"); WANT=snap(ROOTS); blue.unplug(); red.plug(); time.sleep(4); app.go("red in")
def b_wipe():
    for r in ROOTS:
        for x in list(Path(r).iterdir()): shutil.rmtree(x) if x.is_dir() else x.unlink()
    app.press("Scan now"); app.go("all gone scanned","Leave it for now"); app.risk("all gone")
    for k in range(2):
        b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]
        if not b: print("no Restore it button",[c.window_text() for c in warnbtns(app)]); break
        b[0].click(); time.sleep(1.5); app.go(f"root{k} back with red",*P); compare(f"root {k}",WANT,ROOTS); app.risk(f"root{k} back")
    app.tabs("after red restore",("restore","files","local","next"))
def c_between():
    app.press("Scan now"); app.go("scan between","Leave it for now","Not now"); compare("scan between",WANT,ROOTS); app.risk("scan between")
    (DOC/"Taxes"/"Tax09.docx").write_bytes(R.randbytes(4444)); mk(PIC/"2028"/"while waiting.jpg",55555)
    app.press("Scan now"); app.go("worked on between","Leave it for now","Not now"); app.big(); app.go("big between","Not now","Leave it for now"); T.say(ROOTS,[red]); app.risk("worked between")
    app.close(); 
def d_blue():
    global app
    red.unplug(); time.sleep(2); app=FT(DB,wait=6); app.go("reopened waiting","Not now","Leave it for now"); blue.plug(); time.sleep(4); app.go("blue in","Not now"); app.tab("restore"); app.state("blue in restore tab"); print([(c.window_text(),c.is_enabled()) for c in app.win.descendants(class_name="Button") if c.is_visible()])
    app.press("Continue the restore"); app.go("continued","Continue",*P); compare("after Blue continue",WANT,ROOTS); print(app.next_text())
    if any("up to date" in x for x in app.next_text()): app.big(); app.go("bring up to date","Bring them up to date",*P); compare("after bring",WANT,ROOTS)
    app.press("Scan now"); app.go("scan after blue","Leave it for now","Not now"); compare("after scan",WANT,ROOTS); T.say(ROOTS,[blue]); app.risk("after blue"); app.tabs("after blue",("restore","files"))
    app.big(); app.go("big after blue","Not now","Leave it for now"); T.say(ROOTS,[blue]); app.risk("end pc")
def e_newpc():
    global app,WANT2
    WANT2=snap(ROOTS); app.close(); blue.unplug(); PCD.unplug(); shutil.rmtree(DOC,ignore_errors=True); os.rename(DB,"C:/gone.brodalf"); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
    red.plug(); time.sleep(2); app=FT(None); app.state("new pc start"); app.press("Recover the database",main=False)
    app.state("recover 1"); app.press("Recover it",main=False); app.path_dialog(DB,"Save"); time.sleep(3); app.go("recovered","Leave it for now","Not now")
    blue.plug(); time.sleep(4); app.go("newpc blue in","Bring in","Not now"); print("ON PC NOW:",len(snap([DOC])),"files"); app.risk("newpc blue")
    app.big(); app.go("newpc bring up to date","Bring them up to date","Leave it","Not now"); print("ON PC AFTER BRING:",len(snap([DOC])),"files")
    os.makedirs("C:/Users/runneradmin/Restored",exist_ok=True); app.tab("restore"); app.press("Restore everything"); time.sleep(1); app.state("newpc all q")
    for k in range(4):
        if not app.dlg(): break
        if any(d.window_text().startswith("Choose") for d in app.dlg()): app.path_dialog("C:\\Users\\runneradmin\\Restored","Choose"); break
        app.press("Restore it too","Restore them too","Restore everything",main=False)
    app.go("newpc restored","Restore ","Back it up from here","Yes"); RR=["C:/Users/runneradmin/Restored/Papers","C:/Users/runneradmin/Restored/Photos"]; compare("new pc",WANT2,RR); app.risk("newpc end"); app.tabs("newpc end",("files",))
    app.press("Scan now"); app.go("newpc scan","Leave it for now","Not now"); app.risk("newpc scan"); T.say(RR,[red,blue]); app.big(); app.go("newpc big","Bring them up to date","Leave it","Not now"); compare("new pc after big",WANT2,RR); app.close()
run(a_first,b_wipe,c_between,d_blue,e_newpc)
