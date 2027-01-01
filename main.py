from ui import *
files(); cli("new", db, S, P, quiet=True); cli("target", db, "1", quiet=True)
red = Drive("Red", fs="ntfs", mb=800); cli("drive", db, red.root, "Red", quiet=True); cli("backup", db, red.root, "--scan", quiet=True)
one = tree(S)
for t in ("chapter two", "chapter three"): put(S/"novel.docx", t); cli("backup", db, red.root, "--scan", quiet=True)
taxes = tree(S/"Taxes"); shutil.rmtree(S/"Taxes")
G = {}; RB = ("Restore this version", "Put them back where they were", "Put it back", "Restore it", "Restore", "Choose another folder", "Close", "OK")
def dest(n): d = W/"back"/n; d.mkdir(parents=True, exist_ok=True); return d
@step
def old_version():
    a = G["a"] = UI(db, wait=6); a.idle(); clicktab(a, 1); a.keys("^f"); a.keys("novel{ENTER}"); time.sleep(2)
    L = [c for c in a.win.descendants(class_name="SysListView32") if c.is_visible() and c.item_count() and "novel" in c.get_item(0).text()]; L[0].get_item(0).click_input(); time.sleep(1.5); a.see("selected")
    V = [c for c in a.win.descendants(class_name="SysListView32") if c.control_id() == 101 and c.is_visible()][0]; n = V.item_count(); print([x.text() for x in V.items()])
    V.get_item(n - 1, 0).click_input(button="right"); time.sleep(1); flow(a, "ver", RB, folder=dest("ver")); a.see("ver-end"); print("  GOT", {k: (dest("ver")/k).read_bytes()[:20] for k in tree(dest("ver"))})
@step
def deleted_in_place():
    a = G["a"]; a.esc(); a.menu("Tools->Restore deleted files..."); flow(a, "del", ("Restore all",) + RB); a.see("del-end"); print("  PUT BACK SAME:", tree(S/"Taxes") == taxes)
    a.esc(); a.button("Scan now"); a.idle(); a.newlog(); a.see("scan-after"); a.close(); cli("need", db)
