#!/usr/bin/env python3
"""Random owner of BRODALF: keeps its own truth, compares every view with it.
usage: model.py SEED STEPS [--stop N] [--big]"""
import csv, fnmatch, json, os, random, re, shutil, signal, subprocess, sys, time, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import b3
WIN = os.name == "nt"
PASS = "correct horse 1"
_h = {}
def h(data):
    if data not in _h: _h[data] = b3.hexd(data)
    return _h[data]
def fh(p):
    try:
        with open(p, "rb") as f: return h(f.read())
    except OSError: return None

class Dv:
    def __init__(s, name, plain=True, hide=False, size=60_000_000, place=False):
        s.name, s.plain, s.hide, s.size, s.place = name, plain, hide, size, place
        s.serial = "WD-WX11%08d" % (abs(hash(name)) % 10**8 if False else sum(map(ord, name)) * 7919)
        s.plugged = False; s.setup = False; s.lost = False; s.gen = 0

class W:
    def __init__(s, base, seed, big=False):
        s.r = random.Random(seed); s.base = base; s.seed = seed; s.step = 0
        s.pc, s.mnt, s.away = [os.path.join(base, d) for d in ("PC", "mnt", "away")]
        for d in (s.pc, s.mnt, s.away): os.makedirs(d)
        s.db = os.path.join(s.pc, "f.brodalf")
        s.dv = {d.name: d for d in (Dv("Red"), Dv("Blue"), Dv("Grey", plain=False), Dv("Vault", plain=False, hide=True), Dv("Small", size=1_300_000))}
        s.unread = False; s.hist = []; s.diffs = collections.OrderedDict(); s.hints = {}
        s.secret = {}         # physical path -> what I did to it, not yet known to the app
        s.snaps = []          # (time, {(root,path): hash})
        s.log = open(os.path.join(base, "transcript.txt"), "w", encoding="utf-8", errors="replace")
        s.S = {}; s.n = 0; s.calls = 0; s.big = big; s.edited = False
    # ---- running it
    def envv(s, **kw):
        e = dict(os.environ)
        e["BRODALF_LOG"] = os.path.join(s.base, "app.log"); e["HOME"] = s.base
        if not WIN:
            hw = [f"{s.pc}=Samsung SSD 990|S6Z1NJ0W1234|500000000000|aaaa-0001|0|dddd-1"]; sp = []; vo = [s.pc]
            for d in s.dv.values():
                p = os.path.join(s.mnt, d.name)
                hw.append(f"{p}=WD {d.name}|{d.serial}|{d.size}|{sum(map(ord,d.name)):04x}-{d.gen:04x}|{100+sum(map(ord,d.name))}|id-{d.name}-{d.gen}"); sp.append(f"{p}={d.size}"); vo.append(p)
                p2 = p + "2"   # a clone of it on another disk
                hw.append(f"{p2}=Toshiba {d.name}2|TS99{sum(map(ord,d.name)):08d}|{d.size}|{sum(map(ord,d.name)):04x}-{d.gen:04x}|{500+sum(map(ord,d.name))}|id2-{d.name}"); sp.append(f"{p2}={d.size}"); vo.append(p2)
            e.update(BRODALF_TEST_HW=";".join(hw), BRODALF_TEST_SPACE=";".join(sp), BRODALF_TEST_VOLUMES=";".join(vo), BRODALF_TEST_MOUNTS=s.mnt)
            if s.unread: e["BRODALF_TEST_UNREADABLE"] = ".lck"
        if not WIN: e["LD_PRELOAD"] = "/home/claude/blind/b2/evidence/nofsync.so"
        e["BRODALF_PASSPHRASE"] = PASS; e["BRODALF_NEW_PASSPHRASE"] = PASS
        for k, v in kw.items():
            if v is None: e.pop(k, None)
            else: e[k] = v
        return e
    def cli(s, *a, js=False, env=None, quiet=False, t=60):
        a = [str(x) for x in a]
        cmd = [CLIP, a[0], s.db] + a[1:] + (["--json"] if js else [])
        p = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env or s.envv(), timeout=t, cwd=s.base)
        o, er = p.stdout.decode("utf-8", "replace").replace("\r\n", "\n"), p.stderr.decode("utf-8", "replace"); s.calls += 1
        if not quiet:
            s.log.write(f"$ {' '.join(a)}{' --json' if js else ''}\n{o}{er}[exit {p.returncode}]\n")
        for l in (o + er).split("\n"):
            m = re.search(r"brodalf-cli .*", l)
            if m:
                k = re.sub(r"/home/\S+|[A-Z]:\\\S+", "P", m.group(0)); s.hints.setdefault(k, s.step)
        if p.returncode < 0 or p.returncode > 5: s.diff("crash", f"{a} exit {p.returncode} {er[-300:]}")
        if js:
            try: return p.returncode, json.loads(o), er
            except Exception as x: s.diff("json", f"{a}: {x}: {o[:200]}"); return p.returncode, None, er
        return p.returncode, o, er
    def diff(s, kind, text):
        L = s.diffs.setdefault(kind, []); L.append((s.step, text))
        s.log.write(f"!!! {kind}: {text}\n")
        if len(L) <= 2: print(f"[{s.seed}/{s.step}] {kind}: {text[:700]}   after: {s.hist[-4:]}", flush=True)
    # ---- the owner's disk
    def roots(s): return [d for d in sorted(s.rt) ]
    def walk(s, top):
        r = {}
        for dp, dn, fn in os.walk(top):
            dn[:] = [d for d in dn if not os.path.islink(os.path.join(dp, d))]
            for f in fn:
                p = os.path.join(dp, f)
                if not os.path.islink(p): r[os.path.relpath(p, top).replace("\\", "/")] = p
        return r
    def content(s):
        s.n += 1; x = s.r.random()
        if x < .08: return b""
        if x < .16 and s._some: return s.r.choice(s._some)
        d = b"%d-%d " % (s.seed, s.n) + s.r.randbytes(s.r.choice((5, 40, 900, 5000)) if x < .93 else 150_000)
        s._some.append(d); s._some = s._some[-20:]; return d
    _some = []
    NAMES = ["a.txt", "b.txt", "Résumé.doc", "photo 1.jpg", "NOTES.md", "x.lck", "draft.wip", "tax (2024).pdf", "data", "ü.txt", "c.txt", "d.log", "e.txt", "z.lck"]
    DIRS = ["sub", "Exports", "2024", "old stuff", "data"]
    def place(s, top):
        d = top
        for _ in range(s.r.choice((0, 0, 1, 1, 2, 3))): d = os.path.join(d, s.r.choice(s.DIRS))
        return d
    def wr(s, p, d):
        try:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.isdir(p): return False
            with open(p, "wb") as f: f.write(d)
            return True
        except OSError: return False
    # ---- expected scan result
    def pats(s):
        _, g, _ = s.cli("skip", js=True, quiet=True); L = [x for x in g["patterns"].split("\n") if x and x[0] != "#"]; r = {}
        for n in s.rt:
            _, q, _ = s.cli("skip", "--root", n, js=True, quiet=True); r[n] = L + [x for x in (q or {}).get("patterns", "").split("\n") if x and x[0] != "#"]
        return r
    @staticmethod
    def skipped(rel, pats):
        parts = rel.split("/")
        for pt in pats:
            do = pt.endswith("/"); q = pt.rstrip("/")
            for i in range(1, len(parts) + 1):
                isdir = i < len(parts)
                if do and not isdir: continue
                if "/" in q:
                    if fnmatch.fnmatch("/".join(parts[:i]), q.lstrip("/")) and q.count("/") - (q[0] == "/") == i - 1: return True
                elif fnmatch.fnmatch(parts[i-1], q): return True
        return False

from checks import Checks
from owner import Owner
class World(Owner, Checks, W): pass

CLIP = os.environ.get("CLIP", "/home/claude/build-cli/brodalf-cli-hw")
def main():
    seed, steps = int(sys.argv[1]), int(sys.argv[2])
    stop = int(sys.argv[sys.argv.index("--stop") + 1]) if "--stop" in sys.argv else None
    base = os.environ.get("BASE", f"/home/claude/blind/b2/w{seed}")
    if os.path.isdir(base): shutil.rmtree(base)
    os.makedirs(base); w = World(base, seed, "--big" in sys.argv)
    t0 = time.time(); w.begin()
    lim = float(os.environ.get("SECS", "110"))
    while w.step < steps and time.time() - t0 < lim:
        w.step += 1
        w.act()
        if w.r.random() < float(os.environ.get('EVERY', '.4')) or not hasattr(w, 'rows'): w.check_views()
        if stop and w.step == stop: break
    print(f"seed {seed}: {w.step} steps, {w.calls} commands, {time.time()-t0:.0f}s; kinds of difference:", {k: len(v) for k, v in w.diffs.items()}, dict(getattr(w,'kn',{})))
    json.dump({"diffs": w.diffs, "hist": w.hist, "hints": w.hints}, open(os.path.join(base, "result.json"), "w"), indent=1, ensure_ascii=False)
if __name__ == "__main__": main()
