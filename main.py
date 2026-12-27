import os, sys, time, json, subprocess, shutil, traceback
from pathlib import Path
from lab import *
log = open(OUT / "log.txt", "w", encoding="utf-8", buffering=1)
sys.stdout = sys.stderr = log
bad = []
def is_so(ok, what):
    print(("ok:     " if ok else "WRONG:  ") + what)
    if not ok: bad.append(what)
FIRST, SECOND = b"the report, FIRST version, 40 pages\r\n", b"the report, SECOND version\r\n"
def current(db, rel):
    c, o = cli("versions", db, "Home", rel, "--json", quiet=True)
    return json.loads(o[o.index("["):])
def story(v, fs):
    print(f"\n######## {v}, {fs}")
    P = Path(f"C:/PC/{v}-{fs}"); H = P / "Home"; db = P / "db" / "x.brodalf"
    (P / "db").mkdir(parents=True); (H / "Done").mkdir(parents=True); (H / "Big").mkdir()
    (H / "report.txt").write_bytes(FIRST)
    for i in range(60): (H / "Big" / f"f{i}.bin").write_bytes(os.urandom(3000000))
    D = Drive("Cut" + v[:2] + fs[:2], fs=fs, mb=3000)
    cli("new", db, H, quiet=True); cli("scan", db, quiet=True); cli("drive", db, D.root, "Red", quiet=True)
    if v == "report": os.rename(H / "report.txt", H / "report-old.txt")
    (H / "report.txt").write_bytes(SECOND)
    p = subprocess.Popen([CLI, "backup", str(db), D.root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    end = time.time() + 60
    while time.time() < end and p.poll() is None and len([x for x in Path(D.root).rglob("*f*.bin*")]) < 6: time.sleep(.005)
    is_so(p.poll() is None, "the backup was cut off")
    p.kill(); p.wait()
    print([str(x) for x in Path(D.root).rglob("*report*")], [str(x) for x in Path(D.root).rglob("read-again*")])
    if v == "report": os.rename(H / "report.txt", H / "Done" / "report.txt")
    else: (H / "report.txt").write_bytes(FIRST)
    before = {str(f): f.read_bytes() for f in H.rglob("*.txt")}
    cli("scan", db); c, o = cli("backup", db, D.root)
    n = 62 if v == "report" else 61
    is_so(f"100%  {n} of {n} files" in o, "100% after that backup")
    name = "report-old.txt" if v == "report" else "report.txt"
    vs = current(db, name); print(json.dumps(vs, indent=1))
    now = [x for x in vs if x["current"]]
    top = next(d for d in (Path(D.root) / "BRODALF").iterdir() if d.is_dir() and len(d.name) == 36)
    is_so(len(now) == 1 and now[0]["bytes"] == len(FIRST) and (top / now[0]["path_on_drive"]).read_bytes() == FIRST, "the last version is what the PC has, and its copy is that")
    is_so(any(not x["current"] and x["bytes"] == len(SECOND) and (top / x["path_on_drive"]).read_bytes() == SECOND for x in vs), "what was read again is an older version")
    c, o = cli("scan", db); is_so(" 0 new, 0 changed" in o, "the scan after it finds nothing")
    shutil.rmtree(P / "back", ignore_errors=True); cli("restore", db, P / "back", quiet=True)
    got = {str(H / f.relative_to(P / "back")): f.read_bytes() for f in (P / "back").rglob("*.txt")}
    is_so(got == before, "a restore gives each as it is on the PC")
    # The PC is lost: the drive alone.
    os.unlink(db)
    for x in (P / "db").glob("x.brodalf*"): x.unlink()
    cli("recover", D.root, db); cli("scan", db); cli("catch-up", db)
    is_so({str(f): f.read_bytes() for f in H.rglob("*.txt*")} == before, "recovered: catch-up brings nothing older")
    D.unplug()
for v in ("report", "undo"):
    for fs in ("ntfs", "exfat"):
        try: story(v, fs)
        except Exception: bad.append(f"{v} {fs}"); traceback.print_exc()
print("\nALL RIGHT" if not bad else f"\n{len(bad)} WRONG: {bad}")
