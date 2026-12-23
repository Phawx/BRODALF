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

def one():
    cli("new", db, str(src)); beside()
    cli("scan", db); cli("drive", db, red.root, "Red"); cli("backup", db, "Red"); beside()
    t = time.time(); cli("status", db); print("status took %.3f s" % (time.time() - t))
    t = time.time(); cli("option", db, "check_days", "50"); print("option took %.3f s" % (time.time() - t))
    print(sorted(p.name for p in Path(red.root).rglob("*") if p.is_file() and "catalog-r" in p.name or "newest" in p.name))
step("command line", one)

def readers():
    ps_ = [subprocess.Popen([CLI, "status", db], stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for _ in range(6)]
    for p in ps_: o = p.communicate()[0].decode("utf-8", "replace"); print(p.returncode, o.splitlines()[:1])
step("six readers at once", readers)

def ro():
    # the file set read-only: reads work, changes are refused
    subprocess.run(["attrib", "+R", db]); cli("status", db); cli("option", db, "check_days", "60"); subprocess.run(["attrib", "-R", db]); cli("option", db, "check_days", "60")
step("read-only file", ro)

def window():
    app = App(db, wait=6); app.shot("w1-open"); beside()
    cli("status", db)
    cli("option", db, "check_days", "61")
    base.unplug(); time.sleep(8); app.shot("w2-base-away")
    for w in app.dialogs(): print(app.texts(w))
    try: app.keys("{F5}")
    except Exception: traceback.print_exc()
    time.sleep(6); app.shot("w3-after-f5")
    for w in app.dialogs(): print(app.texts(w))
    base.plug(); time.sleep(8); app.shot("w4-base-back")
    for w in app.dialogs(): print(app.texts(w))
    try: app.keys("{ENTER}")
    except Exception: traceback.print_exc()
    time.sleep(6); app.shot("w5-after-enter")
    for w in app.dialogs(): print(app.texts(w))
    app.close(); beside(); cli("status", db)
step("window, the database's disk goes and comes back", window)

def kill():
    app = App(db, wait=6); app.p.kill(); app.p.wait(); time.sleep(1); beside(); cli("status", db); beside(); cli("option", db, "check_days", "62"); beside()
step("window killed", kill)

def enc():
    e = {"BRODALF_NEW_PASSPHRASE": "correct horse battery", "BRODALF_PASSPHRASE": "correct horse battery"}
    cli("passphrase", db, env=e); cli("encrypt-database", db, "on", env=e); beside()
    cli("status", db, env=e); cli("status", db, env={"BRODALF_PASSPHRASE": "wrong one here"})
    app = App(db, wait=6); app.shot("e1-asks")
    for w in app.dialogs(): print(app.texts(w))
    app.keys("correct horse battery{ENTER}"); time.sleep(6); app.shot("e2-open")
    base.unplug(); time.sleep(8); app.shot("e3-away"); base.plug(); time.sleep(8); app.shot("e4-back")
    for w in app.dialogs(): print(app.texts(w))
    app.keys("{ENTER}"); time.sleep(5); app.shot("e5")
    app.close(); beside(); cli("status", db, env=e)
    cli("encrypt-database", db, "off", env=e); beside(); cli("status", db)
step("encrypted", enc)

def recover():
    cli("backup", db, "Red", "--scan"); cli("recover", red.root, r"C:\lab\rec.brodalf"); cli("status", r"C:\lab\rec.brodalf")
    shutil.copy(db, r"C:\lab\old.brodalf"); Path(r"C:\lab\not.brodalf").write_bytes(b"BRODALF1" + b"\0" * 5000); cli("status", r"C:\lab\not.brodalf")
    b = bytearray(Path(r"C:\lab\old.brodalf").read_bytes()); b[len(b)//2] ^= 255; b[len(b)//3] ^= 255; Path(r"C:\lab\old.brodalf").write_bytes(b)
    cli("status", r"C:\lab\old.brodalf"); cli("export", r"C:\lab\old.brodalf", r"C:\lab\x.csv")
    app = App(r"C:\lab\old.brodalf", wait=8); app.shot("d1-damaged")
    for w in app.dialogs(): print(app.texts(w))
    app.close()
step("recover, damaged, not a database", recover)
