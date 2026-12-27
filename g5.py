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
def boxes(a,tag):
    for w in a.dialogs():
        if w.class_name()=="#32770":
            print("BOX",tag); print(a.texts(w)[:1500])
def files_tab(a,tag):
    a.keys("{ESC}"); a.win.set_focus()
    tabs=[c for c in a.win.descendants(class_name="SysTabControl32") if c.is_visible()]
    for t in tabs:
        try:
            names=[t.get_tab_text(i) for i in range(t.tab_count())]; print("tabs",names)
            for i,n in enumerate(names):
                if n.replace("&","").startswith("Files"): t.select(i); time.sleep(1.5)
        except Exception as e: print("tab",e)
    a.shot(tag)
    for l in [c for c in a.win.descendants(class_name="SysListView32") if c.is_visible()]:
        try:
            for i in range(min(l.item_count(),12)): print("  ROW",[l.get_item(i,k).text() for k in range(l.column_count())])
            for i in range(l.item_count()):
                if l.get_item(i).text() in ("Book","Novel","Drafts","Ideas"): l.get_item(i).select(); time.sleep(1); a.shot(tag+"-picked"); break
        except Exception as e: print("list",e)
def more(a):
    # the person's own list holds a line that names the folder too: it stays left out and it is said
    files_tab(a,"5-files-book-back")
    leave_out(a,lambda t:t.rstrip()+"\r\nBook/\r\nIdeas/\r\n","6-book-and-ideas-out"); tail(a); files_tab(a,"7-files-left-out")
    os.rename(D/"Book",D/"Novel"); a.win.set_focus(); a.button("Scan now"); time.sleep(4); files_tab(a,"8-files-renamed-novel"); tail(a)
    a.close(); cli("skip",DB,"--root","Documents","--add","No*/"); 
    b=App(DB,wait=6); b.button("Settings"); time.sleep(1); b.button("What to leave out",b.dialogs()[0]); time.sleep(1)
    w,ed=[(w,c) for w in b.dialogs() for c in w.descendants(class_name="Edit") if c.is_visible() and "*.tmp" in c.window_text()][0]
    ed.set_text(ed.window_text().replace("Book/\r\n","")); 
    import threading; threading.Thread(target=lambda: b.button("Save and scan",w),daemon=True).start(); time.sleep(4); b.shot("9-still-left-out"); boxes(b,"still")
    for k in range(5): b.keys("{ESC}"); time.sleep(1)
    time.sleep(3); tail(b); files_tab(b,"10-files-still")
    b.close(); a.close=lambda: None
def tail(a):
    for c in a.win.descendants(class_name="Edit"):
        if c.control_id()==102: print("\n".join(c.window_text().splitlines()[-9:]))
try:
    shutil.rmtree(W,ignore_errors=True); D.mkdir(parents=True)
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
    more(a)
    a.close(); cli("need",DB); cli("tree",DB); cli("skip",DB);
except Exception: traceback.print_exc()
