import os, sys, subprocess, shutil, time, re
from pathlib import Path
H = Path(__file__).resolve().parent; sys.path.insert(0, str(H)); O = H / "out"; O.mkdir(exist_ok=True)
OLD = (H / "old.txt").exists()
import patch
A = H / "src-app"; G = A / "gui" / "main.c"
s = G.read_bytes().decode("utf-8")
crlf = "\r\n" in s; s = s.replace("\r\n", "\n")
a = "        UINT type = letter_type(i, arrived);\n"; assert a in s
s = s.replace(a, a + '        if (arrived) trace_("  run_drives: %c type %u", root[0], type);\n')
a = "tries == 40) return type;\n"; assert a in s
s = s.replace(a, 'tries == 40) { if (tries) trace_("  waited %d for %c", tries, letter + 65); return type; }\n')
a = "(arrived && !is_brodalf_drive(root) && "; assert a in s
s = s.replace(a, "(arrived && (trace_(\"  connect failed\"), 1) && !is_brodalf_drive(root) && ")
a = "    for (int i = 2; i < 26; i++) { /* skip A: and B: */\n        int arrived"; assert a in s
s = s.replace(a, "    if (j->arrived) Sleep(5 + GetTickCount() % 40); /* into the moment when the letter is gone */\n" + a)
if OLD: s = s.replace("letter_type(i, arrived)", "letter_type(i, 0)").replace("(arrived && (trace_", "(0 && (trace_")
if crlf: s = s.replace("\n", "\r\n")
G.write_bytes(s.encode("utf-8"))
patch.gui(G)
r = subprocess.run(["cmake", "--build", str(H / "b"), "--config", "Release", "--parallel", "--target", "brodalf", "brodalf-cli"], capture_output=True, text=True, errors="replace"); print(r.stdout[-600:])
exe = next((H / "b").rglob("Release/brodalf.exe")); shutil.copy(exe, H / "app" / "brodalf.exe")
import lab
from lab import *
R = Path("C:/Demo"); F = R / "Files"; F.mkdir(parents=True); (F / "a.txt").write_text("x")
DB = R / "w.brodalf"; tiny = VH / "tiny.vhdx"; TR = Path("C:/trace.txt")
def dp(name, lines):
    f = VH / name; f.write_text("\n".join(lines) + "\n", encoding="ascii"); return subprocess.run(["diskpart", "/s", str(f)], capture_output=True, text=True).stdout
dp("c.txt", [f'create vdisk file="{tiny}" maximum=40 type=expandable', f'select vdisk file="{tiny}"', "attach vdisk", "create partition primary", 'format fs=ntfs quick label="TINY"', "assign letter=T"])
time.sleep(2); cli("new", DB, F); cli("scan", DB); cli("drive", DB, "T:\\", "Tiny")
off = [f'select vdisk file="{tiny}"', "detach vdisk noerr"]; on = [f'select vdisk file="{tiny}"', "attach vdisk", "select partition 1", "assign letter=T noerr"]
dp("off.txt", off); time.sleep(2)
def size(): return TR.stat().st_size if TR.exists() else 0
def since(at): return TR.read_bytes()[at:].decode("utf-8", "replace")
app = App(DB, wait=5); end = time.time() + 12 * 60; n = bad = waited = 0
while time.time() < end:
    at = size(); dp("on.txt", on); n += 1; t = time.time(); ok = False
    time.sleep(.7)
    time.sleep(2)
    x = since(at)
    while "drives job" in x[x.rfind("  end: "):] and time.time() - t < 8: time.sleep(.2); x = since(at)
    e = [l for l in x.splitlines() if "  end: " in l]; ok = bool(e) and "1 backup drive is plugged in" in e[-1]
    x = since(at); waited += "waited" in x
    if not ok or "waited" in x: print(f"---- {n} {'ok' if ok else 'NOT SEEN'}\n{x}")
    if n == 1: print("first\n" + x)
    bad += not ok
    dp("off.txt", off); time.sleep(.6)
print(f"{'OLD' if OLD else 'NEW'}: {n} times plugged in, {bad} not seen, {waited} waited for"); app.close()
