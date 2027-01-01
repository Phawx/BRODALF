from ui import *
import datetime, json
files(); cli("new", db, S, P, quiet=True); cli("target", db, "2", quiet=True); cli("scan", db, quiet=True)
red = Drive("Red", fs="ntfs", mb=800); blue = Drive("Blue", fs="exfat", mb=800)
cli("drive", db, red.root, "Red"); cli("drive", db, blue.root, "Blue", "--new")
snaps = []
def snap(): snaps.append((datetime.datetime.now(), {**{"Documents\\"+k: v for k, v in tree(S).items()}, **{"Pictures\\"+k: v for k, v in tree(P).items()}})); time.sleep(62)
G = {}
def start():
    a = G["a"] = UI(db, wait=6); a.idle(); flow(a, "start", ("Not now", "Close")); return a
def bye(): G["a"].esc(); G["a"].close(); time.sleep(1)
BK = ("Back up now", "Back up", "Close", "OK")
def backup(name):
    a = G["a"]; big(a); flow(a, name, BK); print("  left:", [c.window_text() for c in a.win.descendants(class_name="Button") if c.control_id() in (113, 125) and c.is_visible()])
def same(d, want, what):
    g = tree(d); miss = [k for k in want if k not in g]; ext = [k for k in g if k not in want]; dif = [k for k in want if k in g and g[k] != want[k]]
    print(f"  COMPARE {what}: {len(g)} files, missing {miss[:5]}, extra {ext[:5]}, differ {dif[:5]}", "SAME" if not (miss or ext or dif) else "*** NOT THE SAME")
@step
def week1():
    a = start(); backup("w1"); backup("w1b"); a.see("w1-end"); bye(); snap()
@step
def week2():
    blue.unplug(); put(S/"novel.docx", "chapter two"); shutil.rmtree(S/"Taxes"); put(S/"Letters"/"added.txt", "added"); (P/"Holiday"/"IMG_001.jpg").rename(P/"first.jpg")
    a = start(); backup("w2"); a.see("w2-end"); bye(); snap()
@step
def week3():
    put(S/"novel.docx", "chapter three"); (S/"Letters"/"letter 03.txt").unlink(); put(P/"Holiday"/"IMG_002.jpg", b"edited" * 999)
    red.unplug(); blue.plug(); a = start(); backup("w3"); a.see("w3-end"); bye(); snap(); red.plug()
def dest(n): d = W/"back"/n; d.mkdir(parents=True, exist_ok=True); return d
RB = ("To another folder", "Into another folder", "Into a folder", "To a folder", "Restore everything as it was backed up last", "Restore to", "Restore into", "Restore it", "Restore", "Choose another folder", "Close", "OK")
@step
def all_back():
    a = start(); clicktab(a, 6); a.see("resttab", main=True); a.button("Restore everything"); flow(a, "all", RB, folder=dest("all")); a.see("all-end"); same(dest("all"), snaps[-1][1], "everything")
@step
def deleted_folder():
    a = G["a"]; a.esc(); a.menu("Tools->Restore deleted files..."); flow(a, "del", ("Restore all", "Restore selected") + RB, folder=dest("del")); a.see("del-end"); print("  got", sorted(tree(dest("del")))[:20])
@step
def one_file():
    a = G["a"]; a.esc(); clicktab(a, 1); a.keys("^f"); a.keys("novel{ENTER}"); time.sleep(2); a.see("search", main=True)
    for c in a.win.descendants(class_name="SysListView32"):
        if c.is_visible() and c.item_count():
            print("list", c.control_id(), c.item_count(), [x.text() for x in c.items()][:12])
    L = [c for c in a.win.descendants(class_name="SysListView32") if c.is_visible() and c.item_count() and "novel" in c.get_item(0).text()]
    L[0].get_item(0).click_input(); time.sleep(1); a.see("selected"); 
    for c in a.win.descendants(class_name="SysListView32"):
        if c.is_visible() and c.item_count(): print("list", c.control_id(), c.item_count(), [x.text() for x in c.items()][:60])
    clicktab(a, 6); a.button("Restore what is selected"); flow(a, "one", RB, folder=dest("one")); a.see("one-end"); print("  got", {k: (dest("one")/k).read_bytes()[:20] for k in tree(dest("one"))})
@step
def old_version():
    a = G["a"]; a.esc(); clicktab(a, 1); L = [c for c in a.win.descendants(class_name="SysListView32") if c.control_id() == 101 and c.is_visible()][0]
    print([L.get_item(i, 0).text() for i in range(L.item_count())]); L.get_item(L.item_count() - 1, 0).click_input(button="right"); time.sleep(1); a.see("ver-menu"); flow(a, "ver", ("Restore this version",) + RB, folder=dest("ver")); a.see("ver-end"); print("  got", {k: (dest("ver")/k).read_bytes()[:20] for k in tree(dest("ver"))})
@step
def cli_dates():
    bye(); print([str(t) for t, _ in snaps])
    for i, (t, want) in enumerate(snaps):
        w = (t + datetime.timedelta(minutes=1)).strftime("%Y-%m-%d %H:%M"); cli("restore", db, dest(f"d{i}"), "--before", w); same(dest(f"d{i}"), want, f"week {i+1}, {w}")
@step
def new_pc():
    """the old PC is gone: its files and database; only the drives"""
    os.rename(W, "C:/Gone"); W.mkdir(); red.unplug()
    a = G["a"] = UI(None, wait=5); a.see("newpc", main=True); a.menu("File->Recover the database from a backup drive..."); a.idle(); a.see("recover-0")
    G["rec"] = 1
    for i in range(6):
        ds = a.dialogs()
        if not ds: break
        sv = [(w, c) for w in ds for c in w.descendants(class_name="Edit") if c.control_id() in (1001, 1148)]
        if sv: settext(sv[0][1], str(W/"back.brodalf")); [c.click() for c in sv[0][0].descendants(class_name="Button") if c.control_id() == 1]; time.sleep(2)
        elif not a.pick("Recover", "Open it", "Open", "Search", "Look", "Yes", "Not now", "Close", "OK"): break
        a.idle(); a.see(f"recover-{i+1}", main=i > 3)
    a.newlog(); a.see("recovered", main=True)
@step
def new_pc_all():
    a = G["a"]; clicktab(a, 6); a.button("Restore everything"); flow(a, "npall", RB, folder=dest("np")); a.see("npall-end"); same(dest("np"), snaps[-1][1], "new PC, one drive of two"); 
    red.plug(); a.idle(); a.see("np-red"); flow(a, "npred", RB); a.see("np-red-end"); same(dest("np"), snaps[-1][1], "new PC, both")
    bye()
