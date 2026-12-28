"""Real volumes: a drive set up in a folder, and another disk that looks like it."""
import os, sys
from lab import *
bad = 0
def want(ok, what):
    global bad
    print("ok  " if ok else "BAD ", what); bad += not ok
os.makedirs(r"C:\real\Docs", exist_ok=True)
for i in range(5): open(r"C:\real\Docs\f%d.txt" % i, "w").write("file %d\n" % i)
db = r"C:\real\my.brodalf"
cli("new", db, r"C:\real\Docs"); cli("option", db, "reserve_mb", "0"); cli("target", db, "1")
red = Drive("Red", mb=1200)
at = red.root + "Backups"; os.makedirs(at)
want(cli("drive", db, at, "Red")[0] == 0, "Red set up in a folder")
want(cli("backup", db, "Red", "--scan")[0] == 0, "backed up")
want(cli("need", db)[0] == 0, "Red counts")
red.unplug()
blue = Drive("Blue", mb=1200)
print("the other disk is at", blue.root)
code, out = cli("need", db)
want(code == 2 and "may be drive \"Red\"" in out, "a disk that looks like Red: Red does not count")
code, out = cli("drive", db, blue.root, "Blue")
want(code != 0 and '"Red"' in out and "new drive" in out and "nothing was set up" in out, "asked whether it is Red")
want(cli("drive", db, blue.root, "Blue", "--new")[0] == 0, "a new drive")
want(cli("need", db)[0] == 0, "Red counts again")
blue.unplug()
want(cli("need", db)[0] == 0, "and with that drive unplugged")
red.plug(); print("Red is back at", red.roots)
code, out = cli("drives", db); want("Red" in out and "wiped" not in out, "and plugged in")
# Emptied: said, and set up again as it is said.
red.unplug(); red.plug()
import shutil; shutil.rmtree(at)
code, out = cli("need", db)
want(code == 2 and "--wiped" in out and "Backups" in out, "its folder deleted")
want(cli("drive", db, at, "--wiped", "Red", "--yes")[0] == 0, "set up again as it says, the folder made again")
want(cli("backup", db, "Red")[0] == 0 and cli("need", db)[0] == 0, "and backed up to")
red.delete(); blue.delete()
print("real volumes:", bad, "wrong"); sys.exit(bad != 0)
