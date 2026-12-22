from lab import *
import random,hashlib,traceback,shutil,msvcrt
W=Path("C:/work"); W.mkdir(exist_ok=True); H=W/"Home"; DB=W/"my.brodalf"; R=random.Random(5)
def step(name):
    def d(f):
        print("\n=================",name)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
H.mkdir()
for n in ("notes.db","grows.log","samesize.vhd","locked.pst","fsync.dat","mapped.bin"): (H/n).write_bytes(R.randbytes(500000))
for i in range(5): (H/f"doc {i}.txt").write_bytes(R.randbytes(5000))
red=Drive("Red",mb=1500); blue=Drive("Blue",mb=1500)
cli("new",DB,H); cli("scan",DB); cli("drive",DB,red.root,"Red"); cli("drive",DB,blue.root,"Blue"); cli("backup",DB,"--plugged"); cli("need",DB)
def sha(p): return hashlib.sha256(open(p,"rb").read()).hexdigest()
def truth():
    for p in sorted(H.iterdir()):
        try: h=sha(p)
        except OSError as e: print("TRUTH",p.name,"cannot read:",e); continue
        on=[d.label for d in (red,blue) if any(sha(q)==h for q in Path(d.root,"BRODALF").rglob("*") if q.is_file())]
        if len(on)<2: print("TRUTH",p.name,"as it is now is on",on)
fs={}
@step("programs hold files open and write to them; the files are readable by others")
def _():
    time.sleep(2)
    f=fs["notes.db"]=open(H/"notes.db","r+b",buffering=0); f.write(b"page one changed")
    f=fs["grows.log"]=open(H/"grows.log","ab",buffering=0); f.write(b"line\n"*200000)
    f=fs["fsync.dat"]=open(H/"fsync.dat","r+b",buffering=0); f.write(b"changed and flushed"); os.fsync(f.fileno())
    print(subprocess.run(["cmd","/c","dir",str(H)],capture_output=True,text=True).stdout)
    for n in fs: s=os.stat(H/n); print("os.stat",n,s.st_size,time.ctime(s.st_mtime))
    cli("scan",DB); cli("need",DB); cli("at-risk",DB); cli("backup",DB,"--plugged"); cli("status",DB); truth()
    time.sleep(20); print("20 s later, still open"); cli("scan",DB); cli("need",DB); cli("backup",DB,"--plugged","--scan"); truth()
@step("window with the files open")
def _():
    a=App(DB,wait=9); a.shot("open-files"); a.close()
@step("bitrot with files open")
def _():
    cli("scan",DB,"--bitrot"); cli("need",DB); cli("at-risk",DB); cli("backup",DB,"--plugged"); truth()
@step("shadow copy scan with files open")
def _(): cli("scan",DB,"--shadow-copy"); cli("need",DB)
@step("closed")
def _():
    for f in fs.values(): f.close()
    cli("scan",DB); cli("need",DB); cli("backup",DB,"--plugged"); truth(); cli("need",DB)
@step("known-changed file with a byte range locked")
def _():
    p=H/"locked.pst"; b=bytearray(p.read_bytes()); b[:5]=b"mail!"; p.write_bytes(b); f=open(p,"r+b"); msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,1000)
    cli("scan",DB); cli("need",DB); cli("at-risk",DB); cli("backup",DB,"Red"); cli("scan",DB,"--shadow-copy"); cli("need",DB); cli("backup",DB,"Red","--scan","--shadow-copy"); cli("need",DB); truth()
    a=App(DB,wait=9); a.shot("locked"); a.close()
    f.seek(0); msvcrt.locking(f.fileno(),msvcrt.LK_UNLCK,1000); f.close(); cli("scan",DB); cli("need",DB); cli("backup",DB,"--plugged"); truth()
@step("deny rights, then read-only drive")
def _():
    print(ps(f'icacls "{H}\\doc 1.txt" /deny "*S-1-1-0:(R)"')); (H/"doc 2.txt").write_bytes(b"x"*99); cli("scan",DB); cli("need",DB); cli("scan",DB,"--shadow-copy")
    print(ps(f'icacls "{H}\\doc 1.txt" /remove:d "*S-1-1-0"')); cli("scan",DB)
    print(ps(f"Set-Partition -DriveLetter {red.letters[0]} -IsReadOnly $true")); cli("preview",DB,"Red"); cli("backup",DB,"Red"); cli("need",DB); cli("status",DB,"Red"); cli("backup",DB,"--plugged"); cli("need",DB); cli("at-risk",DB)
    print(ps(f"Set-Partition -DriveLetter {red.letters[0]} -IsReadOnly $false")); cli("backup",DB,"Red"); cli("need",DB)
