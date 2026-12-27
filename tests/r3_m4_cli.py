#!/usr/bin/env python3
"""Two databases made one again (take-in), from the command line; a drive's
clone made a drive of its own; files behind, changed in both places, renamed
or deleted elsewhere (catch-up); a left-out folder moved to another root; a
drive most of whose copies were cut short.

Run as  r3_m4_cli.py <brodalf-cli-hw> <empty work folder> [block ...]
(POSIX only). brodalf-cli-hw is the command line with tests/hw_hook.c.
"""
import json
import os
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(sys.argv[3:])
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW",
          "BRODALF_TEST_SPACE", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}     # folder -> "model|serial|bytes|volume serial|disk now": a disk of its own
SPACE = {}  # folder -> size in bytes: a small disk


def run(*args, env=None):
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    if SPACE:
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % kv for kv in SPACE.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and (rc not in code if isinstance(code, tuple) else rc != code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def fill(folder, n, prefix="f", size=None):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), ("contents of %s " % name) * (size // 20 + 1) if size else "contents of %s" % name)


def disk(folder, tag):
    """folder becomes a disk of its own (its own serial)."""
    HW[folder] = "Disk|S-%s|1000000000|V-%s|%s" % (tag, tag, tag)


def setup(tag, drives=(), n=6, size=None):
    """A database over a root of n files, with drives (folders, each a
    disk of its own) set up; returns (base, root, db, {name: folder})."""
    b = os.path.join(WORK, tag)
    r = os.path.join(b, "R")
    os.makedirs(r)
    disk(r, tag + "R")
    fill(r, n, size=size)
    db = os.path.join(b, "c.brodalf")
    expect(0, "%s: new" % tag, "new", db, r)
    ds = {}
    for name in drives:
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, tag + name)
        expect(0, "%s: drive %s" % (tag, name), "drive", db, d, name)
        ds[name] = d
    expect(0, "%s: scan" % tag, "scan", db)
    return b, r, db, ds


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def read(path):
    with open(path, encoding="latin-1") as f:
        return f.read()


def js(what, *args, env=None):
    rc, o, e = run(*args, "--json", env=env)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: no JSON (exit %d)\n%s%s" % (what, rc, o, e))
        return {}


def tree(folder):
    got = {}
    for d, _, names in os.walk(folder):
        for n in names:
            p = os.path.join(d, n)
            got[os.path.relpath(p, folder)] = read(p)
    return got


def spoil(folder, text):
    """Every copy in folder that holds text gets one byte of it changed."""
    n = 0
    for d, _, names in os.walk(folder):
        for name in names:
            p = os.path.join(d, name)
            with open(p, "rb") as f:
                data = f.read()
            if data != text.encode():
                continue
            st = os.stat(p)
            os.chmod(p, 0o600)
            with open(p, "r+b") as f:
                f.write(b"#")
            os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
            n += 1
    return n


def same(what, got, want_):
    if got != want_:
        bad("%s: %r" % (what, sorted(set(got.items()) ^ set(want_.items()))))


def versions(db, root, path, env):
    return js("versions", "versions", db, root, path, env=env)


def two(tag, enc=False, n=8):
    """The older drive Red at hand on a new PC, worked on and backed up there;
    Blue knows what the old PC did after. Returns (home, db, {name: folder})."""
    env = {"BRODALF_NEW_PASSPHRASE": "correct horse", "BRODALF_PASSPHRASE": "correct horse"} if enc else None
    b, r, db, ds = setup(tag, ("Red", "Blue"), n=n)
    if enc:
        expect(0, tag + ": passphrase", "passphrase", db, env=env)
        expect(0, tag + ": encrypt", "encrypt-database", db, "on", env=env)
    expect(0, tag + ": first", "backup", db, ds["Red"], ds["Blue"], "--scan", env=env)
    old = tree(r)
    unplug(ds["Red"])
    write(r + "/f000.txt", "old PC, after Red")
    write(r + "/f001.txt", "old PC too")
    write(r + "/new.txt", "made on the old PC")
    os.rename(r + "/f002.txt", r + "/f002 renamed.txt")
    os.remove(r + "/f003.txt")
    os.rename(r + "/f004.txt", r + "/f004 renamed.txt")
    expect(0, tag + ": Blue 1", "scan", db, env=env)
    write(r + "/f004 renamed.txt", "renamed and changed on the old PC")
    expect(0, tag + ": Blue", "backup", db, ds["Blue"], "--scan", env=env)
    unplug(ds["Blue"])
    plug(ds["Red"])
    shutil.rmtree(r)
    home = os.path.join(b, "home")
    disk(home, tag + "H")
    for p, text in old.items():
        write(os.path.join(home, p), text)
    db2 = os.path.join(b, "new.brodalf")
    expect(None, tag + ": recover", "recover", ds["Red"], db2, env=env)
    expect(0, tag + ": root-move", "root-move", db2, "R", home, env=env)
    write(home + "/f001.txt", "new PC, on the same file")
    write(home + "/f005.txt", "new PC alone")
    expect(0, tag + ": Red", "backup", db2, ds["Red"], "--scan", env=env)
    plug(ds["Blue"])
    return home, db2, ds, env


for enc in (False, True):
    tag = "circle-enc" if enc else "circle"
    if not want(tag):
        continue
    home, db, ds, env = two(tag, enc)
    before = tree(home)
    drives = tree(ds["Red"]).keys(), tree(ds["Blue"]).keys()
    expect(0, tag + ": told", "status", db, "Blue", env=env, any_=["used apart from this one", "brodalf-cli take-in", "Blue"], no_any="recover ")
    o, e = expect(0, tag + ": take-in", "take-in", db, "Blue", env=env,
                  out=["brought in: 2 backups with", "No file on this PC or on a drive was changed", "f000.txt: an older version is here", "new.txt: not here",
                       "1 file was changed here, and elsewhere too", "R/f001.txt: v2 is from there, on Blue; yours stays", "f002.txt: was called f002 renamed.txt",
                       "1 file is still here though deleted", "R/f003.txt"])
    same(tag + ": files here", tree(home), before)
    if (tree(ds["Red"]).keys(), tree(ds["Blue"]).keys()) != drives:
        bad(tag + ": something on a drive changed")
    for d in ("Blue", "Red"):
        expect(0, tag + ": not asked again", "status", db, d, env=env, no_any=["used apart", "take-in", "newer copy"])
    expect(0, tag + ": again", "take-in", db, "Blue", env=env, out="nothing to bring in")
    expect(0, tag + ": scan", "scan", db, env=env, out=["0 new, 0 changed, 0 moved or renamed, 0 deleted", "f001.txt: v2 is from there"])
    expect(None, tag + ": need", "need", db, env=env, out=["not brought up to date yet", "f001.txt: v2 is from there"])
    v = [x.get("version") for x in versions(db, "R", "f001.txt", env)]
    if v != [3, 2, 1, 1]:
        bad(tag + ": versions of f001: %r" % (v,))
    # The renamed one that is older too: older, and with its earlier name.
    expect(0, tag + ": catch-up", "catch-up", db, env=env, out=["files are up to date now", "2 files have the last name again", "catch-up", "--both"])
    now = tree(home)
    want_ = dict(before)
    want_.update({"f000.txt": "old PC, after Red", "new.txt": "made on the old PC", "f002 renamed.txt": before["f002.txt"], "f004 renamed.txt": "renamed and changed on the old PC"})
    del want_["f002.txt"], want_["f004.txt"]
    same(tag + ": caught up", now, want_)
    expect(0, tag + ": scan 2", "scan", db, env=env, out=["0 new, 0 changed, 0 moved or renamed, 0 deleted"], no_out="not brought up to date")
    expect(0, tag + ": both", "catch-up", db, "--both", env=env, out="the other version was put beside 1 file")
    now = tree(home)
    beside = [t for p, t in now.items() if p.startswith("f001 (restored")]
    if beside != ["old PC too"] or now["f001.txt"] != "new PC, on the same file":
        bad(tag + ": both versions are not side by side: %r" % (beside,))
    expect(0, tag + ": keep", "catch-up", db, "--keep", env=env, out="right as it is here")
    expect(0, tag + ": scan 3", "scan", db, env=env, no_out=["elsewhere", "deleted before"])
    expect(0, tag + ": last", "backup", db, ds["Red"], ds["Blue"], env=env)
    # The old PC turns up again: it is one step behind, not apart.
    expect(0, tag + ": check", "check", db, "Blue", env=env, out="0 damaged, 0 missing")

if want("copy"):
    # A file of the database copied to another PC, and both used on.
    b, r, db, ds = setup("copy", ("Red", "Blue"))
    expect(0, "copy: first", "backup", db, ds["Red"], ds["Blue"], "--scan")
    other = os.path.join(b, "other.brodalf")
    shutil.copy(db, other)
    write(r + "/a.txt", "from the first")
    expect(0, "copy: first on", "backup", db, ds["Red"], "--scan")
    write(r + "/b.txt", "from the other")
    expect(0, "copy: other on", "backup", other, ds["Blue"], "--scan")
    expect(0, "copy: told", "status", db, "Blue", any_="take-in")
    expect(0, "copy: take-in", "take-in", db, "Blue")
    expect(0, "copy: scan", "scan", db, out=["0 new", "0 deleted"], no_out="not brought up to date")
    expect(0, "copy: backup", "backup", db, ds["Red"], ds["Blue"])
    # The other sees one that holds all it knows, and more.
    expect(0, "copy: other told", "status", other, "Blue", any_=["newer copy of this database", "take-in"])
    expect(0, "copy: other takes", "take-in", other, "Blue")
    for d in (db, other):
        for n in ("Red", "Blue"):
            expect(0, "copy: quiet", "status", d, n, no_any="take-in")

if want("other-key"):
    # Encrypted on the other PC after they parted: its passphrase comes along;
    # both encrypted, each on its own: refused, and nothing changed.
    b, r, db, ds = setup("otherkey", ("Red", "Blue"))
    expect(0, "other-key: first", "backup", db, ds["Red"], ds["Blue"], "--scan")
    other = os.path.join(b, "other.brodalf")
    third = os.path.join(b, "third.brodalf")
    shutil.copy(db, other)
    shutil.copy(db, third)
    env = {"BRODALF_NEW_PASSPHRASE": "their passphrase", "BRODALF_PASSPHRASE": "their passphrase"}
    expect(0, "other-key: passphrase", "passphrase", other, env=env)
    expect(0, "other-key: encrypt", "encrypt-database", other, "on", env=env)
    expect(0, "other-key: folder", "encrypt-folder", other, "R", "secret", env=env) if os.path.isdir(r + "/secret") else None
    write(r + "/a.txt", "from the other")
    expect(0, "other-key: other on", "backup", other, ds["Blue"], "--scan", env=env)
    expect(1, "other-key: needs it", "take-in", db, "Blue", any_="BRODALF_PASSPHRASE")
    expect(0, "other-key: takes", "take-in", db, "Blue", env=env, out="this database has the passphrase of the other one now")
    expect(1, "other-key: sealed now", "status", db, any_="passphrase")
    expect(0, "other-key: opens", "status", db, env=env)
    mine = {"BRODALF_NEW_PASSPHRASE": "a third passphrase", "BRODALF_PASSPHRASE": "a third passphrase"}
    expect(0, "other-key: third", "passphrase", third, env=mine)
    write(r + "/secret/s.txt", "secret")
    expect(0, "other-key: scan", "scan", third, env=mine)
    expect(0, "other-key: scan", "scan", other, env=env)
    expect(0, "other-key: third folder", "encrypt-folder", third, "R", "secret", env=mine)
    expect(0, "other-key: other folder", "encrypt-folder", other, "R", "secret", env=env)
    expect(0, "other-key: other on 2", "backup", other, ds["Red"], "--scan", env=env)
    expect(1, "other-key: refused", "take-in", third, "Red", env=dict(mine, BRODALF_PASSPHRASE="their passphrase"), any_=["wrong passphrase"])

if want("clone"):
    # A drive copied file by file, and the copy made a drive of its own.
    b, r, db, ds = setup("clone", ("Red",))
    expect(0, "clone: first", "backup", db, ds["Red"], "--scan")
    twin = os.path.join(b, "Twin")
    shutil.copytree(ds["Red"], twin)
    disk(twin, "cloneTwin")
    expect(0, "clone: made its own", "drive", db, twin, "Blue", "--new", no_any=["used apart", "take-in"])
    expect(0, "clone: check", "check", db, "Blue", no_any=["used apart", "take-in"])
    write(r + "/later.txt", "later")
    expect(0, "clone: backup", "backup", db, ds["Red"], twin, "--scan", no_any=["used apart", "take-in"])
    for d in ("Red", "Blue"):
        expect(0, "clone: quiet " + d, "status", db, d, no_any=["used apart", "take-in", "newer copy"])

if want("both-after-recovery"):
    # Only one database, from the newer drive, over files from the older one.
    b, r, db, ds = setup("bar", ("Red", "Blue"), n=9)
    expect(0, "bar: first", "backup", db, ds["Red"], ds["Blue"], "--scan")
    old = tree(r)
    unplug(ds["Red"])
    for i in range(4):
        write(r + "/f%03d.txt" % i, "last work from the lost PC %d" % i)
    os.rename(r + "/f004.txt", r + "/f004 moved.txt")
    os.remove(r + "/f005.txt")
    expect(0, "bar: Blue", "backup", db, ds["Blue"], "--scan")
    shutil.rmtree(r)
    for p, text in old.items():
        write(os.path.join(r, p), text)
    write(r + "/f003.txt", "worked on here since")
    write(r + "/f006.txt", "worked on here, from its last version")
    db2 = os.path.join(b, "new.brodalf")
    expect(None, "bar: recover", "recover", ds["Blue"], db2,
           out=["f000.txt: an older version is here", "1 file was changed here, and elsewhere too", "R/f003.txt: v2 is from there, on Blue; yours stays",
                "f004.txt: was called f004 moved.txt", "1 file is still here though deleted", "R/f005.txt"], no_out="R/f006.txt")
    write(r + "/f000.txt", "worked on here after the scan")
    expect(0, "bar: scan", "scan", db2, out=["2 files were changed here, and elsewhere too", "R/f000.txt: v2 is from there"])
    expect(0, "bar: catch-up", "catch-up", db2, out=["2 files are up to date now", "1 file has the last name again"])
    now = tree(r)
    if now.get("f004 moved.txt") != old["f004.txt"] or "f004.txt" in now or now["f000.txt"] != "worked on here after the scan" or now["f001.txt"] != "last work from the lost PC 1":
        bad("bar: %r" % sorted(now.items()))
    expect(0, "bar: scan after", "scan", db2, out="0 new, 0 changed, 0 moved or renamed, 0 deleted")
    j = js("bar: json", "catch-up", db2, "--both")
    if j.get("put_beside") != 2 or j.get("changed_in_both"):
        bad("bar: --both: %r" % j)

if want("intact"):
    # The database alone was lost: edits since the last backup are edits.
    b, r, db, ds = setup("intact", ("Red",), n=9)
    expect(0, "intact: first", "backup", db, ds["Red"], "--scan")
    write(r + "/f000.txt", "second")
    expect(0, "intact: second", "backup", db, ds["Red"], "--scan")
    write(r + "/f000.txt", "third, not backed up")
    db2 = os.path.join(b, "new.brodalf")
    expect(None, "intact: recover", "recover", ds["Red"], db2, no_out=["elsewhere", "not brought up to date"])

if want("many-changed"):
    # The database alone was lost and recovered from the older drive: many files
    # seem changed at once, until the newer one says what they are.
    for hit in (0, 1):
        t = "many%d" % hit
        b, r, db, ds = setup(t, ("Red", "Blue"), n=100)
        expect(0, t + ": both", "backup", db, "Red", "Blue", "--scan")
        for i in range(60):
            write(r + "/f%03d.txt" % i, "changed by the person %d" % i)
        expect(None, t + ": Blue", "backup", db, "Blue", "--scan", "--accept-changes")
        unplug(ds["Blue"])
        if hit:
            for i in range(100):
                write(r + "/f%03d.txt" % i, "locked, pay %d" % i)
        db2 = os.path.join(b, "new.brodalf")
        expect(None, t + ": recover from Red", "recover", ds["Red"], db2)
        expect(5, t + ": a warning", "backup", db2, "Red", "--scan", any_="many files changed")
        plug(ds["Blue"])
        expect(0, t + ": take in", "take-in", db2, ds["Blue"], out="brought in:")
        if hit:
            expect(5, t + ": the warning stands", "backup", db2, "Red", "--scan", any_="many files changed")
        else:
            expect(0, t + ": no warning", "backup", db2, "Red", "--scan", no_any="many files changed")
        expect(0, t + ": nothing more", "take-in", db2, "Blue", out="nothing to bring in")

if want("never-backed"):
    b, r, db, ds = setup("never", ("Red",), n=12)
    expect(0, "never: first", "backup", db, ds["Red"], "--scan")
    write(r + "/d1", "never backed up")
    expect(0, "never: scan", "scan", db)
    os.remove(r + "/d1")
    os.rename(r, r + "2")
    disk(r + "2", "never2")
    expect(0, "never: root-move", "root-move", db, "R", r + "2")
    # Gone in a folder that nobody looked into yet, and on no drive: whether it was
    # deleted, BRODALF cannot know, so it is named until the person says so.
    expect(0, "never: scan 2", "scan", db, no_out="not brought up to date", any_=["0 deleted", "R/d1: not here, and it was never backed up", "say that it is gone:"])
    expect(2, "never: need", "need", db, any_="R/d1: not here, and it was never backed up")
    expect(0, "never: gone", "catch-up", db, "--keep")
    expect(0, "never: scan 3", "scan", db, no_out="catch-up", out="1 deleted")

if want("rotten"):
    # The last version is on no drive any more.
    b, r, db, ds = setup("rotten", ("Red",), n=12)
    expect(0, "rotten: first", "backup", db, ds["Red"], "--scan")
    old = tree(r)
    write(r + "/f000.txt", "the last version of it")
    expect(0, "rotten: second", "backup", db, ds["Red"], "--scan")
    for p, text in old.items():
        write(os.path.join(r, p), text)
    db2 = os.path.join(b, "new.brodalf")
    expect(None, "rotten: recover", "recover", ds["Red"], db2, out="f000.txt: an older version is here")
    spoil(ds["Red"], "the last version of it")
    expect(2, "rotten: check", "check", db2, "Red")
    expect(0, "rotten: target", "target", db2, "1")
    expect(None, "rotten: need", "need", db2, out="no drive has a good copy of the last version of it: the next scan takes it as it is here", no_out="bring")
    expect(0, "rotten: scan", "scan", db2, any_="no drive has a good copy of the last version of R/f000.txt: the older one that is here is taken as it is", no_out="not brought up to date")
    expect(0, "rotten: backup", "backup", db2, ds["Red"])
    expect(0, "rotten: need 2", "need", db2)

if want("left-out"):
    b = os.path.join(WORK, "leftout")
    docs, work = os.path.join(b, "Docs"), os.path.join(b, "Work")
    write(docs + "/a", "a")
    write(docs + "/notes/n", "n")
    write(work + "/sub/w", "w")
    db, red = os.path.join(b, "c.brodalf"), os.path.join(b, "Red")
    os.makedirs(red)
    disk(red, "loRed")
    disk(docs, "loPC")
    expect(0, "left-out: new", "new", db, docs, work)
    expect(0, "left-out: skip", "skip", db, "--root", "Docs", "--add", "notes/")
    expect(0, "left-out: scan", "scan", db)
    expect(0, "left-out: drive", "drive", db, red, "Red")
    expect(0, "left-out: backup", "backup", db, red)
    os.rename(docs + "/notes", work + "/sub/project")
    expect(0, "left-out: moved", "scan", db, no_any="left out still", out="1 new")
    write(work + "/sub/project/thesis.txt", "important")
    expect(0, "left-out: again", "backup", db, red, "--scan")
    if "important" not in tree(red).values():
        bad("left-out: what was saved in the folder moved to another root is not backed up")

if want("cut-short"):
    b, r, db, ds = setup("cut", ("Red", "Blue"), n=60, size=400)
    expect(0, "cut: first", "backup", db, ds["Red"], ds["Blue"], "--scan")
    for d, _, names in os.walk(ds["Blue"]):
        for name in names:
            if name.startswith("f0"):
                os.chmod(os.path.join(d, name), 0o600)
                open(os.path.join(d, name), "w").write("x" * 30)
    before = tree(ds["Blue"])
    expect(None, "cut: need", "need", db, no_any="back up to it next:  Blue", any_=["looks hit by ransomware", "A disk that is failing can look like that too"])
    expect(None, "cut: backup", "backup", db, "Blue")
    if tree(ds["Blue"]) != before:
        bad("cut: something was written to a drive whose copies are all damaged")

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
shutil.rmtree(WORK, ignore_errors=True)
print("ok")
