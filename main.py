from w import *
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled()); c.click(); time.sleep(1); return
def show(t): a.snap(t,0); a.head()
def warn():
    for c in a.win.descendants(class_name="Button"):
        if "warning" in c.window_text() and c.is_visible(): c.click(); time.sleep(1); break
OK=("Restore everything as it was backed up last","Restore them as","Restore everything","Restore all","Put them back where they were","Restore","Continue","Yes","OK","Close")
@step("setup by cli")
def _():
    global R,B
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); B=Drive("Blue",fs="exfat",mb=1900)
    for d in(R,B): cli("drive",DB,d.root,d.label,quiet=True)
    cli("backup",DB,"--plugged","--scan",quiet=True); shutil.copytree(DOC/"Work","C:/keepwork"); shutil.copytree(DOC/"Letters","C:/keepletters"); days(10)
    (DOC/"Letters/doc 000.txt").write_text("edited letter\n"*50); shutil.rmtree(DOC/"Work"); cli("backup",DB,"Red","--scan"); cli("backup",DB,"Red","--accept-changes",quiet=True)
@step("warnings; restore deleted folder in place; restore everything")
def _():
    global a
    a=A(DB); a.drain(("OK",),tag="open"); warn(); show("warnings"); print(a.texts()[:200])
    a.keys("^6"); time.sleep(1); a.button("Restore deleted files"); a.drain(OK,tag="del",quiet=6); show("del"); same("C:/keepwork",DOC/"Work","Work back in place")
    a.button("Restore everything"); a.drain(OK,tag="all",folder="C:\\back",quiet=6); show("all"); same(DOC,"C:/back/Documents","docs"); same(PIC,"C:/back/Pictures","pics")
    big(); a.drain(("Back up","OK","Close"),tag="bk",quiet=5); show("bk"); check([R,B],roots)
@step("older version by the window")
def _():
    a.keys("^1"); time.sleep(1)
    e=[c for c in a.win.descendants(class_name="Edit") if c.control_id()==114][0]; e.set_focus(); a.keys("doc 000"); time.sleep(2); lv=[c for c in a.win.descendants(class_name="SysListView32") if c.control_id()==129][0]; print("rows",lv.item_count(),lv.texts()[:12]); lv.get_item(0).click_input(); time.sleep(1.5); show("file")
    d=[c for c in a.win.descendants(class_name="SysListView32") if c.control_id()==104][0]; T=d.texts(); print("DETAIL",T)
    n=d.item_count(); 
    for i in range(n):
        if "ersion 1" in " ".join(d.get_item(i,j).text() for j in range(d.column_count())): break
    d.get_item(i).click_input(button="right"); time.sleep(1); a.shot("ctx"); a.keys("{DOWN}{ENTER}"); a.drain(OK,tag="ver",folder="C:\\ver1",quiet=5); show("ver"); print({k:(v==sha("C:/keepletters/doc 000.txt")) for k,v in tree("C:/ver1").items()} if os.path.exists("C:/ver1") else "none")
@step("new PC")
def _():
    global a
    a.close(); o=Path("C:/oldpc"); o.mkdir(); shutil.move(str(DB),str(o)); ig=lambda d,f:[x for x in f if x.startswith("My ")]; shutil.copytree(DOC,o/"Documents",ignore=ig); shutil.copytree(PIC,o/"Pictures")
    for r in(DOC,PIC):
        for d in r.iterdir():
            if not d.name.startswith("My ") and d.is_dir(): shutil.rmtree(d,ignore_errors=True)
    shutil.rmtree(H/"AppData/Local/BRODALF",ignore_errors=True); R.unplug(); B.unplug(); days(3)
    a=A(None); a.drain(("Cancel",),tag="np",quiet=3); a.shot("np0"); a.main(20); B.plug(); time.sleep(3); a.drain(("Recover","Not now"),tag="np1",quiet=3,limit=20)
    a.menu("File->Recover the database from a backup drive..."); a.drain(("Recover","Use","Save","Not now","OK","Close"),tag="recover",quiet=6); warn(); show("recovered")
    big(); a.drain(OK,tag="npbig",quiet=6); show("npbig"); same(o/"Documents",DOC,"newpc docs"); same(o/"Pictures",PIC,"newpc pics")
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(OK,tag="npres",folder="C:\\np",quiet=6); show("npres"); 
    same(o/"Documents",DOC,"newpc docs"); same(o/"Pictures",PIC,"newpc pics"); print(os.path.exists("C:/np") and len(tree("C:/np")))
    R.plug(); time.sleep(3); a.drain(("Bring it in","Bring","Take","OK","Close"),tag="npred",quiet=6); warn(); show("npred"); big(); a.drain(OK,tag="npbig2",quiet=6); show("npbig2"); a.button("Scan now"); a.drain(("OK","Close"),tag="s"); show("npend"); a.close(); cli("need",DB if DB.exists() else next(H.rglob("*.brodalf")))
