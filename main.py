import os, sys, time, random, shutil, json, subprocess
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lab import *
import win32gui, win32con
LOG = Path(os.environ["LOCALAPPDATA"]) / "BRODALF" / "brodalf.log"
R = Path("C:/Demo"); R.mkdir()
F = R / "Waiting" / "Files"; F.mkdir(parents=True)
(F / "Notes.txt").write_bytes(os.urandom(4096)); (F / "Open all day.xlsx").write_bytes(os.urandom(30000)); (F / "Big video.mp4").write_bytes(os.urandom(64 << 20))
DB = R / "Waiting questions.brodalf"
tiny = VH / "tiny.vhdx"
def dp(name, lines):
    f = VH / name; f.write_text("\n".join(lines) + "\n", encoding="ascii")
    r = subprocess.run(["diskpart", "/s", str(f)], capture_output=True, text=True); return r.returncode, r.stdout
print(dp("create.txt", [f'create vdisk file="{tiny}" maximum=40 type=expandable', f'select vdisk file="{tiny}"', "attach vdisk", "create partition primary", 'format fs=ntfs quick label="TINY"', "assign letter=T"]))
others = [Drive("Red", mb=300), Drive("Blue", mb=300), Drive("Spare", mb=100)]
for _ in range(40):
    if os.path.exists("T:\\"): break
    time.sleep(.5)
cli("new", DB, F); cli("scan", DB); cli("drive", DB, "T:\\", "Tiny", "--location", "On the desk")
def detach(): return dp("detach.txt", [f'select vdisk file="{tiny}"', "detach vdisk noerr"])
def attach():
    return dp("attach.txt", [f'select vdisk file="{tiny}"', "attach vdisk", "select partition 1", "assign letter=T noerr"])
detach()
def logtail(at):
    try: b = LOG.read_bytes()
    except OSError: return "", 0
    return b[at:].decode("utf-8", "replace"), len(b)
def closeall(app):
    said = []
    for w in app.dialogs():
        if w.class_name() == "#32770":
            said.append(app.texts(w)); 
            try: w.post_message(0x111, 2)
            except Exception as e: print(e)
            try: w.post_message(0x10)
            except Exception as e: pass
    return said
bad = 0
def turn(app, tag, wait):
    global bad
    _, at = logtail(0)
    t0 = time.time(); c, o = attach(); t1 = time.time()
    for _ in range(80):
        if os.path.exists("T:\\"): break
        time.sleep(.05)
    time.sleep(wait)
    app.win.post_message(0x111, 758)
    time.sleep(1.5)
    said = []
    t = time.time(); calm = time.time()
    while time.time() - t < 25 and time.time() - calm < 2.5:
        x = closeall(app)
        if x: said += x; calm = time.time()
        time.sleep(.3)
    text, _ = logtail(at)
    no = "Plug in" in "".join(said) or "Nothing is backed" in "".join(said) or not text
    if no: bad += 1; app.shot(tag)
    print(f"== {tag}: diskpart {t1-t0:.1f}s exit {c}, wait {wait}, {'WRONG' if no else 'ran'}\n" + "\n".join(said) + "\n--log\n" + text)
    if no: print(o)
    detach(); time.sleep(1.5)
for d in others: d.unplug()
for i in range(8):
    app = App(DB); time.sleep(1); app.win.post_message(0x111, 701); time.sleep(3); closeall(app)
    d = random.choice(others); d.plug(); time.sleep(1); d.unplug()
    turn(app, f"new-{i}", 3)
    closeall(app)
    if i == 4:
        for k in range(10): turn(app, f"same-{k}", [3, 3, 1, 1, 0.3, 3, 5, 3, 3, 1][k])
    app.close()
print("bad", bad)
cli("drives", DB, "--json"); cli("status", DB)
