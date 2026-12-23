import os, sys, time, traceback, shutil, subprocess
from pathlib import Path
from lab import *

def step(name, f):
    print("\n==== " + name)
    try: return f()
    except Exception: traceback.print_exc()

base = Drive("Base", mb=600); red = Drive("Red", mb=1200)
src = Path("C:/lab/files"); src.mkdir(parents=True, exist_ok=True)
for i in range(300): (src / f"f{i:03}.txt").write_text(f"file {i}\n" * 20)
db = base.root + "my.brodalf"

def beside(): print("beside the database:", [(p.name, p.stat().st_size) for p in Path(base.root).iterdir() if p.is_file()])
def show(app):
    for w in app.dialogs(): print("\n".join(l for l in app.texts(w).splitlines() if "Sink" not in l and "DirectUI" not in l))

def one():
    cli("new", db, str(src), quiet=True); cli("scan", db, quiet=True); cli("drive", db, red.root, "Red", quiet=True); cli("backup", db, "Red"); beside()
step("command line", one)

def window():
    app = App(db, wait=6)
    base.unplug(); time.sleep(6); app.shot("w1-away"); show(app)
    base.plug(); time.sleep(8); app.shot("w2-back-by-itself"); show(app)
    app.keys("{ESC}"); time.sleep(1); app.shot("w3"); show(app)
    app.close(); beside()
step("window, the disk goes and comes back", window)

def damaged():
    p = r"C:\lab\bad.brodalf"; shutil.copy(db, p)
    b = bytearray(Path(p).read_bytes()); b[len(b)//2] ^= 255; b[len(b)//3] ^= 255; Path(p).write_bytes(b)
    cli("status", p); cli("scan", p)
    app = App(p, wait=8); app.shot("d1"); show(app); time.sleep(3); app.shot("d2"); show(app)
    app.p.kill()
step("damaged", damaged)

def recovered():
    cli("recover", red.root, r"C:\lab\rec.brodalf"); cli("status", r"C:\lab\rec.brodalf")
step("recovered", recovered)

def cuts():
    here = Path(__file__).resolve().parent / "crash"
    d = Drive("Cut", mb=700); f = Drive("Fat", fs="exfat", mb=700)
    for fs, dr in (("ntfs", d), ("exfat", f)):
        cmd = [sys.executable, str(here / "power_cut_win.py"), "--cli", CLI, "--dll", str(here / "crashfs_win.dll"), "--launcher", str(here / "crashfs_win_run.exe"),
               "--pc-root", r"C:\lab\pcw-" + fs, "--drive-root", dr.root, "--fs", fs, "--points", "4", "--barriers", "6", "--seeds", "1", "--jobs", "4"]
        t = time.time(); r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1500)
        o = r.stdout.decode("utf-8", "replace"); print(o[-9000:]); print("exit", r.returncode, "%.0f s" % (time.time() - t))
step("power cuts", cuts)
