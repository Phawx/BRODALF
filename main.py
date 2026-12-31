from w import *
import threading
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
YES=("Back up now","Back up these changes","Continue","Restore","OK","Yes","Close")
def bigbutton():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text()); return c
@step("setup by cli")
def _():
    global R,B
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); B=Drive("Blue",fs="exfat",mb=1900)
    for d in(R,B): cli("drive",DB,d.root,d.label,quiet=True)
    cli("backup",DB,"--plugged","--scan"); R.unplug(); B.unplug(); days(14)
    for i in range(120): 
        p=PIC/f"Phone/B{i}.jpg"; p.parent.mkdir(exist_ok=True); p.write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(4000000))
    (DOC/"Letters/doc 000.txt").write_text("edited letter\n"*50)
@step("open, plug Red, big button, pull cable")
def _():
    global a
    a=A(DB); a.drain(("OK",),tag="open"); a.snap("open",0); a.head()
    R.plug(); a.drain((),tag="red",quiet=5); a.snap("red",0); a.head()
    b=bigbutton(); b.click(); time.sleep(2.0); a.shot("pull-before"); R.unplug(); time.sleep(3); a.drain(("OK","Close"),tag="pulled",quiet=5); a.snap("pulled",0); a.head()
    R.plug(); time.sleep(3); a.drain(("OK","Close"),tag="replug",quiet=5); a.snap("replug",0); a.head(); check([R],roots)
    b=bigbutton(); b.click(); a.drain(("Back up","OK","Close"),tag="again",quiet=5); a.snap("again",0); a.head(); check([R],roots)
@step("close window during backup")
def _():
    B.plug(); a.drain((),tag="blue",quiet=5); a.snap("blue",0); a.head()
    b=bigbutton(); b.click(); time.sleep(2); a.win.post_message(0x10); time.sleep(1.5); ds=a.tops()
    for w in ds: print("CLOSE DLG",a.text(w))
    a.shot("close-in-backup"); 
    if ds: a.drain(("Stop","Close","Yes","OK"),tag="closing",quiet=4)
    time.sleep(3); print("alive",a.alive())
@step("reopen")
def _():
    global a
    if a.alive(): a.close()
    a=A(DB); a.drain(("OK",),tag="reopen",quiet=5); a.snap("reopen",0); a.head(); b=bigbutton(); b.click(); a.drain(("Back up","OK","Close"),tag="bk2",quiet=5); a.snap("bk2",0); a.head(); check([R,B],roots)
@step("tidy: delete old folder, move another, tag photos")
def _():
    days(7); shutil.copytree(DOC/"Work",Path("C:/keepwork")); shutil.rmtree(DOC/"Work"); 
    for i in range(0,60): 
        for d in("Holiday 2023","Birthday"):
            p=PIC/d/f"IMG_{i:04d}.jpg"
            if p.exists(): b=bytearray(p.read_bytes()); b[40:46]=b"TAGGED"; p.write_bytes(b)
    a.win.set_focus(); a.button("Scan now"); a.drain((),tag="tidyscan",quiet=5); a.snap("tidyscan",0); a.head()
    b=bigbutton(); b.click(); a.drain(("Show the changed files","Back up these changes","Back up anyway","OK","Close"),tag="tidybk",quiet=5); a.snap("tidybk",0); a.head(); check([R,B],roots)
@step("restore everything / deleted")
def _():
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(("Restore them as they are","Restore everything","Restore","Continue","Yes","OK","Close"),tag="resall",folder="C:\\back",quiet=5); a.snap("resall",0); same(DOC,"C:/back/Documents","Documents"); same(PIC,"C:/back/Pictures","Pictures")
    a.button("Restore deleted files"); a.drain(("Restore all","Restore","Continue","Yes","OK","Close"),tag="resdel",folder="C:\\backdel",quiet=5); a.snap("resdel",0); print(len(tree("C:/backdel")),list(tree("C:/backdel"))[:3]); same("C:/keepwork","C:/backdel/Documents/Work"); same("C:/keepwork","C:/backdel/Work")
@step("new PC")
def _():
    global a
    a.close(); DB2=Path("C:/oldpc"); DB2.mkdir(); shutil.move(str(DB),str(DB2)); shutil.copytree(DOC,DB2/"Documents",ignore=lambda d,f:[x for x in f if x.startswith("My ")]); shutil.copytree(PIC,DB2/"Pictures")
    for d in("Letters","Taxes","School"): shutil.rmtree(DOC/d)
    for d in PIC.iterdir():
        if d.is_dir() and not d.is_symlink(): shutil.rmtree(d,ignore_errors=True)
    try: (H/"AppData/Local/BRODALF/last-database.txt").unlink()
    except Exception as e: print(e)
    a=A(None); a.shot("np0"); print([a.text(w) for w in a.tops()]); a.menu("File->Recover the database from a backup drive..."); a.drain(("Recover","Use","Save","Restore","OK","Close"),tag="recover",quiet=6); a.snap("recovered",0); a.head()
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(("Restore them as they are","Restore","Continue","Yes","OK","Close"),tag="npres",folder=None,quiet=6); a.snap("npres",0); a.head()
    same(DB2/"Documents",DOC,"newpc Documents"); same(DB2/"Pictures",PIC,"newpc Pictures"); a.close()
