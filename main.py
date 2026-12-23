"""A drive pulled in the middle of a backup: what the window says until the job ends."""
import os, threading, time
from lab import *
print = __import__("functools").partial(print, flush=True)
src = Path("C:/work/Files"); src.mkdir(parents=True)
for i in range(60): (src / f"clip {i:02d}.bin").write_bytes(os.urandom(1 << 20) * 45)
other = Path("C:/work/More"); 
red, blue = Drive("Red", mb=4000), Drive("Blue", mb=4000)
db = "C:/work/a.brodalf"
cli("new", db, src); cli("scan", db); cli("drive", db, red.root, "Red"); cli("drive", db, blue.root, "Blue")
app = App(db, wait=6)
user32 = ctypes.windll.user32
def text_of(h):
    n = ctypes.create_unicode_buffer(4000); user32.SendMessageTimeoutW(h, 0x0D, 4000, n, 2, 1000, None); return n.value
def snap(tag, shot=True):
    out = []
    for c in app.win.descendants():
        try:
            if c.is_visible() and c.class_name() in ("Edit", "RichEdit20W", "RICHEDIT50W"):
                t = c.window_text() or text_of(c.handle)
                if t.strip(): out.append(f"   {c.control_id()} {c.class_name()}: " + " | ".join(x.strip() for x in t.splitlines() if x.strip())[:260])
        except Exception as e: out.append(repr(e))
    print(f"--- {tag} {time.time()-T0:.1f}s"); print("\n".join(out))
    if shot: app.shot(tag)
T0 = time.time()
print(app.texts())
def tab(n):
    for c in app.win.descendants(class_name="SysTabControl32"):
        if c.is_visible():
            c.select(n); time.sleep(.5); return
def copied(d): 
    try: return sum(1 for p in Path(d.root).rglob("clip*.bin"))
    except OSError: return -1
def go(name, d, view, menu, row):
    tab(view)
    from pywinauto.controls.common_controls import ListViewWrapper
    lv = next(c for c in app.win.descendants(class_name="SysListView32") if c.is_visible())
    lv.set_focus(); app.keys("{HOME}" + "{DOWN}" * row); time.sleep(.5); snap(name + "-before")
    user32.PostMessageW(app.win.handle, 0x111, menu, 0)
    t = time.time()
    while copied(d) < 8 and time.time() - t < 120: time.sleep(.05)
    print("copied", copied(d))
    snap(name + "-running")
    th = threading.Thread(target=lambda: diskpart([f'select vdisk file="{d.vhd}"', "detach vdisk"])); th.start()
    while os.path.exists(d.root): time.sleep(.05)
    print("gone at", time.time() - T0)
    for i in range(18):
        snap(f"{name}-after-{i:02d}"); time.sleep(.4)
    th.join()
    for w in app.dialogs(): print("dialog", app.texts(w))
import re, sys
ids = dict(l.split("=") for l in Path("ids.txt").read_text().split())
go("local", blue, 2, int(ids["ID_M_BACKUP_ALL"]), 0)
time.sleep(25); snap("local-end")
for w in app.dialogs(): print("dialog", app.texts(w))
app.close()
