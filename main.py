from lab import *
import os, sys, json, traceback, shutil, time, ctypes, subprocess
from ctypes import wintypes
os.environ["CLIP"] = CLI
sys.path.insert(0, str(HERE))
import model, owner, checks
model.CLIP = CLI
from model import World as W0, Dv
k32 = ctypes.WinDLL("kernel32", use_last_error=True); k32.CreateFileW.restype = wintypes.HANDLE
k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]; k32.CloseHandle.argtypes = [wintypes.HANDLE]
VOL = {}
class WW(W0):
    def __init__(s, base, seed):
        super().__init__(base, seed)
        s.dv = {d.name: d for d in (Dv("Red"), Dv("Blue"), Dv("Grey", plain=False), Dv("Vault", plain=False, hide=True))}
        s.fst = {"Red": "ntfs", "Blue": "exfat", "Grey": "exfat", "Vault": "ntfs"}
    def dpath(s, d): return VOL[d.name].root
    def plug(s, d):
        if d.plugged: return
        if d.name not in VOL: VOL[d.name] = Drive(d.name, fs=s.fst[d.name], mb=300)
        else: VOL[d.name].plug()
        d.plugged = True
    def unplug(s, d):
        if d.plugged: VOL[d.name].unplug(); d.plugged = False
    def area(s, d): return super().area(d) if d.plugged else None
    def cli(s, *a, **k):
        H = []
        if s.unread and a[0] in ("scan", "backup"):
            for (n, r), p in s.fs().items():
                if r.endswith(".lck"):
                    x = k32.CreateFileW(p, 0x80000000, 0, None, 3, 0, None)
                    if x: H.append(x)
        try: return super().cli(*a, **k)
        finally:
            for x in H: k32.CloseHandle(x)
    def o_clone(s): pass
    def o_place(s): pass
    def act(s):
        for _ in range(5):
            try: return super().act()
            except PermissionError as x: s.log.write(f"(owner's own step failed: {x})\n"); s.edited = True; s.scan()
            except OSError as x: s.log.write(f"(owner's own step failed: {x})\n"); s.edited = True; s.scan()
tot = {}
def wcase():
    P=Path("C:/Users/Public/Documents/T"); DB=Path("C:/Users/Public/c.brodalf"); (P/"data").mkdir(parents=True)
    for n in ("a","b","c"): (P/"data"/(n+".txt")).write_text(n)
    cli("new",DB,P); cli("scan",DB); R=Drive("Case",fs="ntfs",mb=1200); cli("drive",DB,R.root,"Case"); cli("backup",DB,"Case"); os.remove(P/"data/a.txt"); cli("scan",DB)
    os.rename(P/"data",P/"DATA"); cli("scan",DB)
    for a in (("tree",),("tree","--json"),("deleted",),("search","a.txt"),("versions","T/DATA/a.txt"),("versions","T/data/a.txt"),("versions","T/data/b.txt"),("versions","t/DATA/b.txt"),("restore-plan","--deleted","--path","T/DATA"),("restore","C:/o1","--deleted","--path","T/DATA"),("restore","C:/o2","--deleted","--path","T/DATA/a.txt"),("restore","C:/o3","--path","T/data"),("restore","C:/o4","--deleted"),("deleted-forget","T","DATA/a.txt","--yes"),("status",)): cli(a[0],DB,*a[1:])
    for o in ("o1","o2","o3","o4"): print(o,[str(x) for x in Path("C:/"+o).rglob("*")])
    R.delete()
try: wcase()
except Exception: traceback.print_exc()
for seed in map(int, os.environ.get("SEEDS", "104,105").split(",")):
    base = f"C:\\lab{seed}"; w = None
    try:
        os.makedirs(base); w = WW(base, seed); t0 = time.time(); w.begin()
        while w.step < 400 and time.time() - t0 < 330:
            w.step += 1; w.act()
            if w.r.random() < .4 or not hasattr(w, "rows"): w.check_views()
    except Exception: traceback.print_exc()
    if w:
        print(f"seed {seed}: {w.step} steps, {w.calls} commands; differences", {k: len(v) for k, v in w.diffs.items()}, dict(getattr(w, "kn", {})), flush=True)
        json.dump({"diffs": w.diffs, "hist": w.hist, "hints": w.hints}, open(OUT / f"result{seed}.json", "w", encoding="utf-8"), indent=1, ensure_ascii=False)
        w.log.close(); shutil.copy(os.path.join(base, "transcript.txt"), OUT / f"transcript{seed}.txt")
        for v in list(VOL.values()): v.delete()
        VOL.clear()
