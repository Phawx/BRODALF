from lab import *
import random, traceback, shutil
W=Path("C:/Work"); D=W/"Documents"; DB="C:/Work/my.brodalf"
def dl(a,tag):
    for w in a.dialogs():
        try: print("DIALOG",tag); print(a.texts(w)[:1500])
        except Exception as e: print(e)
def leave_out(a,change,tag):
    a.button("Settings"); time.sleep(1); a.button("What to leave out",a.dialogs()[0]); time.sleep(1)
    w,ed=[(w,c) for w in a.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible() and "*.tmp" in c.window_text()][0]
    ed.set_text(change(ed.window_text())); a.shot(tag+"-list"); a.button("Save and scan",w); time.sleep(1.5)
    for k in range(4):
        d=[x for x in a.dialogs() if x.window_text()=="Settings"]
        if not d: break
        d[0].set_focus(); a.keys("{ESC}"); time.sleep(1)
    print("dialogs left:",[x.window_text() for x in a.dialogs()]); time.sleep(4); a.shot(tag)
def tail(a):
    for c in a.win.descendants(class_name="Edit"):
        if c.control_id()==102: print("\n".join(c.window_text().splitlines()[-9:]))
try:
    D.mkdir(parents=True)
    for i in range(200): p=D/f"letters {i%5}"/f"letter {i}.txt"; p.parent.mkdir(exist_ok=True); p.write_text(f"letter {i}")
    (D/"Drafts").mkdir(); (D/"Drafts"/"chapter 1.txt").write_text("one")
    red=Drive("Red",fs="ntfs",mb=1500); blue=Drive("Blue",fs="exfat",mb=1500)
    cli("new",DB,D,quiet=True); cli("drive",DB,red.root,"Red","--yes",quiet=True); cli("drive",DB,blue.root,"Blue","--yes",quiet=True)
    a=App(DB,wait=8); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(6)
    leave_out(a,lambda t:t.rstrip()+"\r\nDrafts/\r\n","1-drafts-left-out"); tail(a)
    os.rename(D/"Drafts",D/"Book"); (D/"Book"/"chapter 2.txt").write_text("two"); a.win.set_focus(); a.button("Scan now"); time.sleep(4); a.shot("2-renamed"); tail(a)
    leave_out(a,lambda t:t.replace("Drafts/\r\n",""),"3-line-taken-off"); tail(a)
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(7); a.shot("4-backed-up"); tail(a); dl(a,"end")
    for d in (red,blue): print(d.label,"holds chapter 2:",[str(q) for q in Path(d.root).rglob("chapter 2*")])
    a.close(); cli("need",DB); cli("tree",DB)
except Exception: traceback.print_exc()
