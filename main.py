from w import *
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled()); c.click(); time.sleep(1); return
def show(t): a.snap(t,0); a.head()
def warn():
    for c in a.win.descendants(class_name="Button"):
        if "warning" in c.window_text() and c.is_visible(): c.click(); time.sleep(1); break
OK=("Restore it from my backup drives","Back where it was","Put it back where it was","Restore everything as it was backed up last","Restore","Continue","Yes","OK")
@step("setup, drive formatted while the window is open")
def _():
    global R,T,L,a
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); T=Drive("Blue",mb=1900); L=Drive("Large",mb=3000)
    for d in(R,T,L): cli("drive",DB,d.root,d.label,quiet=True)
    cli("backup",DB,"--plugged","--scan",quiet=True); (DOC/"Letters/doc 000.txt").write_text("edited letter\n"*50); cli("backup",DB,"--plugged","--scan",quiet=True)
    a=A(DB); a.drain((),tag="o"); ex=subprocess.Popen(["explorer",L.root]); time.sleep(4); a.shot("explorer")
    print(ps(f"Format-Volume -DriveLetter {L.letters[0]} -FileSystem NTFS -NewFileSystemLabel LARGE -Force -Confirm:$false")[:60]); time.sleep(2); a.shot("fmt-before-return"); a.win.set_focus(); time.sleep(5); warn(); show("fmt-back"); print("ON LARGE",len(tree(L.root)))
    time.sleep(65); show("fmt-60s"); big(); a.drain(("Set it up again","Large","Back up now","OK","Close"),tag="fmt2",quiet=6); show("fmt2"); check([L],roots); L.unplug()
@step("older version")
def _():
    a.win.set_focus(); a.keys("^1"); e=[c for c in a.win.descendants(class_name="Edit") if c.control_id()==114][0]; e.set_focus(); a.keys("doc 000"); time.sleep(2); lv=[c for c in a.win.descendants(class_name="SysListView32") if c.is_visible() and c.control_id()==115][0]; lv.get_item(0).click_input(); time.sleep(1.5)
    c=[c for c in a.win.descendants(class_name="SysListView32") if c.is_visible() and c.control_id()==101][0]; T=[c.get_item(k).text() for k in range(c.item_count())]; print("versions",T); k=T.index("v1"); c.get_item(k).click_input(button="right"); time.sleep(1); a.shot("ctx"); a.keys("{DOWN}{ENTER}"); a.drain(OK,tag="ver",folder="C:\\ver1",quiet=5); print({x:open(os.path.join("C:/ver1",x)).read(12) for x in tree("C:/ver1")}); a.snap("ver",0)
@step("new PC, restore where it was")
def _():
    global a
    a.close(); o=Path("C:/oldpc"); o.mkdir(); shutil.move(str(DB),str(o)); ig=lambda d,f:[x for x in f if x.startswith("My ")]; shutil.copytree(DOC,o/"Documents",ignore=ig); shutil.copytree(PIC,o/"Pictures")
    for r in(DOC,PIC):
        for d in r.iterdir():
            if not d.name.startswith("My ") and d.is_dir(): shutil.rmtree(d,ignore_errors=True)
    (DOC/"new on this pc.txt").write_text("hello"); shutil.rmtree(H/"AppData/Local/BRODALF",ignore_errors=True)
    a=A(None); a.drain(("Recover it","Recover the database","Save","Leave it for now","Restore","OK","Close"),tag="rec",quiet=7); warn(); show("rec")
    for k in range(3): big(); a.drain(OK+("Close",),tag="npbig%d"%k,quiet=6)
    show("npbig"); same(o/"Documents",DOC,"newpc docs"); same(o/"Pictures",PIC,"newpc pics"); a.close()
