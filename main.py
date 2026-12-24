from lab import *
import hashlib, mmap, traceback, re
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def mm(p, flush=True):
    with open(p, "r+b") as f:
        m = mmap.mmap(f.fileno(), 0); m[100:120] = os.urandom(20)
        if flush: m.flush()
        m.close()
def net(p): print(ps(f"$f=[IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile('{p}'); $a=$f.CreateViewAccessor(); $r=[Guid]::NewGuid().ToByteArray(); $a.WriteArray(200,$r,0,16); $a.Flush(); $a.Dispose(); $f.Dispose()"))
def go(f, *a):
    try: return f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
B = Drive("Bak", mb=3000)
def case(name, root, run=cli):
    print(f"\n######## {name}"); R = Path(root) / "Data"; R.mkdir(parents=True, exist_ok=True); fs = {n: R / (n + ".dat") for n in ("flush", "noflush", "dotnet", "quiet", "other")}
    for p in fs.values(): p.write_bytes(os.urandom(200000))
    db = Path("C:/lab-map") / (re.sub(r"\W", "", name) + ".brodalf"); db.parent.mkdir(exist_ok=True); ps("icacls C:\\lab-map /grant Everyone:(OI)(CI)F"); ps(f"icacls '{R}' /grant 'Everyone:(OI)(CI)F'")
    run("new", db, R); run("drive", db, B.root, name[:12], "--new", quiet=True); run("scan", db); time.sleep(1); ps(f"Write-VolumeCache {str(R)[0]}"); print("settle"); run("scan", db)
    for rnd in range(2):
        mm(fs["flush"]); mm(fs["noflush"], False); net(fs["dotnet"]); ps(f"Write-VolumeCache {str(R)[0]}"); time.sleep(1)
        print(f"--- three changed through memory, round {rnd+1}"); run("scan", db); run("scan", db)
    mm(fs["flush"]); ps(f"Write-VolumeCache {str(R)[0]}"); print("--- one changed, bit-rot scan"); run("scan", db, "--bitrot")
    return R, db, fs
J = Drive("Journal"); print(ps(f"fsutil usn createjournal m=33554432 a=8388608 {J.root[:2]}"))
N = Drive("NoJournal")
go(case, "C", "C:/lab-c"); go(case, "with a journal", J.root)
r = go(case, "without a journal", N.root)
try:
    F = Drive("Refs", fs="refs", mb=3000); print(ps(f"fsutil usn createjournal m=33554432 a=8388608 {F.root[:2]}")); go(case, "ReFS", F.root)
except Exception as e: print("refs:", e)
# as an ordinary user
print(ps("$p=ConvertTo-SecureString 'Lab-pass-9431!' -AsPlainText -Force; New-LocalUser labuser -Password $p | out-null; Add-LocalGroupMember -Group Users -Member labuser; net localgroup Administrators"))
ps(f"icacls '{HERE}' /grant 'Everyone:(OI)(CI)RX' /T")
def as_user(*a, quiet=False):
    o = Path("C:/lab-map/o.txt"); e = Path("C:/lab-map/e.txt")
    for x in (o, e): x.write_text("")
    args = " ".join('"%s"' % x for x in map(str, a)).replace("'", "''")
    out = ps(f"$p=ConvertTo-SecureString 'Lab-pass-9431!' -AsPlainText -Force; $c=New-Object PSCredential('labuser',$p); $x=Start-Process -FilePath '{CLI}' -ArgumentList '{args}' -Credential $c -WorkingDirectory C:\\lab-map -Wait -PassThru -WindowStyle Hidden -RedirectStandardOutput {o} -RedirectStandardError {e}; $x.ExitCode")
    print("$ (labuser)", *a); print(o.read_text("utf-8", "replace"), e.read_text("utf-8", "replace"), "exit", out)
go(case, "ordinary user", "C:/lab-u", as_user)
def cost():
    R = Path("C:/lab-many")
    for i in range(500):
        d = R / f"d{i:03}"; d.mkdir(parents=True)
        for k in range(200): (d / f"file {k:03}.txt").write_bytes(b"%d %d" % (i, k) * 40)
    db = Path("C:/lab-map/many.brodalf"); cli("new", db, R); cli("scan", db)
    for _ in range(6):
        t = time.time(); cli("scan", db, quiet=True); print(f"unchanged scan {time.time()-t:.2f} s")
go(cost)
