#!/usr/bin/env python3
"""The command line's side of family M of the 0.23.0 full pass (round 2):
the engine and the saved data.

Run as  cli_fixes_023m.py <brodalf-cli> <empty work folder> [--fixture=<cli_fixture>] [Uxx ...]
(POSIX only). With U numbers, only those blocks run; without the fixture
tool, the blocks that need it are left out.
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
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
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



# ---- U51: names typed in either Unicode form, beyond the Latin letters ------
if want("U51"):
    import unicodedata
    base, src, cat, (red,) = setup("u51", {"a.txt": "a"})
    blue = os.path.join(base, "blue")
    os.makedirs(blue)
    nfc, nfd = unicodedata.normalize("NFC", "한글 Việt"), unicodedata.normalize("NFD", "한글 Việt")
    expect(0, "U51: set up a Hangul name", "drive", cat, blue, nfc)
    expect(1, "U51: the same name decomposed is taken", "drive", cat, os.path.join(base, "x"), nfd,
           any_="already called")
    write(os.path.join(src, unicodedata.normalize("NFD", "Ελλάδα.txt")), "greek")
    write(os.path.join(src, unicodedata.normalize("NFD", "한국.txt")), "korean")
    expect(0, "U51: a Greek rule", "skip", cat, "--add", unicodedata.normalize("NFC", "Ελλάδα*"))
    expect(0, "U51: a Hangul rule with ?", "skip", cat, "--add", "??.txt")
    o, e = expect(0, "U51: scan", "scan", cat)
    if "2 skipped" not in o + e:
        bad("U51: both files left out by their rules\n" + o + e)

# ---- U148: when a root was stopped ------------------------------------------
if want("U148"):
    base, src, cat, (red,) = setup("u148", {"a.txt": "a"})
    expect(0, "U148: back up", "backup", cat, red)
    expect(0, "U148: stop", "root-stop", cat, "R")
    expect(0, "U148: roots says since when", "roots", cat, out="no longer backed up since 20")
    o, _ = expect(0, "U148: roots --json", "roots", cat, "--json")
    if not json.loads(o)[0].get("stopped_ms"):
        bad("U148: no stopped_ms\n" + o)
    expect(0, "U148: resume", "root-resume", cat, "R")
    o, _ = expect(0, "U148: roots after", "roots", cat, "--json", no_out="stopped")

# ---- U183: when a file was moved ---------------------------------------------
if want("U183"):
    base, src, cat, (red,) = setup("u183", {"work/b/hist.txt": "history", "work/b/other.txt": "other"})
    expect(0, "U183: back up", "backup", cat, red)
    os.makedirs(os.path.join(src, "work/b/sub"))
    os.rename(os.path.join(src, "work/b/hist.txt"), os.path.join(src, "work/b/sub/renamed.txt"))
    expect(0, "U183: scan", "scan", cat)
    expect(0, "U183: versions by the old name", "versions", cat, "R", "work/b/hist.txt",
           out=["was moved or renamed on 20", "it is R/work/b/sub/renamed.txt now"])
    expect(0, "U183: search by the old name", "search", cat, "hist", out="from R/work/b/hist.txt on 20")
    o, _ = expect(0, "U183: search --json", "search", cat, "hist", "--json")
    if '"moved_ms"' not in o:
        bad("U183: no moved_ms\n" + o)
    expect(1, "U183: restore --path by the old name", "restore", cat, os.path.join(base, "out"), "--path",
           "R/work/b/hist.txt", err="was moved or renamed on 20")

# ---- U130: tree and search go by the version a restore gives -----------------
if want("U130"):
    files = {"d/w%d.txt" % i: "one %d" % i for i in range(3)}
    files.update({"d/o%d.txt" % i: "one %d" % i for i in range(2)})
    files.update({"d/k%d.txt" % i: "keep %d" % i for i in range(2)})
    base, src, cat, (blue, green) = setup("u130", files, drives=("Blue", "Green"))
    expect(0, "U130: back up to Blue", "backup", cat, blue)
    # w*: changed and backed up to Green, then changed again: a restore
    # waits for Green. o*: changed and never backed up: a restore gives
    # the older version from Blue. k*: unchanged.
    for i in range(3):
        write(os.path.join(src, "d/w%d.txt" % i), "two %d" % i)
    expect(0, "U130: back up to Green", "backup", cat, green, "--scan")
    for i in range(3):
        write(os.path.join(src, "d/w%d.txt" % i), "three %d" % i)
    for i in range(2):
        write(os.path.join(src, "d/o%d.txt" % i), "two %d" % i)
    expect(0, "U130: scan", "scan", cat)
    os.rename(green, green + "-away")
    o, _ = expect(None, "U130: tree --json", "tree", cat, "--json")
    tree = json.loads(o)[0]
    states = {}
    for d in tree["children"]:
        for f in d["children"]:
            states[f["name"]] = "available" if f["connected"] else f["state"]
        dir_avail = d["files_available"]
    expect(None, "U130: restore", "restore", cat, os.path.join(base, "out"))
    got = set(os.listdir(os.path.join(base, "out", "d"))) if os.path.isdir(os.path.join(base, "out", "d")) else set()
    for name, st in sorted(states.items()):
        avail = st in ("available", "older version available")
        if avail != (name in got):
            bad("U130: %s is %r in the tree, and restore %s it" % (name, st, "gives" if name in got else "does not give"))
    if dir_avail != len(got):
        bad("U130: the folder says %d available, restore gave %d" % (dir_avail, len(got)))
    if tree["files_available"] != len(got):
        bad("U130: the root says %d available, restore gave %d" % (tree["files_available"], len(got)))
    o, _ = expect(None, "U130: search --json", "search", cat, "txt", "--json")
    for r in json.loads(o):
        name = r["path"].split("/")[-1]
        avail = r["connected"] or r["state"] == "older version available"
        if avail != (name in got):
            bad("U130: search calls %s %r" % (name, r["state"]))
    expect(None, "U130: tree names Green for w0", "tree", cat, out="plug in Green")

# ---- U40: the database copies on a drive say which version was current last --
if want("U40") and FIXTURE:
    base, src, cat, (red,) = setup("u40", {"a.txt": "ORIGINAL", "b.txt": "B1"})
    expect(0, "U40: back up v1", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "BAD EDIT", mtime=1700000100)
    write(os.path.join(src, "b.txt"), "B2", mtime=1700000100)
    expect(0, "U40: back up v2", "backup", cat, red, "--scan")
    write(os.path.join(src, "a.txt"), "ORIGINAL", mtime=1700000200)
    expect(0, "U40: back up v1 again", "backup", cat, red, "--scan")
    write(os.path.join(src, "a.txt"), "NEWER", mtime=1700000300)
    write(os.path.join(src, "b.txt"), "B3", mtime=1700000300)
    expect(0, "U40: scan v3", "scan", cat)
    if subprocess.run([FIXTURE, "pre-023", cat], env=ENV).returncode != 0:
        bad("U40: the fixture failed")
    o, e = expect(None, "U40: restore after the upgrade", "restore", cat, os.path.join(base, "o1"), "--drive", "Red",
                  no_any="is not known")
    if read(os.path.join(base, "o1", "a.txt")) != "ORIGINAL":
        bad("U40: restored %r, not the version current last" % read(os.path.join(base, "o1", "a.txt")))
    if read(os.path.join(base, "o1", "b.txt")) != "B2":
        bad("U40: b.txt restored %r" % read(os.path.join(base, "o1", "b.txt")))
    expect(0, "U40: versions after", "versions", cat, "R", "a.txt", no_any="is not known")
    # Kept: the next command, with the drive away, still knows.
    os.rename(red, red + "-away")
    expect(None, "U40: versions with the drive away", "versions", cat, "R", "a.txt", no_any="is not known")
    os.rename(red + "-away", red)

# ---- U71: a file not yet backed up under its name restores from the same contents
if want("U71"):
    base, src, cat, (red,) = setup("u71", {"x.txt": "other", "dup1.txt": "same", "dup2.txt": "same"})
    expect(0, "U71: back up", "backup", cat, red)
    shutil.copyfile(os.path.join(src, "x.txt"), os.path.join(src, "copy.txt"))
    os.rename(os.path.join(src, "dup1.txt"), os.path.join(src, "new.txt"))
    expect(0, "U71: scan", "scan", cat)
    expect(0, "U71: restore-plan", "restore-plan", cat, out="0 with no copy anywhere")
    o, e = expect(0, "U71: restore", "restore", cat, os.path.join(base, "out"),
                  any_=["0 never backed up", "restored from the copy of R/x.txt, which has the same contents"])
    for name, text in (("copy.txt", "other"), ("new.txt", "same"), ("dup2.txt", "same")):
        p = os.path.join(base, "out", name)
        if not os.path.exists(p) or read(p) != text:
            bad("U71: %s not restored" % name)


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
