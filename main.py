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
NEW=("Set it up as a backup drive","No, set it up as a new drive","Set up drive","Back up now","OK","Close")
@step("setup; twin set up rightly as new")
def _():
    global R,T,a
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); cli("drive",DB,R.root,"Red",quiet=True); cli("backup",DB,"--plugged","--scan",quiet=True); (DOC/"Taxes/doc 003.txt").unlink(); R.unplug()
    a=A(DB); a.drain(("OK",),tag="open"); T=Drive("Twin",mb=1500); time.sleep(4); a.drain(NEW,tag="twin",quiet=6); warn(); show("twin"); check([T],roots); a.keys("^3"); time.sleep(1); a.shot("local"); a.keys("^1")
@step("older version")
def _():
    (DOC/"Letters/doc 000.txt").write_text("edited letter\n"*50); a.win.set_focus(); big(); a.drain(("Back up","OK","Close"),tag="b",quiet=4)
    e=[c for c in a.win.descendants(class_name="Edit") if c.control_id()==114][0]; e.set_focus(); a.keys("doc 000"); time.sleep(2); lv=[c for c in a.win.descendants(class_name="SysListView32") if c.is_visible() and c.item_count()==1][0]; lv.get_item(0).click_input(); time.sleep(1.5)
    L=[(c.control_id(),c.item_count(),c) for c in a.win.descendants(class_name="SysListView32") if c.is_visible()]; print([(i,n) for i,n,_ in L])
    for i,n,c in L:
        for k in range(n):
            if c.get_item(k).text()=="v1": print("v1 row",c.get_item(k).text()); c.get_item(k).click_input(button="right"); time.sleep(1); a.shot("ctx"); a.keys("{DOWN}{ENTER}"); a.drain(OK,tag="ver",folder="C:\\ver1",quiet=5); print(tree("C:/ver1"), sha(DOC/"Letters/doc 000.txt")); a.snap("ver",0); return
@step("new PC, restore where it was")
def _():
    global a
    a.close(); o=Path("C:/oldpc"); o.mkdir(); shutil.move(str(DB),str(o)); ig=lambda d,f:[x for x in f if x.startswith("My ")]; shutil.copytree(DOC,o/"Documents",ignore=ig); shutil.copytree(PIC,o/"Pictures")
    for r in(DOC,PIC):
        for d in r.iterdir():
            if not d.name.startswith("My ") and d.is_dir(): shutil.rmtree(d,ignore_errors=True)
    (DOC/"new on this pc.txt").write_text("hello"); shutil.rmtree(H/"AppData/Local/BRODALF",ignore_errors=True)
    a=A(None); a.drain(("Recover the database",),tag="np",quiet=2,limit=6); a.drain(("Recover it","Save","Restore it from my backup drives","Back where it was","Restore","OK","Close"),tag="rec",quiet=7); warn(); show("rec")
    for k in range(3): big(); a.drain(OK+("Close",),tag="npbig%d"%k,quiet=6)
    show("npbig"); same(o/"Documents",DOC,"newpc docs"); same(o/"Pictures",PIC,"newpc pics"); R.plug(); time.sleep(3); a.drain(("Bring","Back up","OK","Close"),tag="npred",quiet=6); warn(); show("npred"); a.close()
@step("new database, drive with older backups")
def _():
    global a
    n=Path("C:/newdocs"); n.mkdir(); (n/"hi.txt").write_text("hi"); d3=H/"three.brodalf"; R.unplug(); T.unplug(); cli("new",d3,n,quiet=True); a=A(d3); a.drain((),tag="n"); R.plug(); time.sleep(3); a.drain(("Close",),tag="olddrive",quiet=6); warn(); show("olddrive"); a.close(); R.unplug()
@step("root moved, drive formatted")
def _():
    global a
    db2=H/"two.brodalf"; q=Path("C:/work"); (q/"V").mkdir(parents=True)
    for i in range(30): (q/f"V/clip {i}.txt").write_text(f"clip {i}\n"*200)
    L=Drive("Large",mb=3000); cli("new",db2,q,quiet=True); cli("drive",db2,L.root,"Large",quiet=True); cli("backup",db2,"Large","--scan",quiet=True); od=Path("C:/OneDrive"); od.mkdir(); os.rename("C:/work",od/"work"); Path("C:/work").mkdir()
    (od/"work/V/new.txt").write_text("new"); a=A(db2); a.drain(("It is somewhere else","OK","Close"),tag="moved",folder="C:\\OneDrive\\work",quiet=6); warn(); show("moved"); big(); a.drain(("Back up","OK","Close"),tag="mbk",quiet=5); check([L],[od/"work"])
    print(ps(f"Format-Volume -DriveLetter {L.letters[0]} -FileSystem NTFS -NewFileSystemLabel LARGE -Force -Confirm:$false")[:100]); time.sleep(5); a.win.set_focus(); a.drain(("Set it up again","Large","Back up now","OK","Close"),tag="fmt",quiet=8); warn(); show("fmt"); big(); a.drain(("Large","Set it up again","Back up now","OK","Close"),tag="fmt2",quiet=6); show("fmt2"); check([L],[od/"work"]); a.close()
