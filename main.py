from w import *
roots=[DOC,PIC]; a=None
RE=("Restore everything as it was backed up last","Restore them as","Restore everything","Restore all","Put them back where they were","Restore to","Restore","Continue","Yes","OK","Close")
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled())
def warn():
    for c in a.win.descendants(class_name="Button"):
        if "warning" in c.window_text() and c.is_visible(): print("WARN",c.window_text()); c.click(); time.sleep(1); break
def show(t):
    warn(); a.snap(t,0); a.head(); big()
def start(db,name,twin,wrong):
    global a,R,T
    cli("new",db,DOC,PIC,quiet=True); R=Drive(name,mb=1500); cli("drive",db,R.root,name,"--new",quiet=True); cli("backup",db,"--plugged","--scan",quiet=True); R.unplug()
    a=A(db); a.drain(("OK",),tag="open"); T=Drive(twin,mb=1500); time.sleep(4)
    a.drain(("Set it up as a backup drive",)+((name,) if wrong else ("No, set it up as a new drive",))+("Set up drive","Back up now","Set it up again","OK","Close"),tag=twin,quiet=6); show("after-"+twin); check([T],roots)
mk(3,150,60)
@step("1 wrong answer; the real Red back; not now; restore everything")
def _():
    db=H/"one.brodalf"; start(db,"Red","Twin",1)
    (DOC/"Taxes/doc 008.txt").unlink()
    T.unplug(); time.sleep(3); R.plug(); time.sleep(5); a.drain(("Not now",),tag="redback",quiet=6); show("redback")
    a.keys("^3"); time.sleep(1); a.shot("local1"); a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(("Have them count",)+RE,tag="r1",folder="C:\\r1",quiet=5); show("r1")
    same(DOC,"C:/r1/Documents"); same(PIC,"C:/r1/Pictures"); show("after-r1")
    a.keys("^1"); T.plug(); time.sleep(5); a.drain(("Not now","OK","Close"),tag="both",quiet=6); show("both"); a.keys("^3"); time.sleep(1); a.shot("local2")
    a.close(); cli("status",db); cli("drives",db); cli("need",db); R.unplug(); T.unplug()
@step("2 wrong answer; a restore waits; the real one is plugged in")
def _():
    global a
    db=H/"two.brodalf"; start(db,"Blue","Other",1); T.unplug(); time.sleep(4)
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(RE,tag="r2",folder="C:\\r2",quiet=5); show("waits")
    R.plug(); time.sleep(5); a.drain(("Have them count",)+RE,tag="blueback",folder="C:\\r2",quiet=8); show("blueback"); same(DOC,"C:/r2/Documents"); same(PIC,"C:/r2/Pictures"); a.close(); R.unplug()
@step("2b German and Spanish")
def _():
    global a
    db=H/"lang.brodalf"; start(db,"Rot","Zweites",1); a.menu("View->Language->Deutsch"); time.sleep(2); a.drain((),tag="lang",quiet=3); a.close(); T.unplug(); time.sleep(2); R.plug(); time.sleep(3)
    for later,everything,menu in ((("Jetzt nicht",),"Alles wiederherstellen","Ansicht->Sprache->Español"),(("Ahora no",),"Restaurar todo","Ver->Idioma->English")):
        a=A(db); a.drain(later,tag="alt",quiet=5); show("bar"); a.keys("^6"); time.sleep(1); print([c.window_text() for c in a.win.descendants(class_name="Button") if c.is_visible()])
        try: a.button(everything); time.sleep(2); a.shot("restore-"+later[0][:5]); print(a.text(a.tops()[-1])); a.keys("{ESC}"); time.sleep(2); a.keys("{ESC}"); time.sleep(1)
        except Exception as e: print(e)
        a.keys("^1"); a.menu(menu); time.sleep(2); a.drain((),tag="lang",quiet=3); a.close()
    R.unplug()
@step("3 wrong answer; opened with the real one there; have them count")
def _():
    global a
    db=H/"three.brodalf"; start(db,"Green","Third",1); a.close(); T.unplug(); time.sleep(2); R.plug(); time.sleep(2)
    cli("need",db); a=A(db); a.drain(("Have them count","OK","Close"),tag="greenopen",quiet=6); show("greenopen"); a.close(); cli("drives",db); T.plug(); cli("backup",db,"--plugged","--scan"); cli("need",db); R.unplug(); T.unplug()
@step("4 right answer")
def _():
    db=H/"four.brodalf"; start(db,"Black","Fourth",0); show("right"); a.keys("^3"); time.sleep(1); a.shot("local4")
    T.unplug(); time.sleep(2); R.plug(); time.sleep(4); a.drain(("Not now","OK","Close"),tag="blackback",quiet=6); show("blackback"); a.close(); cli("status",db); cli("need",db); R.unplug()
@step("5 a drive really formatted, in place")
def _():
    global a
    db=H/"five.brodalf"; cli("new",db,DOC,PIC,quiet=True); R=Drive("White",mb=1500); cli("drive",db,R.root,"White","--new",quiet=True); cli("backup",db,"--plugged","--scan",quiet=True)
    a=A(db); a.drain(("OK",),tag="o5"); print(ps(f"Format-Volume -DriveLetter {R.letters[0]} -FileSystem NTFS -NewFileSystemLabel WHITE -Force -Confirm:$false")); time.sleep(4); a.win.minimize(); time.sleep(1); a.win.restore(); a.win.set_focus(); a.keys("{F5}"); time.sleep(3); show("fmt0"); a.button("Set it up again"); a.drain(("Yes, it was wiped","White","Set it up again","Back up now","OK","Close"),tag="fmt",quiet=8); show("fmt"); check([R],roots); a.close(); cli("status",db); R.unplug()
