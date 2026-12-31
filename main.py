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
NEW=("Set it up as a backup drive","No, set it up as a new drive","Set up drive","Back up now","OK","Close")
@step("twin again: answer Red, then real Red back")
def _():
    global R,T,a
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); cli("drive",DB,R.root,"Red",quiet=True); cli("backup",DB,"--plugged","--scan",quiet=True); R.unplug()
    a=A(DB); a.drain(("OK",),tag="open"); T=Drive("Twin",mb=1500); time.sleep(4); a.drain(("Set it up as a backup drive","Red","Set up drive","Back up now","Set it up again","OK","Close"),tag="twin",quiet=6); check([T],roots)
    T.unplug(); time.sleep(3); R.plug(); time.sleep(5); a.drain(("OK","Close"),tag="redback",quiet=6); warn(); show("redback"); check([R],roots)
    a.close(); a=A(DB); a.drain(("OK","Close"),tag="reopen",quiet=6); warn(); show("reopen-red-in"); a.keys("^3"); time.sleep(1); a.shot("localbackups"); a.keys("^1")
    big(); time.sleep(1); a.drain(("Z:","Red","Use","Set up","OK","Close"),tag="bigafter",quiet=5); show("bigafter")
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(OK,tag="r1",folder="C:\\r1",quiet=5); show("r1"); same(DOC,"C:/r1/Documents"); same(PIC,"C:/r1/Pictures")
    T.plug(); time.sleep(3); a.drain(("OK","Close"),tag="both",quiet=6); warn(); show("both"); a.close(); R.unplug(); T.unplug()
@step("small drive then large")
def _():
    global a,S,L,db2,q
    db2=H/"two.brodalf"; q=Path("C:/work"); (q/"Videos").mkdir(parents=True)
    for i in range(30): (q/f"Videos/clip {i}.mp4").write_bytes(b"\0\0\0\x18ftypmp42"+random.randbytes(20000000))
    (q/"note.txt").write_text("n"); cli("new",db2,q,quiet=True); a=A(db2); a.drain((),tag="o"); S=Drive("Small",fs="exfat",mb=900); time.sleep(3)
    a.drain(NEW,tag="small",quiet=6); show("small"); check([S],[q]); L=Drive("Large",mb=3000); time.sleep(3); a.drain(NEW,tag="large",quiet=6); show("large"); check([S,L],[q]); 
    S.unplug(); L.unplug(); time.sleep(2)
@step("folder moved elsewhere (OneDrive), window")
def _():
    od=Path("C:/OneDrive"); od.mkdir(); os.rename("C:/work",od/"work"); Path("C:/work").mkdir(); a.win.set_focus(); a.button("Scan now"); a.drain(("Not now","OK","Close"),tag="moved",quiet=5); warn(); show("moved"); L.plug(); time.sleep(3); a.drain((),tag="mvL"); a.snap("mvL",0)
    a.button("Change") if False else None
    a.menu("Tools->Change where a backup root is..."); a.drain(("Choose","OK","Close"),tag="where",folder="C:\\OneDrive\\work",quiet=6); show("where"); a.close(); L.unplug()
@step("drive formatted in Explorer")
def _():
    global a
    a=A(db2); a.drain((),tag="o2"); L.plug(); time.sleep(2); a.drain((),tag="Lin"); print(ps(f"Format-Volume -DriveLetter {L.letters[0]} -FileSystem NTFS -NewFileSystemLabel LARGE -Force -Confirm:$false")); time.sleep(3); a.drain(("Set it up again","Large","Back up now","OK","Close"),tag="fmt",quiet=8); warn(); show("fmt"); big(); a.drain(("Large","Set it up again","Back up now","OK","Close"),tag="fmt2",quiet=6); show("fmt2"); check([L],["C:/OneDrive/work"]); a.close()
@step("new PC, new database instead of recover")
def _():
    global a
    n=Path("C:/newdocs"); n.mkdir(); (n/"hi.txt").write_text("hi"); d3=H/"three.brodalf"; cli("new",d3,n,quiet=True); a=A(d3); a.drain((),tag="n"); R.plug(); time.sleep(3); a.drain(NEW,tag="olddrive",quiet=6); warn(); show("olddrive")
    a.close()
