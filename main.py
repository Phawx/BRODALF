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
def fresh():
    shutil.rmtree(DOC,ignore_errors=True); shutil.rmtree("C:/Restored",ignore_errors=True); os.makedirs("C:/Restored")
    n=0
    while os.path.exists(f"C:/gone{n}.brodalf"): n+=1
    os.rename(DB,f"C:/gone{n}.brodalf"); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
def recover(tag):
    global app
    app=FT(None); app.press("Recover the database",main=False); app.press("Recover it",main=False); app.path_dialog(DB,"Save"); time.sleep(3); app.go(tag+" recovered","Leave it for now","Not now")
def restore_all(tag):
    app.tab("restore"); app.press("Restore everything"); time.sleep(1)
    for k in range(4):
        if not app.dlg(): break
        if any(d.window_text().startswith("Choose") for d in app.dlg()): app.path_dialog("C:\\Restored","Choose"); break
        app.press("Restore it too","Restore them too","Restore everything",main=False)
    app.go(tag+" restored","Restore ","Back it up from here","Back them up","Yes"); compare(tag,WANT,["C:/Restored/Papers","C:/Restored/Photos"]); app.risk(tag+" end"); print(app.next_text(),[c.window_text() for c in warnbtns(app)])
def b_control():
    global WANT
    app.close(); red.unplug(); PCD.unplug(); fresh(); blue.plug(); time.sleep(2); recover("control"); restore_all("control"); app.press("Scan now"); app.go("control scan","Leave it for now","Not now"); app.close()
def c_redblue():
    fresh(); blue.unplug(); red.plug(); time.sleep(2); recover("RB"); blue.plug(); time.sleep(4); app.go("RB blue in","Bring in","Not now")
    b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]; b[0].click(); time.sleep(1.5); app.go("RB papers back",*P); compare("RB papers",WANT,ROOTS); print(app.next_text())
    app.press("Scan now"); app.go("RB scan","Not now","Leave it for now"); compare("RB scan",WANT,ROOTS); app.risk("RB scan")
    app.big(); app.go("RB big","Bring them up to date","Not now"); compare("RB big",WANT,ROOTS); app.tabs("RB",("files",)); app.close()
def d_redfirst():
    # README's words: recover from the older drive and restore from it, get to the newer drive later
    fresh(); blue.unplug(); time.sleep(2); recover("RF"); b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]; b[0].click(); time.sleep(1.5); app.go("RF papers back",*P); compare("RF papers",WANT,ROOTS); app.press("Scan now"); app.go("RF scan","Leave it for now"); app.risk("RF only red")
    blue.plug(); time.sleep(4); app.go("RF blue in","Bring in","Bring them up to date","Not now"); compare("RF after bring in",WANT,ROOTS); app.big(); app.go("RF big","Bring them up to date","Not now","Leave it for now"); compare("RF end",WANT,ROOTS); app.close()
run(a_first,b_control,c_redblue,d_redfirst)
