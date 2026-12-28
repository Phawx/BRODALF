import os, sys, subprocess, shutil, time, re
from pathlib import Path
H = Path(__file__).resolve().parent; sys.path.insert(0, str(H)); O = H / "out"; O.mkdir(exist_ok=True)
OLD = (H / "old.txt").exists()
import patch
A = H / "src-app"; G = A / "gui" / "main.c"
s = G.read_bytes().decode("utf-8")
if OLD: s = s.replace("        await_letters(j->arrived);", "        (void)await_letters;"); 
crlf = "\r\n" in s; s = s.replace("\r\n", "\n")
a = "        if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN || type == DRIVE_CDROM) continue;\n        int64_t id;\n"; assert a in s
s = s.replace(a, '        if (j->arrived & (1u << i)) trace_("  run_drives: %c type %u", root[0], type);\n' + a)
a = "        if (!(mask & (1u << i))) continue;\n        char root[4] = {(char)('A' + i), ':', '\\\\', 0};\n        wchar_t wroot"; assert a in s
s = s.replace(a, '        if ((j->arrived & (1u << i)) && !(mask & (1u << i))) trace_("  run_drives: %c not in the mask", \'A\' + i);\n' + a)
s = s.replace("        if (there == arrived) return;\n        Sleep(50);", '        if (there == arrived) { if (tries) trace_("  waited %d", tries); return; }\n        Sleep(50);')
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
app = App(DB, wait=5); end = time.time() + 27 * 60; n = bad = waited = 0
while time.time() < end:
    at = size(); dp("on.txt", on); n += 1; t = time.time(); ok = False
    time.sleep(.7)
    while time.time() - t < 5:
        x = since(at)
        if re.search(r"connect T:\\: 0", x) and "end: " in x[x.rindex("connect T:\\: 0"):]: ok = True; break
        time.sleep(.1)
    x = since(at); waited += "waited" in x
    if not ok or "waited" in x: print(f"---- {n} {'ok' if ok else 'NOT SEEN'}\n{x}")
    bad += not ok
    dp("off.txt", off); time.sleep(.6)
print(f"{'OLD' if OLD else 'NEW'}: {n} times plugged in, {bad} not seen, {waited} waited for"); app.close()
