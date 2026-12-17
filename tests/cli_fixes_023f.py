#!/usr/bin/env python3
"""The command line's side of family F of the 0.23.0 full pass: restore and
recover.

Run as  cli_fixes_023f.py <brodalf-cli> <empty work folder> [--fixture=<cli_fixture>] [--hw=<brodalf-cli-hw>] [Uxx ...]
(POSIX only). With U numbers, only those blocks run; without the fixture
tool, the blocks that need it are left out. A drive test runs only with
brodalf-cli-hw (tests/hw_hook.c) and BRODALF_TEST_FREE, which keeps its
test data small: the plain command line's drive test fills the disk it
tests; without --hw, the blocks that need one are left out.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
FIXTURE = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[3:] if a.startswith("--fixture=")] or [None])[0]
HWCLI = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[3:] if a.startswith("--hw=")] or [None])[0]
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    cli = HWCLI if "BRODALF_TEST_FREE" in e else CLI
    if args and args[0] == "drive-test" and (not cli or cli == CLI):
        raise SystemExit("a drive test without brodalf-cli-hw and BRODALF_TEST_FREE would fill the disk")
    p = subprocess.run([cli] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def read(path):
    with open(path) as f:
        return f.read()


def lose(cat):
    """The database is lost: the file and anything beside it."""
    d = os.path.dirname(cat)
    for n in os.listdir(d):
        if n.startswith(os.path.basename(cat)):
            p = os.path.join(d, n)
            if os.path.isdir(p):
                shutil.rmtree(p)
            else:
                os.remove(p)


def setup(name, files, drives=("Red",), encrypt=False, scan=True):
    """A database with one root R holding files (path -> text), scanned, and drives."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", cat, src)
    if scan:
        expect(0, name + ": scan", "scan", cat)
    if encrypt:
        expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    paths = []
    for d in drives:
        p = os.path.join(base, d)
        os.makedirs(p)
        expect(0, name + ": drive " + d, "drive", cat, p, d, env=P if encrypt else None)
        paths.append(p)
    return base, src, cat, paths


# ---- U99: recover picks the line of the database used last --------------------
if want("U99"):
    base, src, cat, (blue, amber, vault) = setup("u99", {"ch01.txt": "one " * 40}, drives=("Blue", "Amber", "Vault"))
    expect(0, "U99: back up to Blue", "backup", cat, blue)
    # Many saves after Blue's backup, then Amber: Amber's copy has the highest revision.
    for i in range(12):
        write(os.path.join(src, "ch02.txt"), "two %d " % i * 40)
        expect(0, "U99: scan %d" % i, "scan", cat)
    expect(0, "U99: back up to Amber", "backup", cat, amber)
    lose(cat)
    away = amber + "-away"
    os.rename(amber, away)
    os.rename(vault, vault + "-away")
    expect(0, "U99: first recovery, from Blue", "recover", blue, cat)
    os.rename(vault + "-away", vault)
    # New work under the recovered database, saved to Blue and Vault.
    write(os.path.join(src, "ch07.txt"), "seven " * 40)
    expect(0, "U99: scan ch07", "scan", cat)
    expect(0, "U99: back up to Blue again", "backup", cat, blue)
    expect(0, "U99: back up to Vault", "backup", cat, vault)
    lose(cat)
    os.rename(away, amber)
    o, e = expect(0, "U99: recover with every drive", "recover", blue, amber, vault, cat,
                  no_any="remove " + cat)
    expect(0, "U99: ch07's copy is known", "versions", cat, "R/ch07.txt", out="on Vault")
    if "Amber" not in o + e:
        bad("U99: the copy on Amber, of the line not used, is not named\n" + o + e)
    lose(cat)
    o, e = expect(0, "U99: recover from Vault alone", "recover", vault, cat, no_any=["remove " + cat, "newer copy"])
    expect(0, "U99: ch07's copy is known (Vault)", "versions", cat, "R/ch07.txt", out="on Vault")
    lose(cat)
    # Blue's line goes on to Vault: that newer copy may be named; Amber's is never offered in its place.
    o, e = expect(0, "U99: recover from Blue alone", "recover", blue, cat, no_any="recover " + amber + " ")
    lose(cat)
    o, e = expect(0, "U99: recover --json", "recover", blue, amber, vault, cat, "--json")
    j = json.loads(o)
    if not j.get("other_lines") or "Amber" not in j["other_lines"][0]["path"] or j["other_lines"][0]["saved_later"]:
        bad("U99: --json names no other line on Amber\n" + o)

    # The same with a passphrase, Vault encrypted with hidden names: its copy is read with the passphrase.
    base = os.path.join(WORK, "u99e")
    src = os.path.join(base, "R")
    write(os.path.join(src, "ch01.txt"), "one " * 40)
    cat = os.path.join(base, "c.brodalf")
    blue, amber, vault = (os.path.join(base, n) for n in ("Blue", "Amber", "Vault"))
    for d in (blue, amber, vault):
        os.makedirs(d)
    expect(0, "U99e: new", "new", cat, src)
    expect(0, "U99e: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "U99e: scan", "scan", cat, env=P)
    expect(0, "U99e: Blue", "drive", cat, blue, "Blue", env=P)
    expect(0, "U99e: Amber", "drive", cat, amber, "Amber", env=P)
    expect(0, "U99e: Vault", "drive", cat, vault, "Vault", "--encrypt", "--hide-names", env=P)
    expect(0, "U99e: back up to Blue", "backup", cat, blue, env=P)
    for i in range(12):
        write(os.path.join(src, "ch02.txt"), "two %d " % i * 40)
        expect(0, "U99e: scan %d" % i, "scan", cat, env=P)
    expect(0, "U99e: back up to Amber", "backup", cat, amber, env=P)
    lose(cat)
    os.rename(amber, amber + "-away")
    os.rename(vault, vault + "-away")
    expect(0, "U99e: first recovery", "recover", blue, cat, env=P)
    os.rename(vault + "-away", vault)
    write(os.path.join(src, "ch07.txt"), "seven " * 40)
    expect(0, "U99e: scan ch07", "scan", cat, env=P)
    expect(0, "U99e: back up to Vault", "backup", cat, vault, env=P)
    lose(cat)
    os.rename(amber + "-away", amber)
    expect(0, "U99e: recover from Amber and Vault", "recover", amber, vault, cat, env=P, any_="Amber")
    expect(0, "U99e: ch07's copy is known", "versions", cat, "R/ch07.txt", out="on Vault", env=P)

# ---- U31: a damaged newest copy: the newer good copy elsewhere is named, no circle -----
if want("U31"):
    base, src, cat, (red, blue) = setup("u31", {"a.txt": "alpha " * 40}, drives=("Red", "Blue"))
    expect(0, "U31: back up to Red", "backup", cat, red)
    write(os.path.join(src, "b.txt"), "beta " * 40)
    expect(0, "U31: scan b", "scan", cat)
    expect(0, "U31: back up to Blue", "backup", cat, blue)
    write(os.path.join(src, "c.txt"), "gamma " * 40)
    expect(0, "U31: scan c", "scan", cat)
    expect(0, "U31: back up to Red again", "backup", cat, red)
    copies = sorted(glob.glob(os.path.join(red, "BRODALF", "*", "catalog-r*.brodalf")))
    newest = copies[-1]
    newest_rev = int(os.path.basename(newest)[9:17])
    st = os.stat(newest)
    with open(newest, "r+b") as f:
        f.seek(st.st_size // 2)
        f.write(b"\xff" * 64)
    os.utime(newest, ns=(st.st_atime_ns, st.st_mtime_ns))
    blue_rev = int(os.path.basename(sorted(glob.glob(os.path.join(blue, "BRODALF", "*", "catalog-r*.brodalf")))[-1])[9:17])
    lose(cat)
    o, e = expect(0, "U31: recover from Red", "recover", red, cat, any_=["is on %s" % blue, "revision %d" % blue_rev,
                                                                          # U33: a copy older than the newest: check each drive.
                                                                          'check %s "Red"' % cat, 'check %s "Blue"' % cat])
    # Every later hint leaves the damaged copy out: none names its revision.
    for cmd in (("versions", cat, "R/a.txt"), ("status", cat), ("drives", cat)):
        expect(None, "U31: " + cmd[0] + " after", *cmd, no_any="revision %d," % newest_rev)

# ---- U29: a file only on a drive marked broken: one wording, the drive and the next step -----
if want("U29"):
    base, src, cat, (red,) = setup("u29", {"a.txt": "alpha " * 40})
    expect(0, "U29: back up", "backup", cat, red)
    expect(0, "U29: mark broken", "drive-lost", cat, "Red", "broken", "--yes")
    step = 'only on Red, marked broken: give its folder with --drive if you have it, or mark it found:  brodalf-cli drive-found %s "Red"' % cat
    out = os.path.join(base, "out")
    expect(None, "U29: restore", "restore", cat, out, "--root", "R", out=step, no_out="run the same restore again")
    expect(None, "U29: restore-plan", "restore-plan", cat, "--root", "R", out=[step, "0 with no copy anywhere"])
    expect(None, "U29: search", "search", cat, "a.txt", out=step, no_out="(no copies)")
    expect(None, "U29: versions", "versions", cat, "R/a.txt", out=[step, "drive marked broken"])
    expect(None, "U29: tree", "tree", cat, out=step, no_out="plug in Red")
    expect(None, "U29: restore-version", "restore-version", cat, "R", "a.txt", "1", out, out=step)
    expect(0, "U29: restore with --drive", "restore", cat, out, "--root", "R", "--drive", red, out="1 restored")

# ---- U30: a damaged copy of an older version: no rewrite promised, counted apart, can be accepted -----
if want("U30"):
    base, src, cat, (red,) = setup("u30", {"a.txt": "version one " * 40})
    expect(0, "U30: back up v1", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "version two " * 40)
    expect(0, "U30: scan v2", "scan", cat)
    expect(0, "U30: back up v2", "backup", cat, red)
    o, _ = expect(0, "U30: versions", "versions", cat, "R/a.txt", "--json")
    v1 = [c for c in json.loads(o) if c["version"] == 1][0]
    hits = glob.glob(os.path.join(red, "BRODALF", "*", v1["path_on_drive"]))
    if not hits:
        bad("U30: v1's copy not found on the drive")
    else:
        with open(hits[0], "r+b") as f:
            f.write(b"XXXX")
        o, e = expect(None, "U30: check", "check", cat, red, any_=["1 copy of older versions", "--accept-old"],
                      no_any="the next backup to this drive writes it again")
        expect(0, "U30: backup after", "backup", cat, red)
        expect(None, "U30: status after the backup", "status", cat, out="  older:", no_out="  problems:      1 copy missing or damaged")
        expect(0, "U30: accept", "check", cat, "Red", "--accept-old", out="no longer listed")
        expect(None, "U30: status after accepting", "status", cat, no_out=["  older:", "missing or damaged"])

if want("U43"):
    # A repair to an extra place at its limit uses the room the damaged copy took.
    base, src, cat, (red,) = setup("u43", {"Star/s.bin": "s" * (200 * 1024)})
    place = os.path.join(base, "place")
    os.makedirs(place)
    expect(0, "U43: an extra place", "place", cat, place, "Cloud folder here")
    expect(0, "U43: star it", "star", cat, "R", "Star")
    expect(0, "U43: back up to it", "backup", cat, "Cloud folder here")
    o, _ = expect(0, "U43: places", "places", cat, "--json")
    pj = json.loads(o)
    pj = pj[0] if isinstance(pj, list) else pj
    limit_kb = (pj.get("own_bytes", 0) + pj.get("next_db_bytes", 0) + 200 * 1024) // 1024 + 1
    expect(0, "U43: a limit it is at", "place-limit", cat, "Cloud folder here", "%dKB" % limit_kb)
    hits = [h for h in glob.glob(os.path.join(place, "BRODALF", "*", "R", "Star", "s.bin"))]
    if not hits:
        bad("U43: the copy is not in the place")
    else:
        with open(hits[0], "r+b") as f:
            f.write(b"XXXX")
        expect(None, "U43: check finds it", "check", cat, "Cloud folder here", any_="1 damaged")
        o, _ = expect(None, "U43: the backup repairs it", "backup", cat, "Cloud folder here", "--json")
        bj = json.loads(o)
        if bj.get("files_copied", 0) != 1 or bj.get("files_over_limit", 0):
            bad("U43: the repair copied %s, %s over the limit" % (bj.get("files_copied"), bj.get("files_over_limit")))
        expect(None, "U43: check after", "check", cat, "Cloud folder here", any_="0 damaged", no_any="1 damaged")

if want("U40") and FIXTURE:
    # A file put back to earlier contents and then changed, in a database
    # upgraded from 0.22.0: which earlier version was current last is not
    # known, and restore says so.
    base, src, cat, (red,) = setup("u40", {"a.txt": "ORIGINAL"})
    expect(0, "U40: back up v1", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "BAD EDIT", mtime=1700000100)
    expect(0, "U40: back up v2", "backup", cat, red, "--scan")
    write(os.path.join(src, "a.txt"), "ORIGINAL", mtime=1700000200)
    expect(0, "U40: back up v1 again", "backup", cat, red, "--scan")
    write(os.path.join(src, "a.txt"), "NEWER", mtime=1700000300)
    expect(0, "U40: scan v3", "scan", cat)
    o, e = expect(None, "U40: restore in 0.23.0", "restore", cat, os.path.join(base, "o1"), "--drive", "Red")
    if read(os.path.join(base, "o1", "a.txt")) != "ORIGINAL":
        bad("U40: 0.23.0 state restored %r" % read(os.path.join(base, "o1", "a.txt")))
    if subprocess.run([FIXTURE, "pre-023", cat], env=ENV).returncode != 0:
        bad("U40: the fixture failed")
    # With no copy of the database on the drive to tell (with one, family
    # M's U40 test: cli_fixes_023m.py).
    for c in glob.glob(os.path.join(red, "BRODALF", "*", "catalog-r*.brodalf")):
        os.remove(c)
    expect(None, "U40: restore after the upgrade", "restore", cat, os.path.join(base, "o2"), "--drive", "Red",
           any_=["which of its earlier versions was current last is not known", "restore-version"])
    expect(0, "U40: versions marks it", "versions", cat, "R/a.txt", out="what restore gives now")

if want("U112"):
    # A link inside the folder restored into: nothing is written through it.
    base, src, cat, (red,) = setup("u112", {"research/a.txt": "a" * 50, "research/sub/b.txt": "b" * 50, "top.txt": "t"})
    expect(0, "U112: back up", "backup", cat, red)
    dest = os.path.join(base, "dest")
    elsewhere = os.path.join(base, "elsewhere")
    os.makedirs(dest)
    os.makedirs(elsewhere)
    os.symlink(elsewhere, os.path.join(dest, "research"))
    expect(None, "U112: restore", "restore", cat, dest, "--drive", "Red",
           any_=["is a link (or junction) to another folder", "2 files were left alone"])
    if os.listdir(elsewhere):
        bad("U112: written through the link: %r" % os.listdir(elsewhere))
    if not os.path.exists(os.path.join(dest, "top.txt")):
        bad("U112: top.txt not restored")
    # A link into a backup root: nothing lands in the root.
    os.remove(os.path.join(dest, "research"))
    os.symlink(src, os.path.join(dest, "research"))
    before = sorted(os.listdir(os.path.join(src, "research")))
    expect(None, "U112: restore with a link into the root", "restore", cat, dest, "--drive", "Red", any_="is a link")
    if sorted(os.listdir(os.path.join(src, "research"))) != before:
        bad("U112: written into the backup root")

if want("U113") and HWCLI:
    # A drive that failed the drive test is read last and marked where named.
    base, src, cat, (dog, alder) = setup("u113", {"p%d.jpg" % i: "pic %d " % i * 30 for i in range(3)}, drives=("Dogwood", "Alder"))
    expect(0, "U113: back up to Dogwood", "backup", cat, dog)
    expect(0, "U113: back up to Alder", "backup", cat, alder)
    T = {"BRODALF_TEST_FREE": "262144"}
    expect(None, "U113: test write", "drive-test", cat, "Dogwood", "write", "--yes", "--anyway", env=T)
    tdirs = [os.path.join(dog, "BRODALF", n) for n in os.listdir(os.path.join(dog, "BRODALF")) if n.endswith("-drive-test")]
    if not tdirs:
        bad("U113: no test data written")
    else:
        tf = sorted(os.listdir(tdirs[0]))[0]
        with open(os.path.join(tdirs[0], tf), "r+b") as f:
            f.write(b"\0" * 4096)
        expect(None, "U113: test read fails", "drive-test", cat, "Dogwood", "read", env=T, any_="fail")
        o, _ = expect(0, "U113: restore-plan", "restore-plan", cat, "--drive", "Dogwood", "--drive", "Alder")
        if "1. Alder" not in o or "1. Dogwood" in o:
            bad("U113: restore-plan does not take Alder first\n" + o)
        o, e = expect(None, "U113: restore", "restore", cat, os.path.join(base, "out"), "--drive", "Dogwood", "--drive", "Alder",
                      any_="3 restored")
        if 'from the copy on "Dogwood"' in o + e:
            bad("U113: restore read from Dogwood\n" + o + e)
        expect(0, "U113: search", "search", cat, "p1", "--drive", "Dogwood", "--drive", "Alder",
               out="Dogwood (failed the drive test)")
        expect(0, "U113: versions", "versions", cat, "R/p1.jpg", "--drive", "Dogwood", "--drive", "Alder",
               out="drive failed the drive test")

if want("U185"):
    # Files dated on or before 1970-01-01 keep their times when restored.
    times = {"moon.txt": -14182940, "epoch.txt": 0, "y2001.txt": 978307200}
    base, src, cat, (red,) = setup("u185", {n: n * 3 for n in times}, scan=False)
    for n, t in times.items():
        os.utime(os.path.join(src, n), (t, t))
    expect(0, "U185: scan", "scan", cat)
    expect(0, "U185: back up", "backup", cat, red)
    out = os.path.join(base, "out")
    expect(0, "U185: restore", "restore", cat, out, "--drive", "Red")
    for n, t in times.items():
        got = os.stat(os.path.join(out, n)).st_mtime
        if int(got) != t:
            bad("U185: %s restored with time %d, not %d" % (n, int(got), t))

if want("U181"):
    # A whole root given as ROOT/, as stars prints it, and "." are taken.
    base, src, cat, (red,) = setup("u181", {"docs/a.txt": "a", "docs/proj05/b.txt": "b"})
    expect(0, "U181: back up", "backup", cat, red)
    o1, _ = expect(0, "U181: plan --root", "restore-plan", cat, "--root", "R", "--json")
    for p in ("R/", "R", ".", "/"):
        o2, _ = expect(0, "U181: plan --path " + p, "restore-plan", cat, "--path", p, "--json")
        if json.loads(o2).get("files") != json.loads(o1).get("files"):
            bad("U181: --path %s plans %s files, --root %s" % (p, json.loads(o2).get("files"), json.loads(o1).get("files")))
    o3, _ = expect(0, "U181: plan --root R --path /docs/proj05/", "restore-plan", cat, "--root", "R", "--path", "/docs/proj05/", "--json")
    if json.loads(o3).get("files") != 1:
        bad("U181: --path /docs/proj05/ plans %s files" % json.loads(o3).get("files"))

if want("U129"):
    # A file where a restored folder must go: named once, no error number.
    base, src, cat, (red,) = setup("u129", {"Novel/scenes/s%02d.txt" % i: "scene %d" % i for i in range(5)})
    expect(0, "U129: back up", "backup", cat, red)
    dest = os.path.join(base, "dest")
    write(os.path.join(dest, "Novel", "scenes"), "a file in the way")
    o, e = expect(None, "U129: restore", "restore", cat, dest, "--drive", "Red",
                  any_=["is a file where a folder must go", "5 files were left alone"], no_any="error 17")
    if (o + e).count("is a file where a folder must go") != 1:
        bad("U129: said more than once\n" + o + e)

if want("U182"):
    # Same size and time, different contents: said so, and listed by path.
    base, src, cat, (red,) = setup("u182", {"b.txt": "bbbb", "a.txt": "aaaa"})
    expect(0, "U182: back up", "backup", cat, red)
    for n in ("b.txt", "a.txt"):
        st = os.stat(os.path.join(src, n))
        write(os.path.join(src, n), "XXXX", mtime=st.st_mtime)
    o, e = expect(None, "U182: restore into its own folder", "restore", cat, src, "--drive", "Red",
                  out="but different contents")
    if o.find("a.txt: the same size") > o.find("b.txt: the same size"):
        bad("U182: not listed by path\n" + o)


if want("U73"):
    # "older version available" names the drive that holds the older
    # version, apart from the drive of the version restore gives.
    base, src, cat, (red, blue) = setup("u73", {"a.txt": "one"}, drives=("Red", "Blue"))
    expect(0, "U73: back up to Red", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "two, longer")
    expect(0, "U73: scan", "scan", cat)
    expect(0, "U73: back up to Blue", "backup", cat, blue)
    os.rename(blue, blue + ".away")
    o, _ = expect(0, "U73: search", "search", cat, "a.txt", out="older version available on Red")
    if "restore gives is on Blue" not in o:
        bad("U73: the drive of the version restore gives is not named\n" + o)
    o, _ = expect(0, "U73: search --json", "search", cat, "a.txt", "--json")
    if '"older_version_on"' not in o or "Red" not in o:
        bad("U73: JSON has no older_version_on\n" + o)
    p, _ = expect(None, "U73: restore-plan", "restore-plan", cat, out="1. Blue")


if want("U72"):
    # A damaged only copy of the newest version: the restore names the older
    # version with a good copy, and the same restore again gives it.
    base, src, cat, (red,) = setup("u72", {"a.txt": "version one"})
    expect(0, "U72: back up v1", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "version two!")
    expect(0, "U72: scan", "scan", cat)
    expect(0, "U72: back up v2", "backup", cat, red)
    hits = [os.path.join(d, n) for d, _, ns in os.walk(os.path.join(red, "BRODALF")) for n in ns
            if n.startswith("a.") and open(os.path.join(d, n), "rb").read() == b"version two!"]
    if len(hits) != 1:
        bad("U72: the copy of v2 is not found: %s" % hits)
    else:
        with open(hits[0], "r+b") as f:
            f.write(b"XXXX")
        out = os.path.join(base, "out")
        expect(None, "U72: restore", "restore", cat, out, "--drive", "Red",
               any_="an older version of")
        o, e = expect(None, "U72: restore again", "restore", cat, out, "--drive", "Red")
        if read(os.path.join(out, "a.txt")) != "version one":
            bad("U72: the second restore did not give version one\n" + o + e)


if want("U71"):
    # A file whose only copy was found damaged is not "never backed up".
    base, src, cat, (red,) = setup("u71", {"a.txt": "hello"})
    expect(0, "U71: back up", "backup", cat, red)
    hits = [os.path.join(d, n) for d, _, ns in os.walk(os.path.join(red, "BRODALF")) for n in ns if n == "a.txt"]
    with open(hits[0], "r+b") as f:
        f.write(b"XX")
    expect(None, "U71: restore finds it damaged", "restore", cat, os.path.join(base, "o1"), "--drive", "Red")
    expect(None, "U71: restore again", "restore", cat, os.path.join(base, "o2"), "--drive", "Red",
           out=["0 never backed up", "1 with no good copy left"])
    expect(None, "U71: restore-version", "restore-version", cat, "R/a.txt", "1", os.path.join(base, "o3"),
           out=["0 never backed up", "1 with no good copy left"])
    o, _ = expect(None, "U71: --json", "restore", cat, os.path.join(base, "o4"), "--drive", "Red", "--json")
    if '"files_no_good_copy":1' not in o.replace(" ", ""):
        bad("U71: JSON has no files_no_good_copy 1\n" + o)


if want("U226"):
    # A folder of copies copied or renamed by hand is still that database.
    base, src, cat, (red,) = setup("u226", {"a.txt": "alpha"})
    expect(0, "U226: back up", "backup", cat, red)
    (folder,) = [d for d in glob.glob(os.path.join(red, "BRODALF", "*")) if os.path.isdir(d)
                 and len(os.path.basename(d)) == 36]
    dbid = os.path.basename(folder)
    shutil.copytree(folder, folder + " - Copy")
    lose(cat)
    expect(0, "U226: recover with a hand copy beside", "recover", red, cat)
    lose(cat)
    shutil.rmtree(folder + " - Copy")
    os.rename(folder, folder + ".old")
    expect(0, "U226: recover --id from a renamed folder", "recover", red, cat, "--id", dbid)


if want("U139"):
    # Restoring into its own folder: a file never backed up is said so, not
    # "already there" or "to compare".
    base, src, cat, (red,) = setup("u139", {"a.txt": "alpha"})
    expect(0, "U139: back up", "backup", cat, red)
    write(os.path.join(src, "NOTE.txt"), "pay us")
    expect(0, "U139: scan", "scan", cat)
    o, _ = expect(0, "U139: plan", "restore-plan", cat, "--dest", src, "--json")
    pj = json.loads(o)
    if pj.get("files_to_compare") != 1 or pj.get("files_no_copy") != 1:
        bad("U139: plan compares %s, %s never backed up\n%s" % (pj.get("files_to_compare"), pj.get("files_no_copy"), o))
    expect(None, "U139: restore into its own folder", "restore", cat, src, "--drive", "Red",
           out=["1 already there", "1 never backed up", "NOTE.txt was never backed up: the file there is left as it is"])
    if read(os.path.join(src, "NOTE.txt")) != "pay us":
        bad("U139: the file there was changed")


if want("U74"):
    # recover names the copy (not the new file), no "revision 0" for a copy
    # whose name does not say it, one copy in the singular, and an unknown
    # --id lists the databases there.
    base, src, cat, (red,) = setup("u74", {"a.txt": "alpha"})
    expect(0, "U74: back up", "backup", cat, red)
    (copy,) = sorted(glob.glob(os.path.join(red, "BRODALF", "*", "catalog-r*.brodalf")))[-1:]
    dbid = os.path.basename(os.path.dirname(copy))
    rec = os.path.join(base, "rec")
    os.makedirs(rec)
    shutil.copy(copy, os.path.join(rec, "r3.brodalf"))
    with open(os.path.join(rec, "r3.brodalf"), "r+b") as f:
        f.seek(os.path.getsize(copy) // 2)
        f.write(b"\xff" * 64)
    new = os.path.join(rec, "new.brodalf")
    o, e = expect(None, "U74: recover a damaged copy", "recover", os.path.join(rec, "r3.brodalf"), new,
                  err=["the copy " + os.path.join(rec, "r3.brodalf"), "the database copy does not open: it may be damaged"],
                  no_err=["revision 0", "new.brodalf", "they may all be"])
    expect(None, "U74: an unknown --id", "recover", red, os.path.join(base, "new2.brodalf"), "--id", "nope",
           err=["no copy of database nope", dbid])


if want("U76"):
    # Restoring into a root: the own-place command with one root too,
    # restore-version into the root's top warns, and restore-plan gives the
    # same warning as restore.
    base, src, cat, (red,) = setup("u76", {"Docs/sub/b2.txt": "b2"})
    expect(0, "U76: back up", "backup", cat, red)
    into = os.path.join(src, "Docs", "sub")
    expect(None, "U76: restore --path into the root", "restore", cat, into, "--path", "Docs/sub", "--drive", "Red",
           err=["is in the backup root", "to put it back at its own place instead", '--path "Docs/sub"'])
    expect(None, "U76: restore-plan, same place", "restore-plan", cat, "--path", "Docs/sub", "--dest", into,
           err="is in the backup root")
    expect(None, "U76: restore-version into the root's top", "restore-version", cat, "R", "Docs/sub/b2.txt", "1", src,
           err="is in the backup root")
    expect(None, "U76: restore-version into its own folder", "restore-version", cat, "R", "Docs/sub/b2.txt", "1", into,
           no_err="is in the backup root")
    expect(None, "U76: restore-plan into a drive's BRODALF folder", "restore-plan", cat, "--dest",
           os.path.join(red, "BRODALF", "x"), err="BRODALF folder")


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
