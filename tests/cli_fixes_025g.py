#!/usr/bin/env python3
"""Critique of 0.25.0, helper g: two gaps the review of the merged fixes
found, and the window app's good-copy folder. Each block is named by the
critique's number.

1   a backup root the scan holds after root-move (its files not where they
    were, its skip list unable to follow them) is held in every session:
    at-risk and need count and name it with the way on, roots tags it,
    a backup leaves it out (not even a file still at its old path in the
    new folder is copied), scan --gone says it is no way on, and the hold
    ends when the skip list is changed.
21  a failure part way through moving a renamed left-out file's history
    (merge_left_out) undoes the whole move: the old file keeps its versions
    and copies. The failure is made by a trigger put in the database
    (tests/cli_fixture.c sql).
W6  the folder the window app restores a damaged file's good copy into
    (.brodalf-good-copy) is never scanned or backed up.

Run as  cli_fixes_025g.py <brodalf-cli> <empty work folder> --fixture=<cli_fixture> [1 21 W6 ...]  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys

ARGS = [a for a in sys.argv[1:] if not a.startswith("--fixture=")]
FIXTURE = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[1:] if a.startswith("--fixture=")] or [None])[0]
CLI = os.path.abspath(ARGS[0])
WORK = os.path.abspath(ARGS[1])
ONLY = [a.upper() for a in ARGS[2:]]  # run only these blocks, for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


def want(block):
    return not ONLY or block in ONLY


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for w_, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([w_] if isinstance(w_, str) else (w_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def all_on_drive(drive):
    """Every file under the drive's BRODALF folder, relative to it."""
    top = os.path.join(drive, "BRODALF")
    return sorted(os.path.relpath(os.path.join(d, f), top).replace(os.sep, "/") for d, _, fs in os.walk(top) for f in fs)


def setup(name, files, top="R"):
    """A database with one root `top` holding files (path -> text), scanned, and a drive."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, top)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, name + ": new", "new", cat, src)
    expect(0, name + ": scan", "scan", cat)
    expect(0, name + ": drive", "drive", cat, drive, "Red")
    return base, src, cat, drive


def left_out_on_drive(drive, names=(".pw", "disk.img")):
    return [c for c in all_on_drive(drive) if any(c.endswith(n) or n + "." in c for n in names)]


def db(cat, sql):
    """Runs sql in the database with tests/cli_fixture.c; the rows, as lists of strings."""
    p = subprocess.run([FIXTURE, "sql", cat, sql], cwd=WORK, env=ENV, capture_output=True, text=True, timeout=60)
    if p.returncode != 0:
        bad("cli_fixture sql %r: %s" % (sql, p.stderr))
        return [["-1"]]
    return [l.split("\t") for l in p.stdout.splitlines()]


# ---- 1: the root-move hold lasts, and everything names it.
if want("1"):
    base = os.path.join(WORK, "c1")
    src = os.path.join(base, "Docs")
    files = {"Sub/x.pw": "a password " * 20, "top.pw": "top secret " * 20, "keep.txt": "keep " * 30,
             "k2.txt": "keep two " * 30, "k3.txt": "keep three " * 30, "k4.txt": "keep four " * 30}
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, "1: new", "new", cat, src)
    for line in ("/Sub/x.pw", "/top.pw"):
        expect(0, "1: skip " + line, "skip", cat, "--root", "Docs", "--add", line)
    expect(0, "1: scan", "scan", cat)
    expect(0, "1: drive", "drive", cat, drive, "Red")
    n = os.path.join(base, "N")
    # Each file in a folder of its own, but keep.txt still at its old path.
    for rel in ("Sub/x.pw", "top.pw", "k2.txt", "k3.txt", "k4.txt"):
        write(os.path.join(n, "f-" + rel.replace("/", "-"), "x", rel), files[rel])
    write(os.path.join(n, "keep.txt"), files["keep.txt"])
    write(os.path.join(n, "new.txt"), "a new file " * 10)
    shutil.rmtree(src)
    expect(0, "1: root-move", "root-move", cat, "Docs", n)
    expect(2, "1: scan holds the root", "scan", cat, out="it is not scanned or backed up until they can")
    # Every later command is a session of its own.
    o, _ = expect(2, "1: at-risk --json", "at-risk", cat, "--json")
    try:
        if json.loads(o).get("roots_held") != 1:
            bad("1: at-risk --json does not count the held root: %r" % o[:400])
    except ValueError:
        bad("1: at-risk --json is not JSON: %r" % o[:400])
    expect(2, "1: at-risk names it", "at-risk", cat,
           out=["backup root Docs (%s) is left out of backups: it was pointed at a folder where its files are not" % n,
                "root-move", "skip"])
    o, _ = expect(None, "1: need --json", "need", cat, "--json")
    try:
        if json.loads(o).get("roots_held") != 1:
            bad("1: need --json does not count the held root: %r" % o[:400])
    except ValueError:
        bad("1: need --json is not JSON: %r" % o[:400])
    expect(None, "1: need names it", "need", cat, out="it was pointed at a folder where its files are not as they")
    expect(None, "1: roots tags it", "roots", cat, out="pointed where its files are not as they were: left out of backups")
    expect(None, "1: preview leaves it out", "preview", cat, drive,
           out="left out: Docs (%s): it was pointed at a folder where its files are not as they were" % n)
    o, e = expect(None, "1: back up leaves it out", "backup", cat, drive)
    if "is left out of this backup: it was pointed at a folder where its files are not as they were" not in o + e:
        bad("1: the backup does not say it left the root out:\n%s%s" % (o, e))
    got = [c for c in all_on_drive(drive) if "/Docs/" in c]
    if got:
        bad("1: files of the held root reached the drive: %r" % got)
    o, e = expect(2, "1: scan --gone", "scan", cat, "--gone", "Docs",
                  no_out="folder holds its files", no_err="folder holds its files")
    if "files are not gone" not in o + e or "root-move" not in o + e:
        bad("1: scan --gone does not say its files are not gone, nor the way on:\n%s%s" % (o, e))
    expect(0, "1: deleted lists nothing", "deleted", cat, out="no deleted files")
    # The user leaves them out where they are now: the hold ends.
    write(os.path.join(base, "skip.txt"), "/f-Sub-x.pw/x/Sub/x.pw\n/f-top.pw/x/top.pw\n")
    expect(0, "1: skip --set", "skip", cat, "--root", "Docs", "--set", os.path.join(base, "skip.txt"))
    expect(0, "1: scan after the skip list changed", "scan", cat, no_out="is not scanned")
    o, _ = expect(None, "1: at-risk --json after", "at-risk", cat, "--json")
    if '"roots_held":0' not in o.replace(" ", ""):
        bad("1: the hold did not end: %r" % o[:400])
    expect(None, "1: back up after", "backup", cat, drive, no_out="left out of this backup")
    got = all_on_drive(drive)
    if [c for c in got if c.endswith(".pw")]:
        bad("1: left-out files reached the drive: %r" % got)
    for name in ("Docs/keep.txt", "Docs/new.txt", "Docs/f-k2.txt/x/k2.txt"):
        if not [c for c in got if c.endswith(name)]:
            bad("1: %s is not backed up once the hold ended: %r" % (name, got))

# ---- 21: a failed merge of a renamed left-out file is undone whole.
if want("21") and not FIXTURE:
    bad("21: needs --fixture=<cli_fixture>")
elif want("21"):
    base, src, cat, drive = setup("c21", {"Big/movie.mkv": "a film " * 300, "Big/readme.txt": "read me " * 20,
                                          "keep.txt": "keep " * 40})
    expect(None, "21: back up", "backup", cat, drive)
    expect(0, "21: leave out", "skip", cat, "--root", "R", "--add", "/Big/movie.mkv")
    expect(0, "21: scan after leaving out", "scan", cat)
    before = db(cat, "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                     " WHERE n.rel_path LIKE 'Big/%.mkv'")[0][0]
    if before != "1":
        bad("21: the left-out file should have one copy before: %r" % before)
    # Without a failure the merge is done, as before.
    os.rename(os.path.join(src, "Big", "movie.mkv"), os.path.join(src, "Big", "film.mkv"))
    expect(None, "21: scan with no failure", "scan", cat, out="left out still, where it is now: /Big/film.mkv")
    expect(0, "21: deleted names it where it is now", "deleted", cat, out=["R/Big/film.mkv", "Red"])
    os.rename(os.path.join(src, "Big", "film.mkv"), os.path.join(src, "Big", "film2.mkv"))
    # A step after its versions are moved fails, as on a full disk.
    db(cat, "CREATE TRIGGER fail_merge BEFORE UPDATE OF gone_ms ON nodes WHEN new.left_out=1 AND old.moved_from IS NOT NULL"
            " BEGIN SELECT RAISE(ABORT, 'injected failure'); END")
    expect(None, "21: scan with the failure", "scan", cat,
           out="Big/film2.mkv is left out, renamed or moved from R/Big/film.mkv, but the database could not move its history")
    db(cat, "DROP TRIGGER fail_merge")
    after = db(cat, "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                    " WHERE n.rel_path LIKE 'Big/%.mkv'")[0][0]
    if after != "1":
        bad("21: the left-out file's copy record was lost when the merge failed: %r" % after)
    expect(0, "21: deleted still lists it with its copy", "deleted", cat, out=["R/Big/film.mkv", "Red"])
    expect(None, "21: backup copies nothing of it", "backup", cat, drive)
    if [c for c in all_on_drive(drive) if c.endswith("film2.mkv")]:
        bad("21: the renamed left-out file reached the drive: %r" % all_on_drive(drive))

# ---- W6: the good-copy folder of the window app is never backed up.
if want("W6"):
    base, src, cat, drive = setup("cw6", {"Docs/a.txt": "a " * 40, "Docs/.brodalf-good-copy/a.txt": "good " * 40,
                                          "Docs/.brodalf-good-copy-2/a.txt": "good two " * 40,
                                          "Docs/.brodalf-good-copy-x/b.txt": "not ours " * 40})
    expect(None, "W6: back up", "backup", cat, drive)
    got = all_on_drive(drive)
    if [c for c in got if ".brodalf-good-copy/" in c or ".brodalf-good-copy-2/" in c]:
        bad("W6: a good-copy folder was backed up: %r" % got)
    if not [c for c in got if c.endswith("Docs/a.txt")] or not [c for c in got if c.endswith(".brodalf-good-copy-x/b.txt")]:
        bad("W6: files beside it were not backed up: %r" % got)

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
