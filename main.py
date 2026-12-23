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
red, blue = Drive("Red"), Drive("Blue")
A, B = W / "a.brodalf", W / "b.brodalf"
cli("new", A, D); cli("drive", A, red.root, "Red"); cli("drive", A, blue.root, "Blue"); cli("scan", A); cli("backup", A, "Red", "Blue")
# a second PC
cli("recover", red.root, B); shutil.copytree(W / "pc", W / "pcB", copy_function=shutil.copy2)
# PC A works on, and backs up to Red
put(D / "report.txt", "report, worked on at A", 5); put(D / "note1.txt", "note 1, newer from A", 5); put(D / "fromA.txt", "new from A", 5)
os.rename(D / "plan.txt", D / "plan 2026.txt"); os.remove(D / "old.txt")
cli("scan", A); cli("backup", A, "Red")
swap("pcA", "pcB")
# PC B works on, and backs up to Blue
red.unplug()
put(D / "report.txt", "report, worked on at B", 3); put(D / "fromB.txt", "new from B", 3)
cli("scan", B); cli("backup", B, "Blue")

app = App(str(B), wait=6)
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
try:
    app.shot("1-open"); print(app.texts())
    step("2-blue", "Bring in what"); time.sleep(5); app.shot("2-blue-in")
    red.plug()
    step("3-red", "Not now")
    time.sleep(3); app.shot("3-not-now")
    for t in ("1 warning", "2 warnings"):
        try: app.button(t)
        except Exception as e: print(e)
    time.sleep(1); app.shot("3-warnings"); print(app.texts())
    try: app.button("Bring in what this drive knows")
    except Exception as e: print(e)
    time.sleep(6)
    step("4-brought-in", "Put the other version beside")
    time.sleep(6); app.shot("5-beside"); print(app.texts()); show()
    d = dlg(4)
    if d: step("6-again", "Bring them up to date")
    else:
        try: app.button("Bring them up to date")
        except Exception as e: print(e)
        step("6-again", "Bring them up to date")
    time.sleep(6); app.shot("7-done"); print(app.texts()); show()
    d = dlg(3)
    if d: step("8-more", "They are right")
    time.sleep(3); app.shot("9-end")
finally:
    app.close()
cli("versions", B, D / "report.txt"); cli("status", B); cli("scan", B); cli("backup", B, "Red", "Blue")
app = App(str(B), wait=8); app.shot("10-reopened"); print([ (w.window_text()) for w in app.dialogs()]); app.close()

# the lost PC's database, plugged both: takes the other's in on the command line
swap("pcB", "pcA")
cli("take-in", A, blue.root); cli("take-in", A, blue.root); cli("catch-up", A); cli("scan", A); cli("take-in", A, red.root); show()
# a clone made a drive of its own is no other database (c2-3)
cl = Drive("Clone"); shutil.copytree(red.root + "BRODALF", cl.root + "BRODALF"); red.unplug()
cli("drive", A, cl.root, "Red 2", "--new"); cli("check", A, "Red 2"); red.plug(); cli("drives", A); cli("status", A); cl.unplug()

# a drive pulled while files are brought up to date (c3-9)
G = W / "g"; G.mkdir(); C = W / "c.brodalf"; C2 = W / "c2.brodalf"
for i in range(60): (G / f"big{i}.bin").write_bytes(os.urandom(4 << 20))
for i in range(80): (G / f"small{i}.txt").write_text(f"small {i}")
t = Drive("Tank", mb=3000)
cli("new", C, G); cli("drive", C, t.root, "Tank"); cli("scan", C); cli("backup", C, "Tank")
for i in range(40): os.remove(G / f"big{i}.bin")
cli("recover", t.root, C2, inp="y\n")
p = subprocess.Popen([CLI, "catch-up", str(C2)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(600):
    if len(list(G.glob("big*"))) >= 24: break
    time.sleep(.02)
t.unplug(); out = p.communicate(timeout=120)[0].decode("utf-8", "replace"); print(out[-1500:]); print("[exit", p.returncode, "]", len(list(G.glob("big*"))), "there")
cli("status", C2)
t.plug(); cli("catch-up", C2); cli("scan", C2); cli("status", C2); cli("check", C2, "Tank")
print(len(list(G.glob("big*"))), "there")
