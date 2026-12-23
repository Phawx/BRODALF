import os, sys, time, traceback, shutil, subprocess
from pathlib import Path
from lab import *

def step(name, f):
    print("\n==== " + name)
    try: return f()
    except Exception: traceback.print_exc()

base = Drive("Base", mb=600); red = Drive("Red", mb=1200)
src = Path("C:/lab/files"); src.mkdir(parents=True, exist_ok=True)
for i in range(300): (src / f"f{i:03}.txt").write_text(f"file {i}\n" * 20)
db = base.root + "my.brodalf"

def one():
    cli("new", db, str(src), quiet=True); cli("scan", db, quiet=True); cli("drive", db, red.root, "Red"); cli("backup", db, "Red"); cli("status", db)
    cli("option", db, "check_days", "40"); cli("check", db, "Red"); cli("recover", red.root, r"C:\lab\rec.brodalf")
    app = App(db, wait=6); app.shot("open"); app.close()
step("command line and window", one)

def cuts():
    here = Path(__file__).resolve().parent / "crash"
    d = Drive("Cut", mb=700); f = Drive("Fat", fs="exfat", mb=700)
    for fs, dr, sc in (("ntfs", d, "drive-setup"), ("ntfs", d, "next-backup"), ("ntfs", d, "encrypted-backup"), ("exfat", f, "drive-setup"), ("exfat", f, "next-backup")):
        cmd = [sys.executable, "-u", str(here / "power_cut_win.py"), "--cli", CLI, "--dll", str(here / "crashfs_win.dll"), "--launcher", str(here / "crashfs_win_run.exe"),
               "--pc-root", r"C:\lab\pcw-" + fs + sc, "--drive-root", dr.root, "--fs", fs, "--points", "2", "--barriers", "3", "--seeds", "1", "--jobs", "4", "--scenario", sc]
        t = time.time(); out = Path(r"C:\lab\pc.txt")
        with open(out, "wb") as o:
            try: rc = subprocess.run(cmd, stdout=o, stderr=subprocess.STDOUT, timeout=400).returncode
            except subprocess.TimeoutExpired: rc = "timeout"
        print("--", fs, sc, "exit", rc, "%.0f s" % (time.time() - t)); print(out.read_text("utf-8", "replace")[-2500:], flush=True)
step("power cuts", cuts)
