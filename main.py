import sys; sys.stderr=sys.stdout
from e2lib import *
PCD=Drive("Data",mb=5000); PIC=Path(PCD.root)/"Photos"; make_pc(PIC); T=Truth(); ROOTS=[DOC,PIC]; OLD={}
def compare(label,want,roots):
    cur={}
    for i,r in enumerate(roots):
        for k,v in tree(r).items(): cur[(i,k)]=v
    print("COMPARE",label,"wanted",len(want),"there",len(cur),"same",sum(cur.get(k)==v for k,v in want.items()),"missing",[k[1] for k in want if k not in cur][:10],"differ",[k[1] for k in want if k in cur and cur[k]!=want[k]][:10],"extra",[k[1] for k in cur if k not in want][:10])
def snap(): return {(i,k):v for i,r in enumerate(ROOTS) for k,v in tree(r).items()}
def a_first():
    global app,red,blue
    app=FT(None); newdb(app,PIC); red=setup_drive(app,"Red",3000); red.unplug(); blue=setup_drive(app,"Blue",3000); T.say(ROOTS,[blue]); 
    for i in range(10): mk(PIC/"2027"/f"N{i:02}.jpg",200000)
    fs=sorted((DOC/"Taxes").iterdir())
    for p in fs[:5]: p.write_bytes(R.randbytes(30000))
    (DOC/"Letters").rename(DOC/"Letters old"); (DOC/"Work/Plans/Wor03.docx").unlink()
    app.press("Scan now"); app.go("newer scanned"); app.big(); app.go("newer on blue only"); T.say(ROOTS,[blue]); blue.unplug(); time.sleep(4); app.go("all away"); app.risk("all away")
def b_onefile():
    global WANT
    WANT=snap(); red.plug(); time.sleep(4); app.go("red in"); app.tab("files")
    # one lost file: search for it, restore
    for c in app.win.descendants(class_name="Edit"):
        if c.control_id()==114: c.set_edit_text("IMG_2025_007"); time.sleep(2)
    app.state("search"); app.lists(5)
    for c in app.win.descendants(class_name="SysListView32"):
        if c.is_visible() and c.control_id()!=104: c.get_item(0).click_input(); time.sleep(1); break
    app.press("Restore..."); app.state("restore one plan"); print([app.texts(d) for d in app.dlg()])
    app.press("Restore","Choose","Into","OK",main=False); app.state("restore one where"); os.makedirs("C:/Back1",exist_ok=True); app.path_dialog("C:\\Back1","Choose"); app.go("restore one done","Restore","Yes","OK"); print(tree("C:/Back1"), WANT[(1,"2025\\IMG_2025_007.jpg")])
    for c in app.win.descendants(class_name="Edit"):
        if c.control_id()==114: c.set_edit_text(""); time.sleep(1)
def c_folder():
    t=[c for c in app.win.descendants(class_name="SysTreeView32")][0]; t.get_item("\\Papers").select(); time.sleep(1)
    app.tab("restore"); app.state("restore tab papers"); app.press("Restore what is selected"); app.state("restore folder plan"); print([app.texts(d) for d in app.dlg()])
    app.press("Restore","Choose","Into",main=False); app.state("restore folder where"); os.makedirs("C:/Back2",exist_ok=True); app.path_dialog("C:\\Back2","Choose"); app.go("restore folder done","Restore","Yes","OK"); compare("papers into Back2 with Red only",{k:v for k,v in WANT.items() if k[0]==0},["C:/Back2"])
def d_everything():
    # the PC's folders are emptied: a careless delete
    for r in ROOTS:
        for x in list(Path(r).iterdir()): shutil.rmtree(x) if x.is_dir() else x.unlink()
    app.press("Scan now"); app.go("all gone scanned","Not now","Later"); app.risk("all gone"); app.tabs("all gone",("files","restore","next"))
    app.tab("restore"); app.press("Restore everything"); app.state("restore all 1"); print([app.texts(d) for d in app.dlg()])
def d2():
    for k in range(6):
        if not app.dlg(): break
        app.state(f"restore all q{k}")
        if not app.press("Restore them to where","Put them back","Back where","Into their","To the original","Restore to","Original","Restore",main=False,quiet=True): break
        app.idle()
    app.state("restore all after red"); compare("back with Red only",WANT,ROOTS); app.risk("after red restore"); app.tabs("after red restore",("restore","files","local"))
    red.unplug(); time.sleep(2); blue.plug(); time.sleep(4); app.go("blue in for rest"); app.tab("restore"); app.press("Continue the restore"); app.go("continued","Continue","Restore"); compare("after Blue",WANT,ROOTS); T.say(ROOTS,[blue]); app.risk("after blue"); app.tabs("after blue",("restore","files"))
def e_newpc():
    global app
    try: app.close()
    except Exception: pass
    blue.unplug(); PCD.unplug(); shutil.rmtree(DOC); os.rename(DB,"C:/gone.brodalf"); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
    red.plug(); app=FT(None); app.state("new pc start"); app.menu("File->Recover the database from a backup drive..."); app.state("recover 1"); app.press("Recover","Look","Open","OK",main=False); app.state("recover 2"); app.path_dialog(DB,"Save"); time.sleep(3); app.go("recovered","Later","Not now"); app.risk("recovered"); app.tabs("recovered",("files","local","restore"))
def f_newpc2():
    blue.plug(); time.sleep(4); app.go("newpc blue in","Bring in"); app.risk("newpc blue"); app.tabs("newpc blue",("restore","files"))
    app.tab("restore"); app.press("Restore everything"); app.state("newpc restore 1"); print([app.texts(d) for d in app.dlg()])
    app.press("Restore",main=False); app.state("newpc restore 2"); os.makedirs("C:/Users/runneradmin/Restored",exist_ok=True); app.path_dialog("C:\\Users\\runneradmin\\Restored","Choose"); app.go("newpc restored","Restore","Yes"); compare("new pc",WANT,["C:/Users/runneradmin/Restored/Papers","C:/Users/runneradmin/Restored/Photos"]); app.risk("newpc end"); app.tabs("newpc end",("files",)); app.close()
run(a_first,b_onefile,c_folder,d_everything,d2,e_newpc,f_newpc2)
