import os, shutil, subprocess, sys, time, threading
from pathlib import Path
from lab import *
bad = []
def check(ok, what):
    print(("ok   " if ok else "BAD  ") + what)
    if not ok: bad.append(what)
def put(p, t):
    p = Path(p); p.parent.mkdir(parents=True, exist_ok=True)
    if p.exists(): os.chmod(p, 0o666)
    p.write_text(t)
def tree(r):
    return {str(p.relative_to(r)).replace("\\", "/"): p.read_text() for p in Path(r).rglob("*") if p.is_file() and "System Volume" not in str(p) and "$" not in str(p)}

def new_pc(tag, fs, red, blue):
    red_was = True
    src = Path("C:/lab") / tag / "R"
    for i in range(12): put(src / f"f{i:03d}.txt", f"contents of {i}")
    put(src / "x.txt", "a file")
    db = str(src.parent / "a.brodalf")
    cli("new", db, src); cli("drive", db, red.root, "Red" + tag); cli("drive", db, blue.root, "Blue" + tag)
    cli("backup", db, red.root, blue.root, "--scan", quiet=True)
    old = tree(src)
    red.unplug()
    for i in range(3): put(src / f"f{i:03d}.txt", f"newest contents of {i}, longer")
    (src / "x.txt").unlink(); put(src / "x.txt/in/y.txt", "a folder now")
    put(src / "sub/deep/n.txt", "made later")
    cli("backup", db, blue.root, "--scan", quiet=True)
    full = tree(src)
    home = Drive("H" + tag, fs=fs)
    h = Path(home.root) / "Home"
    for k, v in old.items(): put(h / k, v)
    os.chmod(h / "f001.txt", 0o444)
    db2 = str(src.parent / "b.brodalf")
    shutil.rmtree(src)
    cli("recover", blue.root, db2)
    cli("root-move", db2, "R", h)
    cli("scan", db2)
    red.plug()
    return db2, h, full, home

for tag, fs in (("n", "ntfs"), ("e", "exfat"), ("f", "fat32")):
    print("=====", tag, fs)
    red, blue = Drive("Red" + tag), Drive("Blue" + tag)
    db, h, full, home = new_pc(tag, fs, red, blue)
    f = open(h / "f000.txt", "a")          # open in another program
    rc, o = cli("catch-up", db)
    check(rc == 2 and "is open in another program" in o, f"{fs}: a file open elsewhere is left")
    f.write(", more work"); f.close()
    check((h / "f000.txt").read_text() == "contents of 0, more work", f"{fs}: what was written to it is there")
    put(h / "f000.txt", "contents of 0")
    rc, o = cli("scan", db)
    rc, o = cli("catch-up", db)
    t = tree(h)
    check(t == full, f"{fs}: all up to date: {sorted(set(t.items()) ^ set(full.items()))}")
    rc, o = cli("scan", db)
    check(" 0 changed" in o and "not brought up to date" not in o, f"{fs}: the scan after")
    if fs != "ntfs": continue
    # The disk restored to is unplugged in the middle.
    many = Path("C:/lab") / tag / "M"
    for i in range(3000): put(many / f"d{i%50}" / f"m{i}.txt", f"{i} " * 3000)
    dbm = str(many.parent / "m.brodalf")
    cli("new", dbm, many, quiet=True); cli("target", dbm, "1", "1", quiet=True); cli("drive", dbm, blue.root, "Many" + tag, quiet=True); cli("backup", dbm, blue.root, "--scan", quiet=True)
    out = Path(home.root) / "out"
    p = subprocess.Popen([CLI, "restore", dbm, str(out)], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    t0 = time.time()
    while p.poll() is None and time.time() - t0 < 60 and not out.exists(): time.sleep(.01)
    time.sleep(.2)
    busy = p.poll() is None
    try: home.unplug()
    except Exception as e: print("unplug:", e)
    o = p.communicate(timeout=300)[0].decode("utf-8", "replace"); print("busy", busy, "exit", p.returncode, o[-600:])
    check(not busy or p.returncode == 1 and "was unplugged" in o, f"{fs}: the restore stops when its disk goes")
    home.plug()
    rc, o = cli("restore", dbm, out)
    check(rc == 0 and len(tree(out)) == 3000, f"{fs}: and goes on")

print("===== window")
red, blue = Drive("Redw"), Drive("Bluew")
db, h, full, home = new_pc("w", "ntfs", red, blue)
red.unplug()
app = App(db); time.sleep(4); app.shot("w1")
for b in ("Bring them up to date", "Bring"):
    try: app.button(b); break
    except Exception as e: print("button", b, e)
time.sleep(2); app.shot("w2")
app.keys("{ENTER}"); time.sleep(5); app.shot("w3")
for w in app.dialogs():
    print(app.texts(w))
t = tree(h); print("window:", sorted(set(t.items()) ^ set(full.items())))
app.close()
print("BAD:", bad) if bad else print("ALL OK")
