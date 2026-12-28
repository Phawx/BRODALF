import os, sys, subprocess, shutil
from pathlib import Path
H = Path(__file__).resolve().parent; sys.path.insert(0, str(H)); O = H / "out"; O.mkdir(exist_ok=True)
import patch
A = H / "src-app"
patch.gui(A / "gui" / "main.c"); patch.shots(A / "tools" / "ui-screenshots" / "Shots.cs", 12)
def sh(*a, **k):
    r = subprocess.run(a, capture_output=True, text=True, errors="replace", **k); print(" ".join(map(str, a))[:200], r.returncode); print((r.stdout + r.stderr)[-1500:]); return r
sh("cmake", "--build", str(H / "b"), "--config", "Release", "--parallel", "--target", "brodalf", "brodalf-cli")
exe = next((H / "b").rglob("Release/brodalf.exe")); cli = next((H / "b").rglob("Release/brodalf-cli.exe"))
csc = os.environ["WINDIR"] + r"\Microsoft.NET\Framework64\v4.0.30319\csc.exe"; T = A / "tools" / "ui-screenshots"
sh(csc, "/nologo", "/platform:x64", "/r:System.Drawing.dll", "/out:" + str(H / "shots.exe"), str(T / "Shots.cs"))
ids = sh(sys.executable, str(T / "ids.py"), str(A / "gui" / "main.c"), str(A / "gui" / "resource.h")).returncode
(H / "ids.txt").write_text(subprocess.run([sys.executable, str(T / "ids.py"), str(A / "gui" / "main.c"), str(A / "gui" / "resource.h")], capture_output=True, text=True).stdout)
r = subprocess.run(["pwsh", "-File", str(T / "run-all.ps1"), "-Exe", str(exe), "-Cli", str(cli), "-Shots", str(H / "shots.exe"), "-Ids", str(H / "ids.txt"), "-Out", str(H / "screens"), "-Combos", "en-light"], stdout=open(O / "shots.txt", "w"), stderr=subprocess.STDOUT, timeout=2000)
print("run-all", r.returncode)
shutil.copy("C:/trace.txt", O / "trace.txt")
t = open("C:/trace.txt", errors="replace").read(); print(t.count("######## fine"), "fine", t.count("######## FAILED"), "failed")
import glob
for f in sorted(glob.glob(str(H / "screens" / "**" / "*bigger-than-every-drive*.png"), recursive=True))[:2]: shutil.copy(f, O)
