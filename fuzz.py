"""Random months of use of brodalf-cli with an own record of the bytes.
fuzz.py <seed> <steps> <workdir> [plain|enc|mixed]   Linux (root). On Windows: run_windows(seed, steps)"""
import csv, hashlib, io, json, os, random, shutil, signal, subprocess, sys, time, unicodedata
WIN = os.name == "nt"
ENV = {}
PASS = "correct horse battery"
def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""): h.update(b)
    return h.hexdigest()
def lp(p): return "\\\\?\\" + os.path.abspath(p) if WIN else p
def tree(r):
    o = {}
    for d, _, fs in os.walk(lp(r)):
        for f in fs:
            p = os.path.join(d, f); k = os.path.relpath(p, lp(r)).replace("\\", "/")
            try: o[k] = sha(p)
            except OSError as e: o[k] = "ERR %s" % e
    return o
class Bug(Exception): pass

class LDrive:
    n = 0
    def __init__(s, W, name, fs, mb):
        LDrive.n += 1; s.id = LDrive.n; fs = "ext4"; s.W, s.name, s.fs, s.mb = W, name, fs, mb
        s.img = f"{W}/{name}.img"; subprocess.run(["truncate", "-s", f"{mb}M", s.img], check=True)
        subprocess.run(["mkfs.ext4", "-q", s.img] if fs == "ext4" else ["mkfs.vfat", "-F", "32", s.img], check=True, stdout=subprocess.DEVNULL)
        s.slot = name; s.on = False; s.plug()
    @property
    def root(s): return f"{s.W}/m/{s.slot}"
    def plug(s, slot=None):
        if s.on: return
        if slot: s.slot = slot
        os.makedirs(s.root)
        o = ["-o", "loop,utf8=1"] if s.fs == "vfat" else ["-o", "loop"]
        subprocess.run(["mount", *o, s.img, s.root], check=True); s.on = True
    def unplug(s):
        if not s.on: return
        for i in range(20):
            if subprocess.run(["umount", s.root], stderr=subprocess.DEVNULL).returncode == 0: break
            time.sleep(.2)
        else: raise RuntimeError("umount")
        os.rmdir(s.root); s.on = False
    def yank(s, proc):
        """the disk as it is this instant, then the program dies with it"""
        proc.send_signal(signal.SIGSTOP); subprocess.run(["cp", "--sparse=always", s.img, s.img + ".y"], check=True)
        proc.kill(); proc.wait(); s.unplug(); os.replace(s.img + ".y", s.img)
        subprocess.run(["e2fsck", "-p", s.img] if s.fs == "ext4" else ["fsck.vfat", "-a", s.img], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    def delete(s): s.unplug(); os.unlink(s.img)

class WDrive:
    n = 0
    def __init__(s, W, name, fs, mb):
        import lab
        WDrive.n += 1; s.id = WDrive.n; s.name, s.fs, s.mb = name, fs, mb; s.d = lab.Drive(name, fs=fs, mb=mb); s.on = True; s.lab = lab
    @property
    def root(s): return s.d.root
    def plug(s, slot=None):
        if s.on: return
        s.d.plug(); s.on = True
        if slot:
            new = [c for c in {1: "EM", 2: "FN", 3: "IO", 0: "JP"}[s.id % 4] if not os.path.exists(c + ":\\") and c != s.d.letters[0]][0]
            s.lab.ps(f"Set-Partition -DriveLetter {s.d.letters[0]} -NewDriveLetter {new}")
            for _ in range(40):
                if os.path.exists(new + ":\\"): break
                time.sleep(.25)
            s.d.letters[0] = new
    def unplug(s):
        if s.on: s.d.unplug(); s.on = False
    def yank(s, proc): s.unplug(); s.after = proc.wait(400)
    def delete(s): s.d.delete(); s.on = False

class Fuzz:
    def __init__(s, seed, W, cli, mode="mixed", hw=True, log=None):
        s.R = random.Random(seed); s.seed = seed; s.W = W; s.cli = cli; s.mode = mode; s.hw = hw and not WIN
        s.bugs = []; s.log = log or open(os.path.join(W, "log.txt"), "w", encoding="utf-8"); s.day = 0; s.stepn = 0
        s.pc = os.path.join(W, "pc"); s.roots = {}
        for r in ("Documents", "Pictures", "Music"):
            s.roots[r] = os.path.join(s.pc, r); os.makedirs(s.roots[r])
        s.db = os.path.join(W, "home.brodalf"); s.drives = []; s.lost = set(); s.serial = 0; s.hist = {}; s.enc = set(); s.dirty = {}
        s.snap = {}; s.onto = {}; s.scanned = None; s.times = []; s.corrupt = {}; s.n_claims = 0; s.stats = {}; s.fuzzy = set()
        s.tick = 0
    def p(s, *a): print(*a, file=s.log, flush=True)
    def bug(s, what):
        m = f"!!! seed {s.seed} step {s.stepn} day {s.day}: {what}"; s.bugs.append(m); s.p(m); print(m, flush=True)
    def env(s):
        e = dict(os.environ); e.update(BRODALF_PASSPHRASE=PASS, BRODALF_NEW_PASSPHRASE=PASS, BRODALF_LOG=os.path.join(s.W, "app.log"))
        if s.hw:
            e["BRODALF_TEST_CLOCK"] = str(s.day * 86400)
            h = [f"{s.W}=PCDISK|PC1|500000000000|PCVOL|8:0|pcdisk"]
            for d in s.drives:
                if d.on: h.append(f"{d.root}=USB{d.id}|SER{d.id}|{d.mb<<20}|VOL{d.id}|9:{d.id}|disk{d.id}")
            e["BRODALF_TEST_HW"] = ";".join(h); e["BRODALF_TEST_MOUNTS"] = f"{s.W}/m"
        return e
    def run(s, *a, js=True, popen=False, t=300):
        a = [str(x) for x in a] + (["--json"] if js else [])
        if popen: return subprocess.Popen([s.cli, *a], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=s.env())
        t0 = time.time()
        r = subprocess.run([s.cli, *a], stdin=subprocess.DEVNULL, capture_output=True, env=s.env(), timeout=t)
        out, err = r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace")
        s.p(f"$ {' '.join(a)}  [exit {r.returncode}] {time.time()-t0:.1f}s\n{(out if len(out)<1500 else out[:1500]+'...')}\n{err[-1500:]}")
        if r.returncode < 0 or r.returncode > 5 and r.returncode != 130: s.bug(f"crash? exit {r.returncode} from {a}")
        j = None
        if js:
            try: j = json.loads(out)
            except Exception: j = None
        return r.returncode, j, out + err
    # ---- the person's files
    def pcsnap(s): return {(r, k): v for r, d in s.roots.items() for k, v in tree(d).items()}
    def now(s): return time.time() + s.day * 86400 if s.hw else time.time()
    def write(s, r, k, data=None):
        s.serial += 1
        if data is None:
            n = s.R.choice([0, 10, 300, 4000, 60000, 60000, 300000, 2000000])
            data = (f"{r}/{k} serial {s.serial} ".encode() + s.R.randbytes(n)) if n else (b"" if s.R.random() < .3 else f"tiny {s.serial}".encode())
        p = os.path.join(s.roots[r], *k.split("/")); os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f: f.write(data)
        s.tick += 3
        t = s.now() - s.R.choice([0, 100, 86400 * 30, 86400 * 900]) if s.R.random() < .5 else s.now(); 
        os.utime(p, (t, t + s.tick % 50))
    def name(s):
        R = s.R; b = R.choice(["letter", "tax 2025", "Rechnung Müller", "photo", "Año nuevo", "résumé", "notes", "日本", "x" * 120, "report.final", "a'b & c", "100% (copy)", "semi;colon", "plan [1]", "IMG"]) + str(R.randint(1, 99))
        if R.random() < .05: b = unicodedata.normalize("NFD", b)
        e = R.choice([".txt", ".jpg", ".pdf", "", ".v2.txt", ".tar.gz", ".bdenc", ".JPG"])
        ds = R.choice(["", "", "2024/", "2024/Summer trip/", "Work/Älter/", "Work/", ".versions/", "deep/er/and/deeper/"])
        return ds + b + e
    def edit(s, n):
        R = s.R; st = {}
        for _ in range(n):
            files = [(r, k) for r, d in s.roots.items() for k in tree_names(d)]
            c = R.random()
            try:
                if c < .35 or len(files) < 25: s.write(R.choice(list(s.roots)), s.name()); st["new"] = st.get("new", 0) + 1
                elif c < .6: s.write(*R.choice(files)); st["edit"] = st.get("edit", 0) + 1
                elif c < .7:
                    r, k = R.choice(files); r2 = R.choice(list(s.roots)); k2 = s.name() if R.random() < .7 else k
                    q = os.path.join(s.roots[r2], *k2.split("/"))
                    if not os.path.exists(q):
                        os.makedirs(os.path.dirname(q), exist_ok=True); os.replace(os.path.join(s.roots[r], *k.split("/")), q); st["move"] = st.get("move", 0) + 1
                elif c < .76:  # rename a folder
                    ds = sorted({(r, k.rsplit("/", 1)[0]) for r, k in files if "/" in k})
                    if ds:
                        r, d = R.choice(ds); q = os.path.join(s.roots[r], *d.split("/")); q2 = q + R.choice([" old", "2", " (2)"])
                        if not os.path.exists(q2): os.replace(q, q2); st["mvdir"] = st.get("mvdir", 0) + 1
                elif c < .8:  # change case
                    r, k = R.choice(files); q = os.path.join(s.roots[r], *k.split("/")); q2 = os.path.join(os.path.dirname(q), os.path.basename(q).swapcase())
                    if WIN or not os.path.exists(q2): os.rename(q, q2); st["case"] = st.get("case", 0) + 1
                elif c < .87:  # a copy of a file
                    r, k = R.choice(files); r2 = R.choice(list(s.roots)); q = os.path.join(s.roots[r2], *s.name().split("/"))
                    os.makedirs(os.path.dirname(q), exist_ok=True)
                    if not os.path.exists(q): shutil.copy2(os.path.join(s.roots[r], *k.split("/")), q); st["copy"] = st.get("copy", 0) + 1
                elif c < .9 and len(files) > 3:  # swap two files' names
                    (r, k), (r2, k2) = R.sample(files, 2); q, q2 = os.path.join(s.roots[r], *k.split("/")), os.path.join(s.roots[r2], *k2.split("/"))
                    os.replace(q, q + ".swp"); os.replace(q2, q); os.replace(q + ".swp", q2); st["swap"] = st.get("swap", 0) + 1
                else: r, k = R.choice(files); os.unlink(os.path.join(s.roots[r], *k.split("/"))); st["del"] = st.get("del", 0) + 1
            except OSError as e: s.p("edit", e)
        for (r, k), h in s.pcsnap().items(): s.hist.setdefault((r, k), set()).add(h)
        s.p("edits", st)
    # ---- the truth
    def snapdrives(s, cut=False):
        for d in s.drives:
            if d.on:
                t = {k: v for k, v in tree(os.path.join(d.root, "BRODALF")).items() if not k.endswith(".brodalf-tmp")}
                old = s.snap.get(d.name, {})
                for k, v in old.items():
                    if k not in t:
                        if v in t.values() and k in s.moved.get(d.name, set()): continue
                        s.bug(f"drive {d.name}: file gone: {k}")
                    elif t[k] != v and (d.name, k) not in s.okchange and k not in s.moved.get(d.name, set()):
                        s.bug(f"drive {d.name}: file rewritten: {k}")
                s.snap[d.name] = t
        s.okchange = set()
    moved = {}; okchange = set()
    def bytes_on(s, d): return set(v for k, v in s.snap.get(d.name, {}).items() if (d.name, k) not in s.corrupt)
    def pcsame(s, before, what):
        after = s.pcsnap()
        if after != before:
            df = {k: (before.get(k), after.get(k)) for k in set(before) | set(after) if before.get(k) != after.get(k)}
            s.bug(f"PC files changed by {what}: {list(df.items())[:3]} ({len(df)})")
    def claims(s, fresh=True):
        """what the app says of each file against the bytes on every drive"""
        f = os.path.join(s.W, "list.csv"); rc, _, o = s.run("export", s.db, f, "--replace", "--yes", js=False)
        if rc: s.bug("export failed: " + o[-300:]); return
        rows = list(csv.reader(io.StringIO(open(f, encoding="utf-8-sig").read())))[1:]
        inv = {os.path.normpath(p): r for r, p in s.roots.items()}; seen = set(); short = 0; D = {d.name: d for d in s.drives}; under = 0
        for folder, file, size, mod, deleted, nv, on, cnt in rows:
            if deleted != "no": continue
            k = (inv.get(os.path.normpath(folder)), file.replace("\\", "/")); seen.add(k); h = s.scanned.get(k)
            if h is None: s.bug(f"lists a file that is not in the folder: {k}"); continue
            names = [x.strip() for x in on.split(";")] if ";" in on else [x.strip() for x in on.split(",")]
            names = [x for x in names if x]; good = [n for n in names if "(" not in n]; s.n_claims += len(good)
            for n in good:
                if n not in D: s.bug(f"unknown drive {n!r} in {on!r}"); continue
                if n in s.lost: s.bug(f"{k} counted on lost drive {n}")
                if n in s.enc: continue
                if h not in s.bytes_on(D[n]): s.bug(f"SAYS SAFE BUT IS NOT: {k} on {n}: its bytes are not on that drive")
            if len(good) != int(cnt): s.p("count differs", k, on, cnt)
            if int(cnt) < s.target: short += 1
            truth = [n for n in D if n not in s.lost and n not in s.enc and h in s.bytes_on(D[n]) and n not in good]
            under += bool(truth)
        for k in s.scanned:
            if k not in seen: s.bug(f"not listed at all: {k}")
        rc, j, _ = s.run("at-risk", s.db)
        if j and "files_at_risk" in j and j["files_at_risk"] != short: s.bug(f"at-risk says {j['files_at_risk']}, the list says {short}")
        if j and j.get("files_at_risk") == 0 and rc == 0: s.stats["safe"] = s.stats.get("safe", 0) + 1
        s.p(f"claims ok-ish: {len(seen)} files, {short} short, {under} with bytes there but not counted")
    # ---- what the person does
    def scan(s):
        b = s.pcsnap(); rc, j, o = s.run("scan", s.db); s.pcsame(b, "scan"); s.scanned = b
        if j is None or rc not in (0, 2): s.bug(f"scan exit {rc}: {o[-300:]}")
        elif j["files_seen"] != len(b): s.bug(f"scan saw {j['files_seen']} of {len(b)}")
        s.times.append((s.day, s.now(), dict(b)))
        return rc
    def backup(s, ds, cut=None):
        b = s.pcsnap(); a = ["backup", s.db, *[d.root for d in ds]]
        if s.R.random() < .3 and len(ds) > 1: a.append("--parallel")
        if s.R.random() < .5 or s.mass: a.append("--accept-changes")
        if s.R.random() < .3: a.append("--scan"); s.scanned = b
        if cut:
            pr = s.run(*a, js=False, popen=True); time.sleep(s.R.random() * cut)
            alive = pr.poll() is None; w = s.R.choice(["kill", "yank"]) if alive else "none"; s.p("cut", w)
            if w == "kill": pr.kill(); pr.wait()
            elif w == "yank": d = s.R.choice(ds); d.yank(pr); s.cutyank.add(d.name); d.plug(); s.snapdrives(); d.unplug()
            else: pr.wait()
            s.stats["cut-" + w] = s.stats.get("cut-" + w, 0) + 1
            time.sleep(.3); s.pcsame(b, "cut backup"); s.snapdrives(); return
        rc, j, o = s.run(*a); s.pcsame(b, "backup"); s.snapdrives()
        if "cut short" in s.run("status", s.db, js=False)[2] and rc == 0: s.stats["stillcut"] = s.stats.get("stillcut", 0) + 1; s.p("STILL CUT SHORT after a backup that ended 0")
        if isinstance(j, dict) and "backup" in j: j = j["backup"]
        if rc == 0 and j is not None and len(ds) == 1 and ds[0].name not in s.enc:
            if not s.jget(j, "files_no_room"): s.byhand(ds[0])
            on = s.bytes_on(ds[0]); miss = [k for k, h in s.scanned.items() if h not in on]
            if miss and not s.jget(j, "files_no_room"): s.bug(f"backup to {ds[0].name} ended 0, {len(miss)} files not on it: {miss[:3]}")
        s.stats[f"backup-{rc}"] = s.stats.get(f"backup-{rc}", 0) + 1
        if rc == 5: s.mass = True
        elif rc == 0: s.mass = False
        return rc, j
    def byhand(s, d):
        """the files copied off a plain drive by its own list, without BRODALF"""
        import glob, re
        b = glob.glob(os.path.join(d.root, "BRODALF", "*-*-*-*-*")); 
        if len(b) != 1: return
        ls = sorted(glob.glob(os.path.join(b[0], "newest-copies-r*.txt")), key=lambda x: int(re.search(r"-r(\d+)", os.path.basename(x)).group(1)))
        if not ls: s.bug("no list of newest copies"); return
        m = {}; root = None; gone = False
        for l in open(ls[-1], encoding="utf-8-sig").read().splitlines():
            if l.startswith("== "): root = l[3:].split(" (from ")[0]; gone = False
            elif l.startswith("Deleted from the PC"): gone = True
            elif l.count("\t") == 2 and not gone and root: k, q, _ = l.split("\t"); m[(root, k.replace("\\", "/"))] = q.replace("\\", "/")
        pre = os.path.basename(b[0]) + "/"; bad = []
        for k, h in s.scanned.items():
            q = m.get(k, "/".join(k))
            if s.snap[d.name].get(pre + q) != h: bad.append((k, q))
        s.stats["byhand"] = s.stats.get("byhand", 0) + 1
        if bad: s.bug(f"by the drive's own list {len(bad)} files are not where it says: {bad[:3]}")
    mass = False; target = 2
    def jget(s, j, k): return (j or {}).get(k, 0) if isinstance(j, dict) else sum(x.get(k, 0) for x in j if isinstance(x, dict))
    def full_new(s):
        dest = os.path.join(s.W, "restored"); shutil.rmtree(lp(dest), ignore_errors=True)
        b = s.pcsnap(); con = [d for d in s.drives if d.on]
        rc, j, o = s.run("restore", s.db, dest); s.pcsame(b, "restore elsewhere"); s.snapdrives()
        if not isinstance(j, dict) or "files_restored" not in j:
            s.p("restore said", rc); 
            if con and s.scanned: s.stats["restore-none"] = s.stats.get("restore-none", 0) + 1
            return
        got = tree(dest); exp = {f"{r}/{k}": h for (r, k), h in s.scanned.items()}
        extra = [k for k in got if k not in exp]; wrong = [k for k in got if k in exp and got[k] != exp[k]]; miss = [k for k in exp if k not in got]
        older = j["files_older_version"]
        s.p(f"full restore: {len(got)} got, {len(miss)} missing, {len(wrong)} other contents, older said {older}")
        if extra: s.bug(f"restore gave unasked files {extra[:3]}")
        if len(wrong) != older: s.bug(f"restore: {len(wrong)} files with other contents, it says {older} older: {wrong[:3]}")
        for k in wrong:
            r, f = k.split("/", 1)
            if got[k] not in s.hist.get((r, f), set()): 
                # an older version under an earlier name
                if not any(got[k] in v for v in s.hist.values()): s.bug(f"restore gave bytes that were never yours: {k}")
        said = sum(j[x] for x in ("files_offline", "files_no_copy", "files_need_passphrase", "files_failed", "files_retired", "files_no_good_copy", "files_no_room", "files_cannot_write"))
        if len(miss) != said: s.bug(f"restore: {len(miss)} missing, it accounts for {said}: {miss[:4]}")
        if rc == 0 and (miss or wrong): s.bug("restore ended 0 with files missing")
        on = set().union(*[s.bytes_on(d) for d in con if d.name not in s.enc]) if con else set()
        cb = [k for k in miss + wrong if exp[k] in on]
        if cb:
            for k in cb[:3]: s.p("   its bytes are at", [(d.name, q) for d in con for q, h in s.snap[d.name].items() if h == exp[k]]); s.run("versions", s.db, *k.split("/", 1), js=False)
        if cb: s.bug(f"restore did not give back {len(cb)} files whose bytes ARE on plugged-in drives: {cb[:3]}")
        s.stats["fullrestore"] = s.stats.get("fullrestore", 0) + 1
    def enc_proof(s):
        """an encrypted drive alone must give back what the list says it holds"""
        con = [d for d in s.drives if d.on]; e = [d for d in con if d.name in s.enc and d.name not in s.lost]
        if not e: return
        e = e[0]; off = [d for d in con if d is not e]
        for d in off: d.unplug()
        s.full_new(); f = os.path.join(s.W, "list.csv"); s.run("export", s.db, f, "--replace", "--yes", js=False)
        inv = {os.path.normpath(p): r for r, p in s.roots.items()}; got = tree(os.path.join(s.W, "restored")); n = 0
        for row in list(csv.reader(io.StringIO(open(f, encoding="utf-8-sig").read())))[1:]:
            if row[4] != "no": continue
            k = (inv[os.path.normpath(row[0])], row[1].replace("\\", "/"))
            if e.name in [x.strip() for x in row[6].replace(";", ",").split(",")]:
                n += 1
                if got.get("/".join(k)) != s.scanned.get(k) and not (e.name in s.encbad): s.bug(f"SAYS SAFE BUT IS NOT: {k} on encrypted {e.name}")
        s.p("encrypted drive alone gave", n)
        for d in off: d.plug()
    encbad = set(); cutyank = set()
    def in_place(s):
        """files or a whole folder gone, back into the original place, one drive first, then the others"""
        s.scan(); before = s.pcsnap(); R = s.R; r = R.choice(list(s.roots)); ks = [k for q, k in before if q == r]
        if not ks: return
        whole = R.random() < .4; gone = ks if whole else R.sample(ks, min(len(ks), R.randint(1, 12)))
        for k in gone: os.unlink(os.path.join(s.roots[r], *k.split("/")))
        if whole and R.random() < .5: shutil.rmtree(s.roots[r]); s.p("whole root gone", r)
        keep = R.sample([k for k in ks if k not in gone], min(3, len(ks) - len(gone))); mine = {}
        for k in keep: s.write(r, k); mine[k] = sha(os.path.join(s.roots[r], *k.split("/"))); s.hist.setdefault((r, k), set()).add(mine[k])
        con = [d for d in s.drives if d.on and d.name not in s.lost]; R.shuffle(con)
        mid = R.random() < .5
        for d in con: d.unplug()
        for i, d in enumerate(con):
            d.plug(); rc, j, o = s.run("restore", s.db, s.roots[r], "--root", r); s.p("in place, drive", d.name, rc)
            if i == 0 and mid and len(con) > 1:
                rc, j, o = s.run("scan", s.db); s.p("scan between", rc, j)
                if s.R.random() < .6: s.scanned = s.pcsnap(); s.run("backup", s.db, d.root, "--accept-changes"); s.snapdrives(); s.stats["backup-between"] = s.stats.get("backup-between", 0) + 1
        s.snapdrives(); after = s.pcsnap()
        for k in keep:
            if after.get((r, k)) != mine[k]: s.bug(f"restore in place OVERWROTE an edited file {r}/{k}")
        for q, h in before.items():
            if q[0] != r and after.get(q) != h: s.bug(f"restore in place touched {q}")
        on = set().union(*[s.bytes_on(d) for d in con if d.name not in s.enc]) if con else set(); nb = 0
        for k in gone:
            h = before[(r, k)]; g = after.get((r, k))
            if g == h: nb += 1; continue
            if h in on: s.bug(f"restore in place did not bring {r}/{k} back (got {g and g[:8]}) though its bytes are on a drive")
        for q in after:
            if q not in before: s.bug(f"restore in place left an extra file {q}")
        s.p(f"in place: {len(gone)} gone, {nb} back as they were"); s.stats["inplace"] = s.stats.get("inplace", 0) + 1
        if WIN: pass
        else:
            for k in gone:   # the originals' owner puts what never had a copy back
                if (r, k) not in after: s.p("lost for good (never copied)", k)
        s.scan(); s.claims()
    def one(s):
        """a file, a folder, a version, the deleted ones"""
        R = s.R; dest = os.path.join(s.W, "one"); shutil.rmtree(lp(dest), ignore_errors=True)
        if not s.scanned: return
        r, k = R.choice(sorted(s.scanned)); on = set().union(set(), *[s.bytes_on(d) for d in s.drives if d.on and d.name not in s.enc])
        rc, j, o = s.run("restore", s.db, dest, "--path", f"{r}/{k}"); got = tree(dest)
        if s.scanned[(r, k)] in on and (rc != 0 or list(got.values()) != [s.scanned[(r, k)]]): s.bug(f"restore of one file {r}/{k}: exit {rc}, got {got}")
        if rc == 0 and list(got.values()) != [s.scanned[(r, k)]]: s.bug(f"restore of one file {r}/{k} said fine, got {got}")
        shutil.rmtree(lp(dest), ignore_errors=True)
        rc, j, o = s.run("versions", s.db, r, k)
        for v in (j or []):
            if v.get("connected") and v.get("copy") == "ok":
                shutil.rmtree(lp(dest), ignore_errors=True); rc, _, o = s.run("restore-version", s.db, r, k, v["version"], dest, js=False); g = list(tree(dest).values())
                if rc or len(g) != 1: s.bug(f"restore-version {r}/{k} v{v['version']}: exit {rc} {len(g)} files")
                elif not any(g[0] in h for h in s.hist.values()): s.bug(f"restore-version {r}/{k} v{v['version']} gave foreign bytes")
        shutil.rmtree(lp(dest), ignore_errors=True)
        rc, j, o = s.run("restore", s.db, dest, "--deleted"); got = tree(dest)
        for k, h in got.items():
            if not any(h in x for x in s.hist.values()): s.bug(f"deleted restore gave foreign bytes {k}")
        s.stats["one"] = s.stats.get("one", 0) + 1
    def back_in_time(s):
        c = [t for t in s.times[:-1] if t[0] < s.day - 1]
        if not c or not s.hw: return
        i = s.R.randrange(len(c)); day, t, snap = c[i]; nx = s.times[i + 1][1]
        if nx - t < 120: return
        when = time.strftime("%Y-%m-%d %H:%M", time.localtime(t + 61)); dest = os.path.join(s.W, "then"); shutil.rmtree(dest, ignore_errors=True)
        rc, j, o = s.run("restore", s.db, dest, "--before", when); got = tree(dest); exp = {f"{r}/{k}": h for (r, k), h in snap.items()}
        extra = [k for k in got if k not in exp]; wrong = [k for k in got if k in exp and got[k] != exp[k]]; miss = [k for k in exp if k not in got]
        s.p(f"before {when}: {len(got)} got, {len(exp)} then, extra {len(extra)}, other {len(wrong)}, miss {len(miss)}, rc {rc}")
        if rc == 0 and (extra or wrong or miss): s.bug(f"--before {when} said fine: extra {extra[:3]} other {wrong[:3]} missing {miss[:3]}")
        on = set().union(set(), *[s.bytes_on(d) for d in s.drives if d.on and d.name not in s.enc]); cb = [k for k in miss + wrong if exp[k] in on]
        if cb: s.bug(f"--before {when}: {len(cb)} not given though their bytes are on a plugged-in drive: {cb[:3]} rc {rc}")
        s.stats["before"] = s.stats.get("before", 0) + 1
    def rot(s):
        d = [d for d in s.drives if d.on and d.name not in s.enc]
        if not d: return
        d = s.R.choice(d); ks = [k for k in s.snap[d.name] if "/catalog-" not in k and "/checksums-" not in k and "/newest-" not in k and k.count("/") > 1 and os.path.getsize(os.path.join(d.root, "BRODALF", k)) > 20]
        if not ks: return
        for k in s.R.sample(ks, min(3, len(ks))):
            q = os.path.join(d.root, "BRODALF", k); st = os.stat(q); b = bytearray(open(q, "rb").read()); i = s.R.randrange(len(b)); b[i] ^= 0x55
            os.chmod(q, 0o666); open(q, "r+b").write(b); os.utime(q, ns=(st.st_atime_ns, st.st_mtime_ns)); s.snap[d.name][k] = hashlib.sha256(b).hexdigest(); s.corrupt[(d.name, k)] = 1; s.moved.setdefault(d.name, set()).add(k)
            s.okchange.add((d.name, k)); s.allrot.add((d.name, k))
        rc, j, o = s.run("check", s.db, d.root); s.snapdrives()
        bad = len(s.corrupt)
        if not j or j.get("damaged", 0) < 1 or rc != 2: s.bug(f"check found nothing wrong after 3 flipped bytes: {rc} {j}")
        s.corrupt = {}   # from here the bytes there are only what they are
        s.claims(); s.backup([d]); s.claims()
        s.stats["rot"] = s.stats.get("rot", 0) + 1
    allrot = set()
    def check(s, d):
        rc, j, o = s.run("check", s.db, d.root); s.snapdrives(); s.stats[f"check-{rc}"] = s.stats.get(f"check-{rc}", 0) + 1
        if rc not in (0,): s.p("CHECK not clean", d.name, rc, j)
        if rc == 2 and j and j.get("damaged", 0) + j.get("missing", 0) + j.get("unreadable", 0) > sum(1 for x in s.allrot if x[0] == d.name): s.bug(f"check of {d.name} finds damage nobody did: {j}")
    def add_drive(s, name, fs, mb, enc=False):
        D = WDrive if WIN else LDrive; d = D(s.W, name, fs, mb); s.drives.append(d)
        a = ["drive", s.db, d.root, name] + (["--encrypt"] if enc else []) + (["--new"] if len(s.drives) > 1 else [])
        if enc: s.enc.add(name)
        if enc and s.R.random() < .5: a.append("--hide-names")
        rc, j, o = s.run(*a, js=False)
        if rc: s.bug(f"drive setup {name}: {o[-400:]}")
        s.snapdrives(); return d
    def go(s, steps, spec):
        R = s.R; s.edit(70); rc, _, o = s.run("new", s.db, *s.roots.values(), js=False)
        if R.random() < .5: s.target = 2
        else: s.target = R.choice([1, 2, 3]); s.run("target", s.db, s.target, js=False)
        s.run("option", s.db, "reserve_mb", R.choice([16, 16, 32]), js=False)
        s.scan(); s.claims()
        for x in spec[:2]: d = s.add_drive(*x); s.backup([d]); s.claims(); d.unplug()
        rest = list(spec[2:])
        for s.stepn in range(1, steps + 1):
            s.day += R.choice([1, 1, 3, 7, 20]); live = [d for d in s.drives if d.name not in s.lost]; act = "?"
            try:
                for d in s.drives:
                    if d.on and R.random() < .8: d.unplug()
                for d in R.sample(live, R.choice([1, 1, 1, 2, len(live)]) if len(live) > 1 else len(live)):
                    d.plug(slot=(d.name + R.choice("xyz") if not WIN else "new") if R.random() < .25 else None)
                on = [d for d in live if d.on]
                s.edit(R.choice([0, 2, 8, 25])); act = R.choices(["normal", "cut", "full", "inplace", "one", "time", "rot", "check", "newdrive", "lost", "enc", "recover", "editduring", "dbloss", "pcloss"], [30, 14, 6, 9, 8, 6, 4, 6, 4, 1.2, 5, 2, 4, s.loss, s.loss])[0]
                s.p(f"--- step {s.stepn} day {s.day} {act}; plugged in: {[d.name for d in on]}")
                s.scan(); s.claims()
                if act == "normal": s.backup(on); s.claims()
                elif act == "cut": 
                    s.edit(50); s.scan(); s.backup(on, cut=.12 if not WIN else 3); s.scan(); s.claims()
                    if R.random() < .6:
                        o2 = [d for d in s.drives if d.on and d.name not in s.lost]
                        if not o2: live[0].plug(); o2 = [live[0]]
                        s.backup(o2); s.claims(); 
                        if R.random() < .5: s.check(o2[0]); s.claims()
                elif act == "full":
                    if R.random() < .5: [d.plug() for d in live]
                    s.backup(on); s.full_new()
                elif act == "inplace": [d.plug() for d in live if R.random() < .8]; s.backup([d for d in live if d.on]); s.in_place()
                elif act == "one": s.backup(on); s.one()
                elif act == "time": [d.plug() for d in live]; s.back_in_time()
                elif act == "rot": s.backup(on); s.rot()
                elif act == "check": s.check(on[0]); s.claims()
                elif act == "newdrive" and rest: d = s.add_drive(*rest.pop(0)); s.backup([d]); s.claims()
                elif act == "lost" and len(live) > 2:
                    d = R.choice(live); d.unplug(); rc, _, o = s.run("drive-lost", s.db, d.name, "lost", "--yes", js=False); s.lost.add(d.name); s.claims()
                    if R.random() < .4: s.run("drive-found", s.db, d.name, js=False); s.lost.discard(d.name); s.claims()
                elif act == "enc": [d.plug() for d in live if d.name in s.enc]; s.backup([d for d in live if d.on]); s.claims(); s.enc_proof()
                elif act == "recover": s.backup(on); s.recover(on)
                elif act in ("dbloss", "pcloss"): s.dbloss(act == "pcloss")
                elif act == "editduring":
                    s.edit(25); s.scan(); pr = s.run("backup", s.db, *[d.root for d in on], "--accept-changes", js=False, popen=True); s.edit(10); pr.wait(300); s.snapdrives(); s.scan(); s.claims()
            except subprocess.TimeoutExpired as e: s.bug(f"HANG {e}")
            if len(s.bugs) > 25: s.p("too many"); break
        for d in s.drives:
            if d.name not in s.lost: d.plug()
        s.scan(); s.backup([d for d in s.drives if d.on]); s.claims(); s.full_new(); s.enc_proof(); s.back_in_time()
        for d in s.drives:
            if d.on: s.check(d)
        s.claims(); s.run("status", s.db, js=False); s.run("need", s.db, js=False)
        print(f"seed {s.seed}: {s.stepn} steps, {s.day} days, {s.n_claims} claims checked, bugs {len(s.bugs)}, {s.stats}", flush=True)
    loss = float(os.environ.get("FUZZ_LOSS", "0"))
    def dbloss(s, pc):
        """the database (and the PC's files) lost: recovered from one drive, maybe an older one; the others brought in after"""
        live = [d for d in s.drives if d.name not in s.lost]; s.stats["pcloss" if pc else "dbloss"] = s.stats.get("pcloss" if pc else "dbloss", 0) + 1
        full = False
        if pc:
            for d in live: d.plug()
            who = live if s.R.random() < .5 else [s.R.choice(live)]; s.mass = True; q = s.backup(who); full = bool(q) and q[0] == 0
        for d in live: d.unplug()
        s.R.shuffle(live); first = live[0]; first.plug(); before = s.pcsnap()
        if pc:
            for r in s.roots.values(): shutil.rmtree(r)
        new = os.path.join(s.W, f"home{s.stepn}.brodalf"); rc, _, o = s.run("recover", first.root, new, js=False)
        if rc not in (0, 2): s.bug(f"recover from {first.name}: {rc} {o[-300:]}"); return
        s.db = new; s.times = []; early = s.R.random() < .5
        if pc and early:   # restore from the first drive before the others are there
            for r in s.roots.values(): os.makedirs(r, exist_ok=True)
            for r, p in s.roots.items(): s.run("restore", s.db, p, "--root", r)
        elif not pc and s.R.random() < .5: s.run("scan", s.db)
        for d in live[1:]: d.plug(); s.run("take-in", s.db, d.root)
        for n in s.lost: s.run("drive-lost", s.db, n, "lost", "--yes", js=False)
        if pc:
            for r in s.roots.values(): os.makedirs(r, exist_ok=True)
            for r, p in s.roots.items(): s.run("restore", s.db, p, "--root", r)
            if early: s.run("catch-up", s.db)
            s.snapdrives(); after = s.pcsnap(); on = set().union(set(), *[s.bytes_on(d) for d in live if d.name not in s.enc]); miss = {k: h for k, h in before.items() if after.get(k) != h}
            never = {k for k, h in miss.items() if h not in on}; s.p(f"pc loss: {len(before)} before, {len(after)} back, {len(miss)} not as before, {len(never)} of those on no plain drive; early {early}")
            cb = [k for k in miss if k not in never and k in s.scanned_backed(before)]
            if cb and full: s.bug(f"after the PC was lost {len(cb)} files not back as they were though their bytes are on a drive: {cb[:4]} early={early}")
            for k in after:
                if after[k] not in s.hist.get(k, set()) and not any(after[k] in v for v in s.hist.values()): s.bug(f"foreign bytes in {k}")
        s.snapdrives()
        if not pc: s.run("catch-up", s.db, "--keep"); s.fuzzy.add("k")
        s.scan(); s.claims(); s.backup(live); s.claims()
        if s.R.random() < .5: s.scan(); s.claims(); s.full_new()
    def scanned_backed(s, before): return before
    def recover(s, on):
        """database lost: recover it from the drives plugged in, restore everything, compare"""
        new = os.path.join(s.W, "rec.brodalf")
        for x in ("", "-wal", ".lock"):
            if os.path.exists(new + x): os.unlink(new + x)
        rc, j, o = s.run("recover", *[d.root for d in on], new, js=False)
        if rc not in (0, 2): s.bug(f"recover: {rc} {o[-300:]}"); return
        old = s.db; s.db = new; s.full_new(); s.db = old; s.stats["recover"] = s.stats.get("recover", 0) + 1
def tree_names(r):
    return sorted(os.path.relpath(os.path.join(d, f), r).replace("\\", "/") for d, _, fs in os.walk(r) for f in fs)
SPEC = {"plain": [("Red", "ext4", 900), ("Blue", "vfat", 700), ("Green", "ext4", 120), ("Gold", "vfat", 300)],
        "mixed": [("Red", "vfat", 900), ("Safe", "ext4", 700), ("Small", "vfat", 60), ("Gold", "ext4", 300)],
        "full": [("Tiny", "vfat", 50), ("Little", "ext4", 60), ("Red", "vfat", 900), ("Safe", "ext4", 300)]}
if __name__ == "__main__" and not WIN:
    seed, steps, W, mode = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], (sys.argv[4] if len(sys.argv) > 4 else "mixed")
    os.makedirs(W + "/m"); os.environ["HOME"] = W
    f = Fuzz(seed, W, "/home/claude/build-cli/brodalf-cli-hw", mode)
    f.moved = {}; f.okchange = set()
    try: f.go(steps, [(n, x, mb, n == "Safe") for n, x, mb in SPEC[mode]])
    except Exception:
        import traceback; traceback.print_exc(); traceback.print_exc(file=f.log)
    finally:
        for d in f.drives:
            try: d.delete()
            except Exception as e: print(e)
