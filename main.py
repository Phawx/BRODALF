import sys, os, glob, shutil, time, ctypes, traceback
from ctypes import wintypes
from lab import *
sys.stdout = open(OUT / "log.txt", "w", encoding="utf-8", buffering=1); sys.stderr = sys.stdout
W = "C:\\m1"; os.makedirs(W + "\\Docs")
def put(n, t):
    with open(W + "\\Docs\\" + n, "w") as f: f.write(t)
def flip(root, n):
    p = glob.glob(root + "BRODALF\\*-*\\Docs\\" + n)[0]
    st = os.stat(p)
    with open(p, "r+b") as f:
        c = f.read(1); f.seek(0); f.write(bytes([c[0] ^ 1]))
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
for i in range(1, 61): put("d%d" % i, "document number %d" % i)
k = ctypes.WinDLL("kernel32", use_last_error=True)
k.CreateFileW.restype = wintypes.HANDLE
for fs in ("ntfs", "exfat"):
    print("=====", fs)
    db = "%s\\%s.brodalf" % (W, fs)
    d = Drive(fs.upper() + "1", fs=fs)
    for a in (("new", db, W + "\\Docs"), ("target", db, "1"), ("scan", db), ("drive", db, d.root, "One"), ("backup", db, "One")):
        cli(*a, quiet=True)
    flip(d.root, "d5"); d.unplug(); d.plug()
    # held by somebody else, as another PC's BRODALF holds it
    h = k.CreateFileW(db + ".lock", 0x40000000, 0, None, 4, 0x04000080, None)
    print("lock held:", h)
    for i in range(60):
        rc, out = cli("need", db, quiet=True)
        if "just read" in out: print("try", i, rc, out); break
    k.CloseHandle(wintypes.HANDLE(h))
    os.chmod(db, 0o444)
    for i in range(60):
        rc, out = cli("need", db, quiet=True)
        if "just read" in out: print("read-only: try", i, rc, out); break
    os.chmod(db, 0o666)
    print("exit codes:", *[cli("need", db, quiet=True)[0] for _ in range(40)])
    cli("status", db); cli("tree", db); cli("pending", db); cli("restore-plan", db)
    print("lock file left:", os.path.exists(db + ".lock"), os.listdir(W))
    if fs == "ntfs":
        try:
            shutil.copy(W + "\\Docs\\d1", W + "\\Docs\\letter"); put("thesis", "never backed up"); cli("scan", db)
            for n in ("letter", "thesis", "d5", "d7"): os.remove(W + "\\Docs\\" + n)
            cli("scan", db); cli("deleted", db); cli("restore", db, W + "\\out", "--deleted"); cli("search", db, "letter")
            app = App(db); time.sleep(6); app.shot("main")
            app.menu("View->Deleted files..."); time.sleep(3); app.shot("deleted")
            for w in app.dialogs(): print(app.texts(w))
            app.keys("{ESC}"); time.sleep(1)
            print(app.menus())
            app.menu("View->Drives..."); time.sleep(3); app.shot("drives")
            for w in app.dialogs(): print(app.texts(w))
            app.keys("{ESC}"); time.sleep(1); app.close()
        except Exception: traceback.print_exc()
    for i in range(1, 61): put("d%d" % i, "document number %d" % i)
    d.delete()
print("done")
