from lab import *
import hashlib, mmap, os, random, shutil, threading, traceback, time, subprocess
W=Path("C:/w"); W.mkdir(exist_ok=True); T0=time.time()
def sha(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        for b in iter(lambda:f.read(1<<20),b""): h.update(b)
    return h.hexdigest()
def step(name):
    def deco(fn):
        print("\n########## "+name+"  t=%.0f"%(time.time()-T0),flush=True)
        try: fn()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return deco
src=Path("C:/pc/Documents"); src.mkdir(parents=True)
rnd=random.Random(5)
for i in range(60):
    p=src/f"d{i%6}"/f"file{i:03}.bin"; p.parent.mkdir(exist_ok=True); p.write_bytes(os.urandom(40_000_000 if i%2==0 else 20000+i))
B=W/"main.brodalf"; blue=Drive("Blue",mb=4000); green=Drive("Green",fs="exfat",mb=4000)
cli("new",B,src); cli("drive",B,blue.root,"Blue"); cli("drive",B,green.root,"Green"); cli("backup",B,"--plugged","--scan"); 
truth={str(p.relative_to(src)):sha(p) for p in src.rglob("*") if p.is_file()}
def checkdest(dst):
    dst=Path(dst); got={str(p.relative_to(dst)):sha(p) for p in dst.rglob("*") if p.is_file()}
    bad=[k for k in got if truth.get(k)!=got[k]]; miss=[k for k in truth if k not in got]; print(f"== RESTORED {dst}: {len(got)} files, wrong {bad[:8]}, missing {len(miss)} {miss[:5]}")
def size(d): return sum(p.stat().st_size for p in Path(d).rglob("*") if p.is_file()) if Path(d).exists() else 0
def during(cmd,when,d,back=None):
    print("$ brodalf-cli",*cmd); q=subprocess.Popen([CLI,*map(str,cmd)],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); t=time.time()
    while q.poll() is None and not when(time.time()-t): time.sleep(.02)
    print("!! pull; still running:",q.poll() is None); d.unplug()
    if back is not None: time.sleep(back); d.plug(); print("!! plugged again")
    try: o=q.communicate(timeout=120)[0]
    except subprocess.TimeoutExpired: q.kill(); o=b"HANG"
    print(o.decode("utf8","replace")); print(f"[exit {q.returncode}] after {time.time()-t:.1f}s")
@step("restore from Blue alone, pulled partway")
def _():
    green.unplug(); blue.unplug(); blue.plug(); during(["restore",B,"C:/r1"],lambda t:size("C:/r1")>150e6,blue); checkdest("C:/r1"); cli("status",B); cli("need",B); blue.plug(); cli("status",B); cli("restore",B,"C:/r1"); checkdest("C:/r1"); cli("need",B)
@step("restore, two drives in, one pulled")
def _():
    green.plug(); blue.unplug(); blue.plug(); during(["restore",B,"C:/r2"],lambda t:size("C:/r2")>150e6,blue); checkdest("C:/r2"); cli("need",B); blue.plug()
@step("restore, a blip: pulled and back after a second")
def _():
    green.unplug(); blue.unplug(); blue.plug(); during(["restore",B,"C:/r3"],lambda t:size("C:/r3")>150e6,blue,1); checkdest("C:/r3"); cli("status",B); cli("restore",B,"C:/r3"); checkdest("C:/r3"); cli("need",B)
@step("check, pulled partway, then a blip")
def _():
    during(["check",B,"Blue"],lambda t:t>.5,blue); cli("status",B); cli("need",B); blue.plug(); cli("status",B); blue.unplug(); blue.plug(); during(["check",B,"Blue"],lambda t:t>.5,blue,1); cli("status",B); cli("need",B); cli("check",B,"Blue"); cli("status",B)
@step("backup, pulled partway")
def _():
    for i in range(20): (src/f"new{i}.bin").write_bytes(os.urandom(30_000_000))
    truth.update({str(p.relative_to(src)):sha(p) for p in src.glob("new*")})
    cli("scan",B); f0=shutil.disk_usage(blue.root).free
    during(["backup",B,"Blue"],lambda t:shutil.disk_usage(blue.root).free<f0-200e6,blue); cli("status",B); cli("need",B); blue.plug(); cli("need",B); cli("backup",B,"Blue"); cli("check",B,"Blue"); cli("restore",B,"C:/r4"); checkdest("C:/r4")
@step("in-place small burst backed up, then a big one, plain restore (Windows CLI)")
def _():
    s=Path("C:/pc2/Notes"); s.mkdir(parents=True); D2=W/"two.brodalf"
    for i in range(100): (s/f"n{i}.txt").write_text(f"note {i} good\n"*5)
    cli("new",D2,s,quiet=True); cli("drive",D2,blue.root,"Blue2",quiet=True); cli("backup",D2,blue.root,"--scan"); time.sleep(3)
    for i in range(12): (s/f"n{i}.txt").write_bytes(os.urandom(200))
    cli("backup",D2,blue.root,"--scan"); time.sleep(3)
    for i in range(20,90): (s/f"n{i}.txt").write_bytes(os.urandom(200))
    cli("backup",D2,blue.root,"--scan"); cli("restore-plan",D2); cli("restore",D2,"C:/n1"); 
    bad=[p.name for p in Path("C:/n1").rglob("*.txt") if not p.read_bytes().startswith(b"note ")]; print("== TRUTH plain restore: encrypted files given back:",sorted(bad))
    cli("restore",D2,"C:/n2","--changed"); bad=[p.name for p in Path("C:/n2").rglob("*.txt") if not p.read_bytes().startswith(b"note ")]; print("== TRUTH --changed: encrypted given back:",bad, len(list(Path("C:/n2").rglob("*.txt"))))
print("total",time.time()-T0)
