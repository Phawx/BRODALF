from lab import *
import hashlib, mmap, shutil, traceback
U = str(HERE / "usn.exe")
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def show(ps_):
    r = subprocess.run([U, "show", *map(str, ps_)], capture_output=True); d = {}
    for l in r.stdout.decode("utf-8", "replace").splitlines():
        a = l.split("\t"); d[a[0]] = a[1:]
    return d
def mm(p, flush=True, fsync=False):
    with open(p, "r+b") as f:
        m = mmap.mmap(f.fileno(), 0); m[100:120] = os.urandom(20)
        if flush: m.flush()
        if fsync: os.fsync(f.fileno())
        m.close()
def net(p): print(ps(f"$f=[IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile('{p}'); $a=$f.CreateViewAccessor(); $r=[Guid]::NewGuid().ToByteArray(); $a.WriteArray(200,$r,0,16); $a.Flush(); $a.Dispose(); $f.Dispose()"))
def plain(p):
    with open(p, "r+b") as f: f.seek(50); f.write(os.urandom(20))
def hold(p): subprocess.run([U, "hold", str(p), "3000"])
C = {"mmap-flush": mm, "mmap-noflush": lambda p: mm(p, False), "mmap-fsync": lambda p: mm(p, True, True), "dotnet": net, "held": hold, "plain": plain, "untouched": lambda p: None, "read-only": lambda p: Path(p).read_bytes()}
def case(root, name):
    d = Path(root) / "usn-cases"; d.mkdir(parents=True, exist_ok=True); fs = {n: d / (n + ".dat") for n in C}
    for p in fs.values(): p.write_bytes(os.urandom(200000))
    ps(f"Write-VolumeCache {str(root)[0]}"); time.sleep(5)
    for rnd in range(2):
        a = show(fs.values()); ha = {n: h(p) for n, p in fs.items()}
        for n, f in C.items(): f(fs[n])
        for when, wait in (("closed", 0), ("8 s later", 8), ("volume flushed", -1), ("60 s later", 60)):
            if wait > 0: time.sleep(wait)
            if wait < 0: ps(f"Write-VolumeCache {str(root)[0]}")
            b = show(fs.values()); print(f"--- {name}, round {rnd+1}, {when}")
            for n, p in fs.items():
                x, y = a[str(p)], b[str(p)]; print(f"  {n:14} contents {'CHANGED' if h(p) != ha[n] else 'same   '} modified {'moved' if x[0]!=y[0] else 'same '} change {'moved' if x[1]!=y[1] else 'same '} usn {x[2]}->{y[2]} (err {y[3]}) {'MOVED' if x[2]!=y[2] else 'same'}  lsn {'MOVED' if x[4]!=y[4] else 'same'}")
def go(f, *a):
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
print(ps("[Environment]::OSVersion.VersionString; (Get-CimInstance Win32_OperatingSystem).Caption"))
for l in "CD": print(l, ps(f"fsutil usn queryjournal {l}:; fsutil fsinfo volumeinfo {l}: | select -first 6"))
n1, n2 = Drive("NoJournal"), Drive("Journal")
print(ps(f"fsutil usn queryjournal {n1.root[:2]}")); print(ps(f"fsutil usn createjournal m=33554432 a=4194304 {n2.root[:2]}; fsutil usn queryjournal {n2.root[:2]}"))
go(case, n1.root, "NTFS without a journal"); go(case, n2.root, "NTFS with a journal"); go(case, "C:/lab-usn", "C:")
# what it costs
def cost(R):
    R = Path(R)
    for i in range(500):
        d = R / f"d{i:03}"; d.mkdir(parents=True)
        for k in range(200): (d / f"file {k:03}.txt").write_bytes(b"%d %d" % (i, k) * 40)
    db = Path("C:/lab-usn/x.brodalf"); db.unlink(missing_ok=True); cli("new", db, R); cli("scan", db)
    for _ in range(4):
        t = time.time(); cli("scan", db, quiet=True); print(f"unchanged scan {time.time()-t:.2f} s")
    r = subprocess.run([U, "cost", str(R)], capture_output=True, text=True); print(r.stdout, r.stderr)
    ps(f"Set-MpPreference -DisableRealtimeMonitoring $true")
    r = subprocess.run([U, "cost", str(R)], capture_output=True, text=True); print("Defender off\n", r.stdout, r.stderr)
go(cost, "C:/lab-usn/many")
