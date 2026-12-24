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
def d_redfirst():
    # README's words: recover from the older drive and restore from it, get to the newer drive later
    app.close(); red.unplug(); PCD.unplug(); fresh(); red.plug(); time.sleep(2); recover("RF"); b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]; b[0].click(); time.sleep(1.5); app.go("RF papers back",*P); compare("RF papers",WANT,ROOTS); app.press("Scan now"); app.go("RF scan","Leave it for now"); app.risk("RF only red")
    blue.plug(); time.sleep(4); app.go("RF blue in","Bring in","Bring them up to date","Not now"); compare("RF after bring in",WANT,ROOTS); app.big(); app.go("RF big","Bring them up to date","Not now","Leave it for now"); compare("RF end",WANT,ROOTS); app.close()

def e_big():
    global app,red2,NEW,PCD2
    # a fresh PC folder with large files: close / kill in the middle of work
    NEW=Path("C:/Big"); [mk(NEW/f"d{i%5}"/f"b{i:02}.bin",60_000_000) for i in range(40)]
    fresh(); app=FT(None); app.press("Create a new"); 
    if not app.dlg(): app.press("New database")
    app.press("Add a folder"); app.path_dialog(NEW,"Choose"); app.press("Next"); app.path_dialog(DB,"Save"); app.idle(); app.state("big new")
    red2=Drive("Grey",mb=6000); [time.sleep(1) for _ in range(20) if not app.dlg()]; time.sleep(1); app.press("Set it up"); time.sleep(1); app.press("Set up drive"); [time.sleep(1) for _ in range(20) if not app.dlg()]; app.press("Back up now"); time.sleep(3)
    app.win.post_message(0x10); time.sleep(2); app.state("X while backing up"); app.press("Stop","Close","Yes","Quit",main=False,quiet=True); time.sleep(8); print("alive",app.alive()); 
    if app.alive(): app.state("X after"); app.kill()
    T.on.clear(); T.say([NEW],[red2]); app=FT(DB,wait=6); app.go("reopened after X","Not now"); app.risk("after X"); app.big(); app.go("finish","Not now"); T.say([NEW],[red2]); app.risk("finished")
def f_restore_kill():
    global app
    want=snap([NEW]); shutil.rmtree(NEW); app.press("Scan now"); app.go("big gone","Leave it for now"); b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]; b[0].click(); time.sleep(1.5); app.press("Back where it was",main=False); time.sleep(1); app.press("Restore ","Put ",main=False); time.sleep(3); app.state("mid restore"); app.kill(); compare("killed mid restore",want,[NEW])
    app=FT(DB,wait=6); app.go("reopened after kill in restore","Not now","Leave it for now"); compare("reopened",want,[NEW]); app.risk("killed restore"); app.big(); app.go("continue after kill","Continue","Bring them up to date",*P); compare("continued",want,[NEW]); app.press("Scan now"); app.go("scan end","Not now","Leave it for now"); compare("end",want,[NEW]); T.say([NEW],[red2]); app.risk("end")
    # pulled out while restoring
    shutil.rmtree(NEW); app.press("Scan now"); app.go("big gone 2","Leave it for now"); b=[c for c in warnbtns(app) if c.window_text().startswith("Restore it")]; b[0].click(); time.sleep(1.5); app.press("Back where it was",main=False); time.sleep(1); app.press("Restore ","Put ",main=False); time.sleep(3); red2.unplug(); time.sleep(3); app.go("drive pulled mid restore","Not now","Close"); compare("pulled",want,[NEW]); app.press("Scan now"); app.go("scan after pulled","Not now","Leave it for now"); app.risk("pulled restore")
    red2.plug(); time.sleep(4); app.go("back after pulled","Not now"); app.big(); app.go("continue after pulled","Continue","Bring them up to date",*P); compare("after pulled continue",want,[NEW]); app.press("Scan now"); app.go("final scan","Not now","Leave it for now"); app.risk("final"); T.say([NEW],[red2]); app.close()
run(a_first,d_redfirst,e_big,f_restore_kill)
