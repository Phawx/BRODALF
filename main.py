from lab import *
import subprocess, sys, shutil
print(shutil.disk_usage("C:/"), flush=True)
if os.path.exists("D:/"): print("D", shutil.disk_usage("D:/"), flush=True)
ds = [Drive(n, mb=6000) for n in ("Red", "Blue", "Green")]
a = [sys.executable, "-u", str(HERE / "bench_cmds.py"), CLI, "C:/bench", "--label", "real Windows (GitHub runner), drives on virtual disks",
     "--json", str(OUT / "bench.json"), "--limit", "400", "--files", "20000"]
for d in ds: a += ["--drive", d.root]
p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for l in p.stdout: sys.stdout.write(l.decode("utf-8", "replace")); sys.stdout.flush()
print("exit", p.wait())
# The window on a database of 20,000 files: the tree, a folder deep in it, one drive away.
import time
db = Path("C:/bench/20000/w.brodalf"); src = Path("C:/bench/20000/Files2")
cli("new", db, src); cli("scan", db); cli("drive", db, ds[0].root + "w", "Red one") if False else None
os.makedirs(ds[0].root + "w", exist_ok=True); os.makedirs(ds[1].root + "w", exist_ok=True)
cli("drive", db, ds[0].root + "w", "Red one"); cli("drive", db, ds[1].root + "w", "Blue one")
cli("backup", db, "Red one"); cli("backup", db, "Blue one")
(src / "new here.txt").write_text("new"); (src / "d000" / "s01" / "file000101.txt").write_text("changed later"); cli("scan", db)
os.remove(src / "d001" / "s00" / "file010000.txt"); cli("scan", db)
t = time.time(); app = App(db, wait=8); app.shot("1-open"); print("alive", app.alive())
import pywinauto
tree = [c for c in app.win.descendants(class_name="SysTreeView32") if c.is_visible()]
print("trees", len(tree))
if tree:
    tv = tree[0]
    r = tv.tree_root() if hasattr(tv, "tree_root") else tv.roots()[0]
    for it in tv.roots():
        print("root", it.text())
        try:
            it.expand(); time.sleep(1)
            for c in it.children()[:12]: print("  ", c.text())
        except Exception as e: print(e)
    try:
        d = tv.roots()[0].children()[0]; t = time.time(); d.click(); time.sleep(1.5); app.shot("2-folder"); d.expand(); time.sleep(1); app.shot("3-expanded")
        s = d.children()[1]; s.click(); time.sleep(1.5); app.shot("4-deep")
    except Exception as e: print("click", e)
print("alive", app.alive()); app.close()
