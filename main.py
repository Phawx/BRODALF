import hashlib, os, subprocess, time, urllib.request, zipfile, traceback
from pathlib import Path
import lab
from lab import *
B = "https://github.com/Phawx/BRODALF/releases/download/v0.29.1/brodalf-v0.29.1-windows-x64"
W = Path("C:/rel"); W.mkdir(exist_ok=True)
def step(f):
    print("=====", f.__name__)
    try: f()
    except Exception: traceback.print_exc(); print("STEP FAILED", f.__name__)
sha = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
def tree(r): return {str(p.relative_to(r)): sha(p) for p in Path(r).rglob("*") if p.is_file()}
def download():
    for e in (".zip", "-setup.exe"):
        p = W / ("b" + e); urllib.request.urlretrieve(B + e, p); print("SHA", e, sha(p), p.stat().st_size)
    zipfile.ZipFile(W / "b.zip").extractall(W / "zip"); print(sorted(p.name for p in (W / "zip").iterdir()))
def install():
    r = subprocess.run([str(W / "b-setup.exe"), "/S"]); print("setup exit", r.returncode); time.sleep(3)
    print(ps(r"Get-ItemProperty HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\* | ? DisplayName -match brodalf | fl DisplayName,DisplayVersion,InstallLocation,UninstallString"))
    print(ps(r"Get-ChildItem $env:LOCALAPPDATA\Programs -Recurse | select FullName,Length | ft -auto | out-string -width 200"))
    print(ps(r"Get-ChildItem Registry::HKCU\Software\Classes | ? Name -match brodalf | % { $_.Name; (Get-ItemProperty $_.PSPath).'(default)' }"))
    ex = [Path(os.environ["LOCALAPPDATA"])/"Programs"/"BRODALF"/"brodalf.exe"]
    for n in ("brodalf.exe", "brodalf-cli.exe"):
        q = ex[0].parent / n; print("same as zip:", n, q.exists() and sha(q) == sha(W / "zip" / n))
    lab.EXE = str(ex[0]); lab.CLI = str(W / "zip" / "brodalf-cli.exe"); cli("--version")
def story():
    s = Path("C:/story/Docs"); s.mkdir(parents=True)
    for i in range(300): (s / f"d{i%7}").mkdir(exist_ok=True); (s / f"d{i%7}" / f"f{i}.bin").write_bytes(os.urandom(20000 + i * 97))
    global a, b, db; a, b = Drive("Red", mb=600), Drive("Blue", fs="exfat", mb=600); db = Path("C:/story/f.brodalf")
    cli("new", db, s); cli("drive", db, a.root, "Red", "--yes"); cli("drive", db, b.root, "Blue", "--yes")
    cli("backup", db, "Red", "Blue", "--scan"); cli("at-risk", db); cli("check", db, "Red"); cli("check", db, "Blue")
    cli("restore", db, "C:/story/out"); print("RESTORE SAME:", tree(s) == tree("C:/story/out"))
    db.rename("C:/story/away.brodalf"); cli("recover", b.root, "C:/story/rec.brodalf"); cli("restore", "C:/story/rec.brodalf", "C:/story/out2"); print("RESTORE AFTER RECOVER SAME:", tree(s) == tree("C:/story/out2"))
    Path("C:/story/away.brodalf").rename(db)
def window():
    ap = App(db, 6); ap.shot("window"); print(ap.win.window_text()); ap.close(); print("alive", ap.alive())
def double_click():
    os.startfile(str(db)); time.sleep(6)
    from PIL import ImageGrab; ImageGrab.grab(all_screens=True).save(OUT / "doubleclick.png"); print(ps("Get-Process brodalf | fl Path,MainWindowTitle"))
def older():
    Path("C:/old").mkdir(); u = B.replace("0.29.1", "0.28.0") + ".zip"; urllib.request.urlretrieve(u, "C:/old/z.zip"); zipfile.ZipFile("C:/old/z.zip").extractall("C:/old/z")
    o = next(Path("C:/old/z").rglob("brodalf-cli.exe")); print(subprocess.run([str(o), "new", "C:/old/o.brodalf", "C:/story/Docs"], capture_output=True, text=True).stdout)
    h = sha("C:/old/o.brodalf"); cli("status", "C:/old/o.brodalf"); print("OLD FILE UNTOUCHED:", h == sha("C:/old/o.brodalf"))
def same_letter():
    """Two drives that take turns at R:, the PC lost, the older one at hand."""
    s = Path("C:/turns/Docs"); s.mkdir(parents=True); t = "C:/turns/t.brodalf"
    for i in range(20): (s / f"t{i}.txt").write_text(f"text {i}")
    d = {n: Drive(n, mb=1200) for n in ("Old", "New")}
    for x in d.values(): x.unplug()
    def plug(n):
        diskpart([f'select vdisk file="{d[n].vhd}"', "attach vdisk"]); time.sleep(3)
        print(ps(f"Get-Volume -FileSystemLabel {n} | Get-Partition | ? DriveLetter -ne 'R' | Set-Partition -NewDriveLetter R")); d[n].letters = ["R"]; d[n]._wait(True)
    def turn(n, *setup):
        plug(n); print("root there", os.path.exists("R:\\"))
        if setup: cli("drive", t, "R:\\", *setup)
        cli("backup", t, n, "--scan"); d[n].unplug()
    cli("new", t, s); turn("Old", "Old", "--new"); turn("New", "New", "--new"); turn("Old")
    (s / "novel.txt").write_text("the last chapter"); (s / "t1.txt").write_text("edited"); turn("New")
    want = tree(s); Path(t).unlink(); s.rename("C:/turns/gone"); plug("Old")
    _, o = cli("recover", "R:\\", "C:/turns/r.brodalf"); print("RECOVER NAMES NEW:", "Not looked at" in o and '"New"' in o)
    _, o = cli("restore", "C:/turns/r.brodalf", "C:/turns/o1"); print("RESTORE NAMES NEW:", '"New"' in o); d["Old"].unplug()
    plug("New"); cli("take-in", "C:/turns/r.brodalf", "R:\\"); cli("restore", "C:/turns/r.brodalf", "C:/turns/o2"); print("ALL BACK:", want == tree("C:/turns/o2"))
    d["New"].unplug()
def from_0290():
    """A database that 0.29.0 made, with a backup: opened, backed up and restored by this version."""
    u = "https://github.com/Phawx/BRODALF/releases/download/v0.29.0/brodalf-v0.29.0-windows-x64.zip"
    Path("C:/prev").mkdir(); urllib.request.urlretrieve(u, "C:/prev/z.zip"); zipfile.ZipFile("C:/prev/z.zip").extractall("C:/prev/z")
    o = str(next(Path("C:/prev/z").rglob("brodalf-cli.exe"))); d = Drive("Prev", mb=600); t = "C:/prev/p.brodalf"
    s = Path("C:/prev/Docs"); s.mkdir(); [(s / f"p{i}.txt").write_text(f"prev {i}") for i in range(30)]
    for a in (["--version"], ["new", t, str(s)], ["scan", t], ["drive", t, d.root, "Prev", "--new"], ["backup", t, "Prev"]):
        r = subprocess.run([o, *map(str, a)], capture_output=True, text=True); print("0.29.0", a[0], r.returncode, r.stdout[-200:], r.stderr[-200:])
    c, _ = cli("status", t); (s / "p3.txt").write_text("edited since"); cli("backup", t, "Prev", "--scan"); cli("check", t, "Prev"); cli("restore", t, "C:/prev/out")
    print("0.29.0 DATABASE OPENS, RESTORE SAME:", c == 0, tree(s) == tree("C:/prev/out")); d.unplug()
for f in (download, install, story, window, double_click, same_letter, older, from_0290): step(f)
