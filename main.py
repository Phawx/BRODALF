import time, traceback, threading, ctypes, shutil
from lab import *
def step(f):
    try: f()
    except Exception: traceback.print_exc()
S = Path("C:/work/code"); DB = "C:/work/a.brodalf"
def files(n):
    for i in range(n):
        d = S / f"pkg{i//10}"; d.mkdir(parents=True, exist_ok=True); (d / f"__init__{i%10}.py").touch()
files(12000); (S / "readme.txt").write_text("hello")
d1 = Drive("Red"); 
cli("new", DB, S); cli("drive", DB, d1.root, "Red"); cli("backup", DB, d1.root, "--scan")
def t1():
    t = time.time(); r = cli("restore", DB, "C:/back1", quiet=True, timeout=900); print("RESTORE of 12,001 files, 12,000 of them empty:", round(time.time()-t, 1), "s, exit", r[0], r[1][-300:])
step(t1)
def t2():
    D = Path("C:/work2/code")
    for i in range(6000):
        d = D / f"pkg{i//10}"; d.mkdir(parents=True, exist_ok=True); (d / f"__init__{i%10}.py").write_text(str(i))
    d2 = Drive("Blue"); db = "C:/work2/b.brodalf"
    cli("new", db, D, quiet=True); cli("drive", db, d2.root, "Blue", quiet=True); cli("backup", db, d2.root, "--scan", quiet=True)
    t = time.time(); r = cli("restore", db, "C:/back2", quiet=True); print("RESTORE of 6,000 different files:", round(time.time()-t, 1), "s, exit", r[0], r[1][-200:])
    d2.delete()
u = ctypes.windll.user32
def hung(w):
    r = ctypes.c_ulonglong(); t = time.time()
    ok = u.SendMessageTimeoutW(ctypes.c_void_p(w), 0, 0, 0, 0x2, 1000, ctypes.byref(r))
    return not ok
def t3():
    app = App(DB, wait=12); app.shot("1-open"); print(app.menus())
    h = app.win.handle
    threading.Thread(target=lambda: step(lambda: app.menu("Tools->Restore what is selected..."))).start()
    time.sleep(4); app.shot("2-pick")
    for w in app.dialogs(): print(app.texts(w))
    Path('C:/back3').mkdir(exist_ok=True); app.keys("C:\\back3{ENTER}"); time.sleep(1.5); app.shot("3-after-path")
    for w in app.dialogs():
        try: app.button('Choose this folder', w)
        except Exception as e: print(e)
    t = time.time(); was = None; first = None
    # what comes next: maybe a question that the folder is new, or "Select Folder"
    for i in range(400):
        x = hung(h) or bool(u.IsHungAppWindow(ctypes.c_void_p(h)))
        if x != was: print(round(time.time()-t, 1), "s: window", "NOT RESPONDING" if x else "answers", [w.window_text() for w in app.dialogs()] if not x else ""); was = x
        if i in (3, 20, 120, 300): app.shot(f"4-at-{i}")
        if i == 3 and not x:
            app.keys("{ENTER}")
        time.sleep(1)
    app.shot("5-end"); app.close()
step(t3)
