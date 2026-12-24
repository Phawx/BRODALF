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
    global src, ntfs, exf
    src = Drive("Data", mb=600); exf = Drive("Cam", fs="exfat", mb=600)
    ntfs = Path("C:/st/Docs"); D["Red"] = Drive("Red", fs="exfat"); D["Blue"] = Drive("Blue")
    for r in (ntfs, Path(src.root, "Work"), Path(exf.root, "Photos")):
        for i in range(8): w(r / f"f{i}.txt", f"file {i} as it was at the start")
        w(r / "vol.hc", "container " * 500); w(r / "sub/keep.txt", f"keep {r}")
    global roots; roots = [ntfs, Path(src.root, "Work"), Path(exf.root, "Photos")]
    cli("new", DB, *roots); cli("target", DB, 2)
    for n, d in D.items(): cli("drive", DB, d.root, n, "--new")
    time.sleep(3); cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan"); claims(roots, "start")
def same_size_edits():
    for r in roots:
        for f in ("f1.txt", "vol.hc"):
            p = r / f; st = p.stat(); b = bytearray(p.read_bytes()); b[3] ^= 1
            with open(p, "r+b") as fh: fh.write(b)
            os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
        b = (r / "f2.txt").read_bytes()
        with open(r / "f2.txt", "r+b") as fh:
            m = mmap.mmap(fh.fileno(), 0); m[0:4] = b"MMAP"; m.flush(); m.close()
    cli("scan", DB); claims(roots, "dates put back / written through memory")
def replaced_from_elsewhere():
    for r in roots:
        os.replace(r / "f3.txt", r / "t"); os.replace(r / "f4.txt", r / "f3.txt"); os.replace(r / "t", r / "f4.txt")   # swapped, same sizes
        os.link(r / "f5.txt", r / "f5-link.txt") if r is not roots[2] else None
        if (r / "f5-link.txt").exists():
            with open(r / "f5-link.txt", "r+b") as fh: fh.write(b"LINK")
    cli("scan", DB); claims(roots, "swapped, hard link")
    cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan"); claims(roots, "swapped, hard link, backed up"); cli("need", DB)
def in_use():
    r = roots[0]; w(r / "f6.txt", "file 6 changed and longer, then held open"); w(r / "new-held.txt", "new and held open")
    hs = [excl(r / "f6.txt"), excl(r / "new-held.txt")]
    cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan"); cli("need", DB); cli("status", DB)
    for x in hs: shut(x)
    claims([roots[0]], "after held open")
    cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan"); cli("need", DB); claims(roots, "let go")
def pulled():
    r = roots[0]; rnd = random.Random(1)
    for i in range(60): (r / f"big{i}.bin").write_bytes(rnd.randbytes(6_000_000 if i < 12 else 300_000))
    cli("scan", DB)
    for n in ("Red", "Blue"):
        d = D[n]; p = subprocess.Popen([CLI, "backup", str(DB), d.root], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        time.sleep(.6)
        try: d.unplug()
        except Exception as e: print("unplug:", e)
        o, _ = p.communicate(timeout=120); print(n, "pulled:", o.decode("utf8", "replace"), p.returncode); d.plug()
    claims(roots, "pulled out in a backup"); cli("need", DB)
    for d in D.values(): cli("backup", DB, d.root); cli("check", DB, d.root)
    claims(roots, "backed up again"); cli("need", DB)
def killed():
    r = roots[1]; rnd = random.Random(2)
    for i in range(400): (r / f"k{i}.bin").write_bytes(rnd.randbytes(50_000))
    for t in (.05, .15, .3, .5, .8):
        p = subprocess.Popen([CLI, "backup", str(DB), D["Red"].root, D["Blue"].root, "--scan"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(t); p.kill(); p.wait(); print("killed after", t)
        claims(roots[:0], ""); cli("sets", DB)
    cli("backup", DB, D["Red"].root, D["Blue"].root, "--scan"); claims(roots, "after kills"); 
    for d in D.values(): cli("check", DB, d.root)
    cli("need", DB)
def letters_swapped():
    a, b = D["Red"], D["Blue"]; la, lb = a.letters[0], b.letters[0]
    ps(f"Get-Partition -DriveLetter {la} | Set-Partition -NewDriveLetter Q; Get-Partition -DriveLetter {lb} | Set-Partition -NewDriveLetter {la}; Get-Partition -DriveLetter Q | Set-Partition -NewDriveLetter {lb}")
    a.letters, b.letters = b.letters, a.letters; time.sleep(2)
    w(roots[0] / "after-swap.txt", "written after the letters were swapped")
    cli("status", DB); cli("backup", DB, "Red", "--scan"); claims(roots, "letters swapped, Red"); cli("backup", DB, "--plugged"); claims(roots, "letters swapped"); cli("need", DB)
    for d in D.values(): cli("check", DB, d.root)
def root_letter():
    l = src.letters[0]; print(ps(f"Get-Partition -DriveLetter {l} | Set-Partition -NewDriveLetter P")); src.letters = ["P"]; roots[1] = Path("P:/Work"); time.sleep(1)
    w(roots[1] / "f7.txt", "file 7 changed as the disk had another letter"); (roots[1] / "f0.txt").unlink()
    cli("scan", DB); cli("roots", DB); claims(roots, "root on another letter"); cli("backup", DB, "--plugged", "--scan"); cli("need", DB); cli("deleted", DB)
    claims(roots, "root on another letter, backed up")
def dead_and_restored():
    want = {str(r.name): state(r) for r in roots}
    cli("restore", DB, "C:/rest"); got = {n: state(Path("C:/rest") / n) for n in want}
    for n in want:
        for k, v in want[n].items():
            if got[n].get(k) != v: bad("restore differs", n, k)
for f in (setup, same_size_edits, replaced_from_elsewhere, in_use, pulled, killed, letters_swapped, root_letter, dead_and_restored): step(f)
print("PROBLEMS", len(problems)); [print(p) for p in problems]
