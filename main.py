import os, json, time
os.environ["BRODALF_AUDIT"] = "1"
os.environ["BRODALF_PASSPHRASE"] = os.environ["BRODALF_NEW_PASSPHRASE"] = "a long passphrase"
from lab import *
W = Path("C:/lab"); S = W / "Docs"; db = W / "my.brodalf"
bad = []
def want(code, *a, has=(), **k):
    c, o = cli(*a, **k)
    if c not in (code if isinstance(code, tuple) else (code,)): bad.append(f"{a}: exit {c}, not {code}")
    if "BRODALF_AUDIT" in o or "not through bd_commit" in o: bad.append(f"{a}: {o[-400:]}")
    for h in has:
        if h not in o: bad.append(f"{a}: lacks {h!r}")
    return o
for d in range(20):
    (S / f"d{d}").mkdir(parents=True, exist_ok=True)
    for i in range(50): (S / f"d{d}" / f"f{i:02}.txt").write_text(f"file {d} {i}")
red, blue = Drive("Red"), Drive("Blue", fs="exfat")
want(0, "new", db, S); want(0, "scan", db)
want(0, "drive", db, red.root, "Red"); want(0, "drive", db, blue.root, "Blue")
want(2, "need", db)
want((0, 2), "backup", db, "Red"); want((0, 2), "backup", db, "Blue")
o1 = want(0, "need", db); want(0, "at-risk", db); want(0, "pending", db); want((0, 2), "status", db); want(0, "sets", db)
# changes: edited, deleted, renamed, encrypted by Windows, held open, a folder that cannot be listed
for i in range(20): (S / "d0" / f"f{i:02}.txt").write_text("edited %d" % i)
for i in range(5): (S / "d1" / f"f{i:02}.txt").unlink()
(S / "d2").rename(S / "renamed")
(S / "d3" / "copy of an edit.txt").write_text("edited 3")
print(ps(f'cipher /e /a "{S}\\d4\\f01.txt"'))
print(ps(f'icacls "{S}\\d5" /deny "Everyone:(RD)"'))
f = open(S / "d6" / "f00.txt", "r+")
import msvcrt; f.write("changed, locked"); f.flush(); msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 100)
want((0, 2), "scan", db)
for c in ("need", "at-risk", "pending"): want(2, c, db)
want(0, "status", db)
for c in ("roots", "sets", "tree", "drives", "largest", "deleted", "changed"): want((0, 2), c, db)
want((0, 2), "search", db, "edit")
blue.unplug()
want((0, 2), "backup", db, "Red"); want((0, 2), "tree", db); want((0, 2), "need", db); want((0, 2), "restore-plan", db)
j = {}
for c in ("need", "at-risk", "status", "sets"):
    try: j[c] = json.loads(cli(c, db, "--json", quiet=True)[1].split("\n", 0)[0])
    except Exception as e: print(c, "json", e)
print({k: (v if not isinstance(v, dict) else {x: v[x] for x in v if "risk" in x or "total" in x or "safe" in x}) for k, v in j.items()})
f.close(); print(ps(f'icacls "{S}\\d5" /remove:d Everyone'))
blue.plug()
want((0, 2), "passphrase", db); want((0, 2), "encrypt-database", db, "on"); want((0, 2), "scan", db); want((0, 2), "backup", db, "--plugged")
want((0, 2), "need", db); want((0, 2), "status", db)
want((0, 2), "restore", db, W / "back")
want((0, 2), "encrypt-database", db, "off")
want(0, "drive-lost", db, "Blue", "lost", "--yes"); want((0, 2), "need", db); want(0, "drive-found", db, "Blue")
(S / "d7" / "f01.txt").write_text("one more edit"); want((0, 2), "scan", db)
app = App(db, wait=8); app.shot("window"); time.sleep(3); app.shot("window2"); print(app.texts()[:6000]); app.close()
print("alive after close:", app.alive(), "code", app.p.poll())
if app.p.poll(): bad.append(f"the window app ended with {app.p.poll()}")
want((0, 2), "need", db)
print("BAD:" if bad else "ALL WELL", *bad, sep="\n")
