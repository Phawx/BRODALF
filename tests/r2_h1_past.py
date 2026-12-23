#!/usr/bin/env python3
"""What the database knows of the past, by the command line: a new PC
brought back from an older drive, going back to a date, many files changed
at once, a PC clock that was wrong. Each block is named by the finding it
checks.

Run as  r2_h1_past.py <brodalf-cli-hw> <empty work folder> [block ...]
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
    with open(path) as f:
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


def now(offset=0):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time() + offset))


# A new PC: the files come back from the drive at hand, the database from the
# one that was backed up last. What the first did not have is not brought up
# to date yet: nobody changed or deleted it.
def new_pc(tag, same=False):
    b, r, db, ds = setup(tag, ("Red", "Blue"), n=20)
    os.makedirs(os.path.join(r, "sub"))
    write(os.path.join(r, "gone.txt"), "deleted after the first backup")
    expect(0, tag + ": both", "backup", db, ds["Red"], ds["Blue"], "--scan")
    unplug(ds["Red"])
    write(os.path.join(r, "f000.txt"), "the thesis, much newer")
    os.remove(os.path.join(r, "gone.txt"))
    for i in range(3):
        write(os.path.join(r, "new", "deep", "n%d.txt" % i), "added later %d" % i)
    write(os.path.join(r, "sub", "m.txt"), "added later too")
    expect(0, tag + ": Blue", "backup", db, ds["Blue"], "--scan")
    full = tree(r)
    # The PC is gone. Red is at hand.
    shutil.rmtree(r)
    os.remove(db)
    plug(ds["Red"])
    unplug(ds["Blue"])
    old = os.path.join(b, "old.brodalf")
    expect(None, tag + ": recover from Red", "recover", ds["Red"], old)
    home = r if same else os.path.join(b, "home")
    if not same:
        disk(home, tag + "H")
    expect(0, tag + ": restore from Red", "restore", old, home)
    os.remove(home + "/gone.txt")
    # Now Blue, with the newer database.
    plug(ds["Blue"])
    db2 = os.path.join(b, "new.brodalf")
    expect(None, tag + ": recover from Blue", "recover", ds["Blue"], db2,
           out="5 files are not brought up to date yet" if same else None)
    if not same:
        expect(0, tag + ": root-move", "root-move", db2, "R", home)
    return b, home, db2, ds, full


if want("b1-1"):
    b, home, db, ds, full = new_pc("b11")
    o, e = expect(0, "b1-1: scan", "scan", db, out=["0 changed", "0 deleted", "5 files are not brought up to date yet",
                  "R/f000.txt: an older version is here, v2 is on Blue", "R/new/deep/n1.txt: not here", "catch-up"])
    j = js("b1-1: scan again", "scan", db)
    if (j.get("files_older_here"), j.get("files_missing_here"), j.get("files_changed"), j.get("files_deleted")) != (1, 4, 0, 0):
        bad("b1-1: scan again: %r" % j)
    expect(2, "b1-1: need", "need", db, any_="not brought up to date yet")
    expect(2, "b1-1: at-risk", "at-risk", db, any_="R/f000.txt")
    expect(0, "b1-1: nothing deleted", "deleted", db, "--new", no_out="n0.txt")
    expect(0, "b1-1: nothing changed", "changed", db, no_out="f000.txt: v")
    # A backup does not take the old contents for new ones.
    expect(None, "b1-1: backup", "backup", db, ds["Red"], ds["Blue"], any_="not brought up to date yet")
    # From the wrong drive: nothing to be had, and nothing is touched.
    unplug(ds["Blue"])
    before = tree(home)
    expect(2, "b1-1: catch-up without Blue", "catch-up", db, any_="plug")
    if tree(home) != before:
        bad("b1-1: catch-up without the drive changed files")
    plug(ds["Blue"])
    expect(0, "b1-1: catch-up", "catch-up", db, out="5 files are up to date now")
    if tree(home) != full:
        bad("b1-1: after catch-up: %r" % sorted(set(tree(home).items()) ^ set(full.items())))
    expect(0, "b1-1: scan after", "scan", db, out=["0 new, 0 changed", "0 deleted"], no_out="not brought up to date")
    expect(0, "b1-1: backup after", "backup", db, ds["Red"], ds["Blue"])
    expect(0, "b1-1: need after", "need", db)
    # From now on a file that goes is deleted.
    os.remove(os.path.join(home, "f003.txt"))
    write(os.path.join(home, "f000.txt"), "contents of f000.txt")  # v1 again, on purpose
    expect(0, "b1-1: real change", "scan", db, out=["1 changed", "1 deleted"], no_out="not brought up to date")

if want("b1-1-same"):
    # The folder is where it was: the recovery's own scan finds them.
    b, home, db, ds, full = new_pc("b11m", same=True)
    expect(0, "b1-1: catch-up in place", "catch-up", db, out="5 files are up to date now")
    if tree(home) != full:
        bad("b1-1: in place: %r" % sorted(set(tree(home).items()) ^ set(full.items())))

if want("b1-1-keep"):
    b, home, db, ds, full = new_pc("b11k")
    expect(0, "b1-1: scan", "scan", db, out="5 files are not brought up to date yet")
    write(os.path.join(home, "f000.txt"), "new work on the old file")
    expect(0, "b1-1: edited", "scan", db, out=["1 changed", "4 files are not brought up to date yet"])
    expect(0, "b1-1: keep", "catch-up", db, "--keep", out="4 files are kept as they are")
    expect(0, "b1-1: scan after keep", "scan", db, out=["0 changed", "4 deleted"], no_out="not brought up to date")

if want("b1-1-stopped"):
    # Put aside, and then the power went: the next one goes on.
    b, home, db, ds, full = new_pc("b11s")
    expect(0, "b1-1: scan", "scan", db)
    os.rename(home + "/f000.txt", home + "/f000.txt.brodalf-older")
    expect(0, "b1-1: scan with one aside", "scan", db)
    expect(0, "b1-1: catch-up goes on", "catch-up", db)
    if read(home + "/f000.txt") != full["f000.txt"]:
        bad("b1-1: f000.txt after a stop")

# A backup took these in: that its copies went is no change on this PC.
if want("b2-2"):
    b, r, db, ds = setup("b22", ("Red", "Blue"), n=40)
    expect(0, "b2-2: both", "backup", db, ds["Red"], ds["Blue"])
    unplug(ds["Red"])
    for i in range(30):
        write(os.path.join(r, "f%03d.txt" % i), "edited in week %d" % i)
    expect(None, "b2-2: Blue", "backup", db, ds["Blue"], "--scan", "--accept-changes")
    plug(ds["Red"])
    unplug(ds["Blue"])
    expect(None, "b2-2: Blue dies", "drive-lost", db, "Blue", "broken", "--yes")
    expect(0, "b2-2: scan", "scan", db, no_any="ransomware")
    expect(0, "b2-2: changed", "changed", db, no_any="ransomware", no_out="f001.txt")
    expect(2, "b2-2: at-risk", "at-risk", db, "--all", out="R/f001.txt (16 bytes), backed up, but its copies", no_out="R/f001.txt (16 bytes), changed since")
    expect(0, "b2-2: Red takes them", "backup", db, ds["Red"], no_any="ransomware")

if want("b2-2-missing"):
    b, r, db, ds = setup("b22m", ("Red",), n=40)
    expect(0, "b2-2: first", "backup", db, ds["Red"])
    for i in range(30):
        write(os.path.join(r, "f%03d.txt" % i), "edited in week %d" % i)
    expect(0, "b2-2: accepted", "backup", db, ds["Red"], "--scan", "--accept-changes")
    for d, _, names in os.walk(ds["Red"]):
        for n in names:
            p = os.path.join(d, n)
            if n.startswith("f0") and "edited" in read(p):
                os.remove(p)
    expect(None, "b2-2: check", "check", db, ds["Red"])
    expect(None, "b2-2: scan after check", "scan", db, no_any="ransomware")
    expect(0, "b2-2: written again", "backup", db, ds["Red"], no_any="ransomware")

# Contents never backed up are said to be so, by name; no drive is asked for.
if want("b2-5"):
    b, r, db, ds = setup("b25", ("Red",), n=3)
    write(os.path.join(r, "short.txt"), "never on a drive")
    expect(0, "b2-5: scan", "scan", db)
    time.sleep(1.1)
    when = now()
    time.sleep(1.1)
    write(os.path.join(r, "f001.txt"), "edited before the first backup")
    os.remove(os.path.join(r, "short.txt"))
    os.rename(os.path.join(r, "f002.txt"), os.path.join(r, "renamed.txt"))
    expect(0, "b2-5: backup", "backup", db, ds["Red"], "--scan")
    for what, args in (("plan", ("restore-plan", db)), ("restore", ("restore", db, os.path.join(b, "out")))):
        o, e = expect(2, "b2-5: " + what, *args, "--before", when, any_=["never backed up", "f001.txt", "short.txt"], no_any=["1 on drives that are not connected", "other drives"])
    if tree(os.path.join(b, "out")) != {"f000.txt": "contents of f000.txt", "f002.txt": "contents of f002.txt"}:
        bad("b2-5: restored %r" % tree(os.path.join(b, "out")))

if want("b2-6"):
    b, r, db, ds = setup("b26", ("Red",), n=2)
    write(os.path.join(r, "empty.log"), "")
    write(os.path.join(r, "thesis.txt"), "real work")
    expect(0, "b2-6: backup", "backup", db, ds["Red"], "--scan")
    write(os.path.join(r, "thesis.txt"), "")
    expect(0, "b2-6: caught empty", "scan", db)
    write(os.path.join(r, "thesis.txt"), "real work, continued")
    expect(0, "b2-6: written again", "scan", db)
    expect(None, "b2-6: restore", "restore", db, os.path.join(b, "out"), no_any="empty.log")
    if read(os.path.join(b, "out", "thesis.txt")) != "real work":
        bad("b2-6: restored %r" % read(os.path.join(b, "out", "thesis.txt")))

# The date a file had then, though only its date changed since.
if want("a5-9"):
    b, r, db, ds = setup("a59", ("Red",), n=2)
    p = os.path.join(r, "f000.txt")
    os.utime(p, (1600000000, 1600000000))
    expect(0, "a5-9: backup", "backup", db, ds["Red"], "--scan")
    time.sleep(1.1)
    when = now()
    time.sleep(1.1)
    os.utime(p, (1700000000, 1700000000))
    expect(0, "a5-9: scan", "backup", db, ds["Red"], "--scan")
    expect(0, "a5-9: then", "restore", db, os.path.join(b, "then"), "--before", when)
    expect(0, "a5-9: now", "restore", db, os.path.join(b, "now"))
    got = [int(os.stat(os.path.join(b, d, "f000.txt")).st_mtime) for d in ("then", "now")]
    if got != [1600000000, 1700000000]:
        bad("a5-9: dates %r" % got)

# One backup with the clock a year ahead, then set right.
if want("b3-3"):
    b, r, db, ds = setup("b33", ("Red",), n=4)
    p = os.path.join(r, "f001.txt")
    ahead = {"BRODALF_TEST_CLOCK": str(365 * 86400)}
    write(p, "one")
    expect(0, "b3-3: right", "backup", db, ds["Red"], "--scan")
    write(p, "two two")
    expect(0, "b3-3: ahead", "backup", db, ds["Red"], "--scan", env=ahead)
    expect(0, "b3-3: check ahead", "verify", db, ds["Red"], env=ahead)
    time.sleep(1.1)
    write(p, "three three")
    expect(0, "b3-3: right again", "backup", db, ds["Red"], "--scan")
    time.sleep(1.1)
    when = now()
    time.sleep(1.1)
    write(p, "four four four")
    expect(0, "b3-3: last", "backup", db, ds["Red"], "--scan")
    expect(0, "b3-3: before", "restore", db, os.path.join(b, "out"), "--before", when)
    if read(os.path.join(b, "out", "f001.txt")) != "three three":
        bad("b3-3: got %r" % read(os.path.join(b, "out", "f001.txt")))
    year = time.strftime("%Y", time.localtime(time.time() + 365 * 86400))
    expect(None, "b3-3: status", "status", db, no_out="last backup: " + year)
    later = {"BRODALF_TEST_CLOCK": str(200 * 86400)}
    expect(None, "b3-3: due", "verify", db, ds["Red"], "--days", "30", env=later, no_any="nothing was read")

# Ransomware caught halfway: whoever restores is told where the files are.
if want("b3-4"):
    b, r, db, ds = setup("b34", ("Red", "Blue"), n=60)
    expect(0, "b3-4: backup", "backup", db, ds["Red"], ds["Blue"])
    full = tree(r)
    for i in range(40):
        os.remove(os.path.join(r, "f%03d.txt" % i))
        write(os.path.join(r, "f%03d.txt.locked" % i), "x7#%d" % i)
    expect(None, "b3-4: scan", "scan", db)
    for what, args in (("plan", ("restore-plan", db)), ("restore", ("restore", db, os.path.join(b, "plain")))):
        o, e = expect(2, "b3-4: " + what, *args, any_=["40 files are gone from", "--changed"], no_any="f001.txt.locked was never backed up")
        if "--changed" in o + e and "never backed up" in o + e and (o + e).index("--changed") > (o + e).index("never backed up"):
            bad("b3-4: %s does not say it first" % what)
    expect(0, "b3-4: changed", "restore", db, os.path.join(b, "back"), "--changed")
    if tree(os.path.join(b, "back")) != {k: v for k, v in full.items() if int(k[1:4]) < 40}:
        bad("b3-4: --changed gave %d files" % len(tree(os.path.join(b, "back"))))

print("%d failed" % len(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
