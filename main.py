"""A drive in doubt (an older image of it put back): what the details say beside the headline."""
import shutil, time
from lab import *
src = Path("C:/work/Files/dir"); src.mkdir(parents=True)
for i in range(13): (src / f"file {i:02d}.txt").write_text("x" * (1000 + i))
blue = Drive("Blue")
db = "C:/work/a.brodalf"
cli("new", db, src.parent); cli("scan", db); cli("drive", db, blue.root, "Blue"); cli("backup", db, "Blue")
blue.unplug(); shutil.copyfile(blue.vhd, "C:/lab-vhd/old.vhdx"); blue.plug()
for i in range(13): (src / f"file {i:02d}.txt").write_text("y" * (2000 + i))
cli("scan", db); cli("backup", db, "Blue")
blue.unplug(); shutil.copyfile("C:/lab-vhd/old.vhdx", blue.vhd); blue.plug()
for i in range(13): (src / f"file {i:02d}.txt").write_text("z" * (3000 + i))
cli("scan", db); cli("backup", db, "Blue"); cli("status", db); cli("roots", db); cli("at-risk", db)
app = App(db, wait=8)
app.shot("root")
for w in app.dialogs():
    print(app.texts(w))
app.keys("{ESC}"); time.sleep(1)
def detail(tag):
    for c in app.win.descendants(class_name="SysListView32"):
        if c.is_visible():
            for i in range(c.item_count()): print(tag, "|", c.item(i, 0).text(), "|", c.item(i, 1).text())
    app.shot(tag)
tree = next(c for c in app.win.descendants(class_name="SysTreeView32") if c.is_visible())
r = tree.roots()[0]; r.select(); time.sleep(1); detail("root-selected")
r.expand(); time.sleep(1)
r.children()[0].select(); time.sleep(1); detail("folder-selected")
r.children()[0].expand(); time.sleep(1)
k = r.children()[0].children()
if k: k[0].select(); time.sleep(1); detail("file-selected")
app.close()
