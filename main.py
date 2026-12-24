from lab import *
import hashlib, shutil, traceback, time, ctypes, mmap, csv, sqlite3
from ctypes import wintypes as W
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()[:16]
def times(p):
    k = ctypes.windll.kernel32; k.CreateFileW.restype = ctypes.c_void_p
    hd = k.CreateFileW(str(p), 0x80, 7, None, 3, 0x02000000, None); b = (ctypes.c_int64 * 5)()
    k.GetFileInformationByHandleEx(ctypes.c_void_p(hd), 0, b, 40); k.CloseHandle(ctypes.c_void_p(hd)); return b[2], b[3]
def cs(code):   # a small .NET program
    return ps(code)
R = Path("C:/st/Data"); R.mkdir(parents=True); DB = Path("C:/st/x.brodalf")
N = 200_000
def mm_python(p, flush=True):
    with open(p, "r+b") as f:
        m = mmap.mmap(f.fileno(), 0); m[100:120] = os.urandom(20)
        if flush: m.flush()
        m.close()
def mm_python_ffb(p):
    with open(p, "r+b") as f:
        m = mmap.mmap(f.fileno(), 0); m[100:120] = os.urandom(20); m.flush(); os.fsync(f.fileno()); m.close()
def mm_net(p):
    print(cs(f"$f=[IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile('{p}'); $a=$f.CreateViewAccessor(); $r=[Guid]::NewGuid().ToByteArray(); $a.WriteArray(200,$r,0,16); $a.Flush(); $a.Dispose(); $f.Dispose()"))
def mm_numpy(p):
    import numpy as np
    a = np.memmap(p, dtype="u1", mode="r+"); a[300:320] = np.frombuffer(os.urandom(20), dtype="u1"); a.flush(); del a
def plain(p):
    with open(p, "r+b") as f: f.seek(50); f.write(os.urandom(20))
files = {"py-mmap.dat": mm_python, "py-mmap-noflush.dat": lambda p: mm_python(p, False), "py-mmap-fsync.dat": mm_python_ffb, "dotnet-mmf.dat": mm_net, "plain.dat": plain}
subprocess.run([sys.executable, "-m", "pip", "install", "-q", "lmdb", "numpy"])
try:
    import numpy; files["numpy-memmap.dat"] = mm_numpy
except Exception as e: print(e)
for n in files: (R / n).write_bytes(os.urandom(N))
def lm(d, wm):
    import lmdb
    env = lmdb.open(str(d), map_size=5_000_000, writemap=wm)
    with env.begin(write=True) as t: t.put(b"k%d" % (int(time.time() * 1000) % 7), os.urandom(500))
    env.sync(True); env.close()
def sq(p):
    c = sqlite3.connect(p); c.execute("pragma mmap_size=100000000"); c.execute("create table if not exists t(a primary key,b)"); c.execute("insert or replace into t values(1,?)", (os.urandom(300),)); c.commit(); c.close()
def more():
    for d, wm in (("lmdb-default", False), ("lmdb-writemap", True)):
        try: lm(R / d, wm)
        except Exception as e: print(d, e)
    sq(R / "sqlite-mmap.db")
more(); more()
d1, d2 = Drive("Red"), Drive("Blue")
cli("new", DB, R); cli("target", DB, 2); cli("drive", DB, d1.root, "Red", "--new"); cli("drive", DB, d2.root, "Blue", "--new")
time.sleep(4); cli("backup", DB, d1.root, d2.root, "--scan"); cli("need", DB)
allf = lambda: [p for p in R.rglob("*") if p.is_file() and p.name != "lock.mdb"]
was = {p: (h(p), times(p)) for p in allf()}
time.sleep(3)
for n, f in files.items():
    try: f(R / n)
    except Exception: traceback.print_exc()
more()
def compare(when):
    held = set(h(p) for d in (d1, d2) for p in Path(d.root, "BRODALF").rglob("*") if p.is_file())
    print(f"--- {when}\n{'file':26} contents   modified  change time   its contents on a drive")
    for p in allf():
        if p not in was: continue
        a, (m, c) = was[p]; m2, c2 = times(p); print(f"{str(p.relative_to(R)):26} {'CHANGED ' if h(p) != a else 'same    '}   {'moved' if m2 != m else 'SAME '}     {'moved' if c2 != c else 'SAME '}        {'yes' if h(p) in held else 'NO'}")
compare("written, programs closed")
time.sleep(90)
cli("backup", DB, d1.root, d2.root, "--scan"); cli("need", DB); compare("90 s later, scanned and backed up")
print(ps("sync 2>$null; Write-VolumeCache C"))
cli("backup", DB, d1.root, d2.root, "--scan"); compare("again")
for _ in range(1):
    for n, f in files.items():
        if n != "plain.dat": f(R / n)
app = App(DB, wait=12); app.shot("M1-window-after-its-scan"); print(app.texts()); app.close()
cli("backup", DB, d1.root, d2.root, "--scan"); compare("written once more, window scan, backup")
cli("scan", DB, "--bitrot"); cli("need", DB)
cli("restore", DB, "C:/rest")
for p in allf(): 
    q = Path("C:/rest") / p.relative_to(R); print("restored", p.relative_to(R), "same" if q.exists() and h(q) == h(p) else "DIFFERENT / not there")
