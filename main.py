from w import *
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled()); return
def show(t): a.snap(t,0); a.head(); big()
OK=("Restore everything as it was backed up last","Restore them as","Restore everything","Restore all","Put them back where they were","Restore","Continue","Yes","OK","Close")
@step("wrong answer, then real Red back, then Set up another drive > Red")
def _():
    global R,T,a
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); cli("drive",DB,R.root,"Red",quiet=True); cli("backup",DB,"--plugged","--scan",quiet=True); R.unplug()
    a=A(DB); a.drain(("OK",),tag="open"); T=Drive("Twin",mb=1500); time.sleep(4); a.drain(("Set it up as a backup drive","Red","Set up drive","Back up now","Set it up again","OK","Close"),tag="twin",quiet=6); check([T],roots)
    T.unplug(); time.sleep(3); R.plug(); time.sleep(5); a.drain(("OK","Close"),tag="redback",quiet=6); show("redback"); check([R],roots)
@step("menu")
def _():
    print(a.menus()[:3000])
    a.keys("^3"); time.sleep(1); a.shot("lb0"); a.keys("^1")
    b=[c for c in a.win.descendants(class_name="Button") if c.is_visible() and c.window_text().replace("&","").startswith("Set up another drive")]
    print("buttons",[x.window_text() for x in b])
    if b: b[0].click()
    time.sleep(1.5); a.shot("popup")
    try:
        for c in U().window(class_name="#32768").descendants(): print("ITEM",c.element_info.control_type,c.window_text())
    except Exception as e: print("no popup",e)
@step("pick Red (Z:)")
def _():
    L=R.letters[0]
    try:
        for c in U().window(class_name="#32768").descendants():
            if f"{L}:" in c.window_text(): print("pick",c.window_text()); c.click_input(); break
    except Exception as e: print(e)
    time.sleep(2); a.drain(("Have them count","Count them","Yes","OK","Close"),tag="count",quiet=6); show("after"); a.keys("^3"); time.sleep(1); a.shot("lb1"); a.keys("^1")
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(OK,tag="r1",folder="C:\\r1",quiet=5); show("r1"); same(DOC,"C:/r1/Documents"); same(PIC,"C:/r1/Pictures")
    a.keys("^1"); T.plug(); time.sleep(5); a.drain(("OK","Close"),tag="both",quiet=6); show("both"); a.close(); cli("status",DB); cli("drives",DB); cli("need",DB)
