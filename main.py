from lab import *
import hashlib, shutil, traceback, time, csv, ctypes, mmap, threading, random
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()[:16]
def state(root): return {str(p.relative_to(root)).replace("\\", "/"): h(p) for p in Path(root).rglob('*') if p.is_file()}
def w(p, t): p = Path(p); p.parent.mkdir(parents=True, exist_ok=True); p.write_text(t)
problems = []
def bad(*a): problems.append(a); print("!!!", *a)
D = {}
DB = Path("C:/st/x.brodalf")
def held(d): return set(h(p) for p in Path(d.root, "BRODALF").rglob('*') if p.is_file())
def claims(roots, when, skip=()):
    cli("export", DB, "C:/st/o.csv", "--replace", "--yes", quiet=True)
    rows = list(csv.DictReader(open("C:/st/o.csv", encoding="utf-8-sig")))
    live = {(r["Folder"].replace("/", "\\").rstrip("\\"), r["File"].replace("\\", "/")): r["Drives with the file as it is now"] for r in rows if r["Deleted from the folder"] == "no"}
    have = {n: held(d) for n, d in D.items() if os.path.exists(d.root)}
    for root in roots:
        for rel, v in state(root).items():
            c = live.get((str(Path(root)), rel))
            if c is None: bad(when, "not listed", root, rel); continue
            for n in [x.strip() for x in c.split(";") if x.strip()]:
                if n in have and v not in have[n]: bad(when, "says", rel, "as it is now is on", n, "but its contents are not there")
            print("  ", when, rel, "->", c)
def step(f):
    print("\n######", f.__name__)
    try: f()
    except Exception: traceback.print_exc()
def excl(p, share=0):
    k = ctypes.windll.kernel32; k.CreateFileW.restype = ctypes.c_void_p
    return k.CreateFileW(str(p), 0xC0000000, share, None, 3, 0x80, None)
def shut(hd): ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(hd))

def setup():
    global roots
    D["Red"] = Drive("Red", fs="exfat", mb=2600); D["Blue"] = Drive("Blue", mb=2600); D["Green"] = Drive("Green", fs="fat32", mb=2600)
    roots = [Path("C:/st/Docs"), Path("C:/st/Pics")]; rnd = random.Random(3)
    for r in roots:
        for i in range(700): (r / f"d{i%9}").mkdir(parents=True, exist_ok=True); (r / f"d{i%9}/p{i}.bin").write_bytes(rnd.randbytes(rnd.choice((3_000, 90_000, 900_000))))
    cli("new", DB, *roots); cli("target", DB, 2)
    for n, d in D.items(): cli("drive", DB, d.root, n, "--new")
    time.sleep(3); cli("scan", DB)
def bg(*a): return subprocess.Popen([CLI, *map(str, a)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
def quiet_claims(when):
    import io, contextlib
    with contextlib.redirect_stdout(io.StringIO()) as o: claims(roots, when)
    for l in o.getvalue().splitlines():
        if l.startswith("!!!"): print(l)
def pulled_mid_backup():
    for n, d in D.items():
        p = bg("backup", DB, d.root)
        for _ in range(300):
            k = sum(1 for _ in Path(d.root, "BRODALF").rglob("*.bin")) if os.path.exists(d.root) else 0
            if k > 250 or p.poll() is not None: break
        try: d.unplug()
        except Exception as e: print("unplug:", e)
        o, _ = p.communicate(timeout=200); print(n, "pulled at", k, "copies:", o.decode("utf8", "replace")[-1500:], p.returncode)
        cli("need", DB); d.plug(); quiet_claims("pulled " + n)
    for n, d in D.items(): print(ps(f"fsutil dirty query {d.letters[0]}:")); cli("verify", DB, d.root, "--unread"); quiet_claims("verified " + n)
    cli("backup", DB, *[d.root for d in D.values()])
    for d in D.values(): cli("check", DB, d.root)
    quiet_claims("backed up again"); cli("need", DB)
def killed_mid_backup():
    rnd = random.Random(5)
    for r in roots:
        for i in range(0, 700, 2): (r / f"d{i%9}/p{i}.bin").write_bytes(rnd.randbytes(rnd.choice((3_000, 90_000, 900_000))))
    for t in (.2, .5, .9, 1.4, 2):
        p = bg("backup", DB, D["Red"].root, D["Blue"].root, "--scan", "--accept-changes"); time.sleep(t); p.kill(); p.wait(); print("killed after", t); quiet_claims(f"killed {t}")
    cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan", "--accept-changes"); quiet_claims("after kills"); cli("check", DB, D["Red"].root); cli("check", DB, D["Blue"].root); cli("need", DB)
def restore_killed():
    want = {r.name: state(r) for r in roots}; shutil.rmtree(roots[0])
    for t in (.15, .4, .8):
        roots[0].mkdir(exist_ok=True); p = bg("restore", DB, roots[0], "--root", "Docs"); time.sleep(t); p.kill(); p.wait(); print("restore killed after", t); cli("scan", DB); cli("backup", DB, D["Green"].root)
        st = state(roots[0]); print("back so far", len([k for k in st if k in want["Docs"]]), "wrong", [k for k in st if want["Docs"].get(k) != st[k]][:5])
    cli("need", DB); cli("deleted", DB); cli("catch-up", DB); cli("scan", DB)
    if state(roots[0]) != want["Docs"]: bad("Docs is not as it was", len(state(roots[0])), len(want["Docs"]))
    cli("need", DB)
def db_disk_pulled():
    d = Drive("DbDisk", mb=300); db2 = Path(d.root) / "x.brodalf"; shutil.copy(DB, db2); (roots[1] / "later.bin").write_bytes(os.urandom(300_000_000))
    p = bg("backup", db2, D["Blue"].root, "--scan"); time.sleep(1.2); d.unplug(); time.sleep(5); d.plug(); o, _ = p.communicate(timeout=240); print(o.decode("utf8", "replace")[-2500:], p.returncode)
    globals()['DB'] = db2; cli("check", DB, D["Blue"].root); quiet_claims("database disk pulled"); cli("need", DB)
def full_drive():
    d = D["Green"]; (Path(d.root) / "mine.bin").write_bytes(b"x" * 1_000_000); cli("backup", DB, d.root, "--accept-changes"); cli("status", DB, d.root); quiet_claims("full")
for f in (setup, pulled_mid_backup, killed_mid_backup, restore_killed, db_disk_pulled, full_drive): step(f)
print("PROBLEMS", len(problems)); [print(p) for p in problems]
