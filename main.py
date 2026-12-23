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
    app = App(db, wait=8); app.shot("j0"); 
    try: app.win.menu_select("Tools->Back up to every plugged-in drive")
    except Exception: traceback.print_exc()
    time.sleep(1.5); app.shot("j1-asked"); show(app)
    app.keys("{ENTER}")
    time.sleep(2.5); app.shot("j2-running"); base.unplug(); time.sleep(10); app.shot("j3-away"); show(app)
    time.sleep(20); app.shot("j4-away-later"); show(app)
    base.plug(); time.sleep(10); app.shot("j5-back"); show(app)
    app.keys("{ESC}"); time.sleep(2); app.shot("j6"); show(app)
    app.close(); beside()
    cli("backup", db, "Red"); cli("check", db, "Red")
step("window: the database's disk goes in mid-backup", win_midway)

def damaged():
    p = r"C:\lab\bad.brodalf"; shutil.copy(db, p)
    b = bytearray(Path(p).read_bytes()); b[len(b)//2] ^= 255; b[len(b)//3] ^= 255; Path(p).write_bytes(b)
    cli("status", p); cli("scan", p)
    app = App(p, wait=8); app.shot("d1"); show(app); time.sleep(3); app.shot("d2"); show(app)
    app.p.kill()
step("damaged", damaged)
