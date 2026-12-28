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

def uitext(app, w):
    try:
        d = app.uia(w)
        return " | ".join(x.window_text() for x in d.descendants() if x.window_text())
    except Exception as e: return "uia: %r" % e
def busy(app):
    for c in app.win.descendants(class_name="Button"):
        try:
            if c.is_visible() and c.window_text().replace("&", "").startswith("Stop"): return c.window_text()
        except Exception: pass
    return ""
import collections
bad = 0
def backup(app, tag):
    global bad
    _, at = logtail(0)
    app.win.post_message(0x111, 758)
    said = []; t = calm = time.time(); b = ""
    while time.time() - t < 20 and time.time() - calm < 2:
        b = busy(app) or b
        for w in app.dialogs():
            if w.class_name() == "#32770":
                said.append(uitext(app, w)); w.post_message(0x111, 2); w.post_message(0x10); calm = time.time()
        time.sleep(.1)
    text, _ = logtail(at)
    no = "Tiny" not in text
    bad += no
    if no: app.shot(tag)
    print(f"  backup {tag}: {'WRONG' if no else 'ran'}  dialogs={said if no else len(said)} busy={b!r} log={text if no else len(text)}")
for d in others: d.unplug()
app = App(DB); time.sleep(3); closeall(app); app.win.post_message(0x111, 701); time.sleep(3); closeall(app)
def sc(*l): return [f'select vdisk file="{tiny}"', *l]
ways = {
 "attach": sc("attach vdisk", "select partition 1", "assign letter=T noerr"),
 "attach-only": sc("attach vdisk"),
 "attach-twice": sc("attach vdisk", "select partition 1", "remove letter=T noerr", "assign letter=T noerr"),
 "attach-thrice": sc("attach vdisk", "select partition 1", "remove letter=T noerr", "assign letter=T noerr", "remove letter=T noerr", "assign letter=T noerr"),
}
again = {
 "letter-again": sc("select partition 1", "remove letter=T", "assign letter=T"),
 "letter-twice": sc("select partition 1", "remove letter=T", "assign letter=T", "remove letter=T", "assign letter=T"),
 "off-on": sc("detach vdisk", "attach vdisk"),
}
for r in range(4):
    for name, l in ways.items():
        _, at = logtail(0); dp("a.txt", l); time.sleep(3)
        print(f"== {name} {r}: T: {os.path.exists('T:' + chr(92))}\n" + logtail(at)[0]); backup(app, f"{name}-{r}")
        for n2, l2 in again.items():
            _, at = logtail(0); c, o = dp("b.txt", l2); time.sleep([3, 1.2, .6, .2][r])
            print(f"== {name} {r} then {n2}: exit {c} T: {os.path.exists('T:' + chr(92))}\n" + logtail(at)[0]); backup(app, f"{name}-{r}-{n2}")
        detach(); time.sleep(2)
app.close(); print("bad", bad)
