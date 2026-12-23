import os, sys, time, traceback, shutil, subprocess, threading
from pathlib import Path
from lab import *

def step(name, f):
    print("\n==== " + name)
    try: return f()
    except Exception: traceback.print_exc()

base = Drive("Base", mb=600); red = Drive("Red", mb=9000)
src = Path("C:/lab/files"); src.mkdir(parents=True, exist_ok=True)
for i in range(3000): (src / f"f{i:04}.txt").write_text(f"file {i}\n" * 20)
for i in range(60): (src / f"m{i:02}.bin").write_bytes(os.urandom(1 << 20) * 24)
db = base.root + "my.brodalf"
def beside(): print("beside the database:", [(p.name, p.stat().st_size) for p in Path(base.root).iterdir() if p.is_file()])
def show(app):
    for w in app.dialogs(): print("\n".join(l for l in app.texts(w).splitlines() if "Sink" not in l and "DirectUI" not in l))

def one():
    cli("new", db, str(src), quiet=True); cli("scan", db); cli("drive", db, red.root, "Red", quiet=True); beside()
step("made", one)

def cli_midway():
    p = subprocess.Popen([CLI, "backup", db, "Red"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    time.sleep(2.5); base.unplug(); print("unplugged while running:", p.poll())
    print(p.communicate(timeout=300)[0].decode("utf-8", "replace")[-2500:]); print("exit", p.returncode)
    cli("status", db); base.plug(); beside(); cli("status", db, "Red")
step("command line: the database's disk goes in mid-backup", cli_midway)

def win_midway():
    app = App(db, wait=8); app.shot("j0"); print(app.menus())
    app.button("Back up"); time.sleep(1.5); app.shot("j1-asked"); show(app)
    for w in app.dialogs():
        for t in ("Back up", "Start", "Yes", "OK"):
            try: app.button(t, w); break
            except Exception: pass
        break
    time.sleep(2.5); app.shot("j2-running"); base.unplug(); time.sleep(10); app.shot("j3-away"); show(app)
    time.sleep(20); app.shot("j4-away-later"); show(app)
    base.plug(); time.sleep(10); app.shot("j5-back"); show(app)
    app.keys("{ESC}"); time.sleep(2); app.shot("j6"); show(app)
    app.close(); beside()
    cli("backup", db, "Red"); cli("check", db, "Red")
step("window: the database's disk goes in mid-backup", win_midway)

def full():
    # fill the database's disk, then back up a changed file
    for i in range(0, 3000, 3): (src / f"f{i:04}.txt").write_text(f"changed {i}\n" * 30)
    cli("scan", db)
    free = shutil.disk_usage(base.root).free
    with open(base.root + "filler.bin", "wb") as f:
        left = free - 40000
        while left > 0: n = min(left, 1 << 20); f.write(b"x" * n); left -= n
    print("free", shutil.disk_usage(base.root).free)
    cli("backup", db, "Red"); cli("option", db, "check_days", "33"); beside()
    app = App(db, wait=8); app.shot("f1-full"); show(app); app.close()
    os.remove(base.root + "filler.bin"); cli("backup", db, "Red"); cli("check", db, "Red"); beside()
step("the database's disk is full", full)
