import os, shutil, time, threading, subprocess
from pathlib import Path
from lab import *

W = Path("C:/story"); W.mkdir(exist_ok=True)
D = W / "pc" / "Docs"; D.mkdir(parents=True)
def put(p, t, days):
    p.parent.mkdir(parents=True, exist_ok=True); p.write_text(t); s = time.time() - days * 86400; os.utime(p, (s, s))
def show(n=D):
    for p in sorted(n.rglob("*")):
        if p.is_file(): print("   ", p.relative_to(n), "|", p.read_text(errors="replace")[:60] if p.stat().st_size < 500 else p.stat().st_size)
def swap(frm, to):  # the other PC's folder comes to the same place
    os.rename(W / "pc", W / frm); os.rename(W / to, W / "pc")

for i in range(12): put(D / f"note{i}.txt", f"note {i}", 40)
put(D / "report.txt", "report, first", 40); put(D / "plan.txt", "the plan", 40); put(D / "old.txt", "old", 40)
red = Drive("Red")
A, B = W / "a.brodalf", W / "b.brodalf"
P = {"BRODALF_PASSPHRASE": "their passphrase 1", "BRODALF_NEW_PASSPHRASE": "their passphrase 1"}
cli("new", A, D); cli("drive", A, red.root, "Red"); cli("scan", A); cli("backup", A, "Red")
cli("recover", red.root, B)
put(D / "report.txt", "report, theirs", 3); put(D / "new.txt", "new", 3)
cli("passphrase", B, env=P); cli("encrypt-database", B, "on", env=P); cli("backup", B, "Red", "--scan", env=P)
app = App(str(A), wait=6)
def dlg(wait=25):
    for _ in range(wait * 2):
        d = [w for w in app.dialogs() if w.window_text()]
        if d: time.sleep(.5); return d[0]
        time.sleep(.5)
    return None
def step(name, press=None):
    d = dlg()
    app.shot(name)
    if not d: print(name, ": no dialog"); return
    try: print(name, app.texts(d))
    except Exception as e: print("texts", e)
    try:
        for t in app.uia(d).descendants(control_type="Text"): print("  UIA", repr(t.window_text()))
    except Exception as e: print("uia", e)
    if press:
        try: app.button(press, d)
        except Exception as e: print("PRESS", e)
        time.sleep(1)
def type_in(t):
    d = dlg()
    e = [c for c in d.descendants(class_name="Edit") if c.is_visible()][0]
    e.set_edit_text(t); app.button("OK", d) if any(c.window_text().replace("&", "") == "OK" for c in d.descendants(class_name="Button")) else app.keys("{ENTER}")
    time.sleep(3)
try:
    step("1-offer", "Bring in what"); time.sleep(3)
    step("2-pass"); type_in("not the one")
    step("3-wrong"); type_in("their passphrase 1")
    time.sleep(6); app.shot("4-in"); print(app.texts())
    for w in app.dialogs(): print(app.texts(w))
finally:
    app.close()
cli("status", A, env=P); cli("take-in", A, "Red", env=P); cli("status", A)
