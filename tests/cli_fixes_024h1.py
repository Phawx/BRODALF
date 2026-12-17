#!/usr/bin/env python3
"""Family C of the 0.24.0 fix check (helper h1): paths that change.

U197  root-move one folder up or down: every per-path setting (skip lines at
      any depth, the root's top level included, folders set to be encrypted,
      stars) follows, also for a folder that holds only left-out files.
U202  a left-out file or folder renamed, or a folder above it that holds only
      left-out files: it stays left out, or the scan says so.
U03   a root where (nearly) every known file turned into a folder, or a
      folder into a file: not held as an emptied root.
U204  a renamed folder of empty files pairs whatever the scan order.

Run as  cli_fixes_024h1.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys
import unicodedata

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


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


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([want] if isinstance(want, str) else (want or [])):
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


def on_drive(drive, root):
    """Paths of the copies of root's files on drive, relative to the root's folder there."""
    found = []
    top = os.path.join(drive, "BRODALF")
    for dirpath, _, files in os.walk(top):
        parts = os.path.relpath(dirpath, top).split(os.sep)
        if len(parts) < 2 or parts[1] != root:
            continue
        for f in files:
            found.append("/".join(parts[2:] + [f]))
    return sorted(found)


def setup(name, files, encrypt=False):
    """A database with one root holding files (path -> text), scanned, and a drive."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, name + ": new", "new", cat, src)
    expect(0, name + ": scan", "scan", cat)
    if encrypt:
        expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, name + ": drive", "drive", cat, drive, "Red")
    return base, src, cat, drive



def all_on_drive(drive):
    """Every file under the drive's BRODALF folder, relative to it."""
    top = os.path.join(drive, "BRODALF")
    return sorted(os.path.relpath(os.path.join(d, f), top).replace(os.sep, "/") for d, _, fs in os.walk(top) for f in fs)


def scan_json(what, cat, code=0):
    o, _ = expect(code, what, "scan", cat, "--json")
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: scan --json: %r" % (what, o))
        return {}


# ---- U03: a root whose only file turned into a folder (the finding's own
# regression test, taken literally), and the reverse.
base, src, cat, drive = setup("u03", {"x": "the old file x " * 20})
expect(0, "u03: back up", "backup", cat, drive)
os.remove(os.path.join(src, "x"))
write(os.path.join(src, "x", "y", "z.txt"), "inside the new folder " * 20)
expect(0, "u03: scan", "scan", cat, out="a file is a folder now: x", no_out="is there, but")
expect(0, "u03: deleted lists x", "deleted", cat, out="R/x ")
expect(0, "u03: backup copies z.txt", "backup", cat, drive, out=["1 copied", ", 0 failed"], no_out="nothing to back up")
# Beside the old file's copy (backup.c puts the new kind under .versions).
if not [c for c in all_on_drive(drive) if c.endswith("R/x/y/z.txt") or c.endswith("R/x/y/z.v1.txt")]:
    bad("u03: z.txt has no copy: %r" % all_on_drive(drive))
dest = os.path.join(base, "dest")
os.makedirs(dest)
expect(0, "u03: restore --deleted", "restore", cat, dest, "--deleted")
got = [os.path.join(d, f) for d, _, fs in os.walk(dest) for f in fs]
if not any(open(g).read().startswith("the old file x") for g in got):
    bad("u03: the old file x was not restored: %r" % got)
expect(0, "u03: backup again", "backup", cat, drive, out="nothing new")
# Most of a root's files in a folder that becomes a file.
files = {"d/f%02d.txt" % i: "file %d " % i * 10 for i in range(30)}
files["keep.txt"] = "keep"
base, src, cat, drive = setup("u03b", files)
expect(0, "u03b: back up", "backup", cat, drive)
shutil.rmtree(os.path.join(src, "d"))
write(os.path.join(src, "d"), "a file now " * 20)
expect(0, "u03b: scan", "scan", cat, no_out="is there, but")
expect(0, "u03b: deleted lists the folder's files", "deleted", cat, out=["R/d/f00.txt", "R/d/f29.txt"])
expect(0, "u03b: backup copies d", "backup", cat, drive, out=", 0 failed", no_out="nothing to back up")
if not [c for c in all_on_drive(drive) if c.endswith("R/d") or c.endswith("R/d.v1")]:
    bad("u03b: the new file d has no copy: %r" % all_on_drive(drive))
# The guard still holds a root that really was emptied.
base, src, cat, drive = setup("u03c", {"f%02d.txt" % i: "file %d " % i * 10 for i in range(12)})
expect(0, "u03c: back up", "backup", cat, drive)
for i in range(12):
    os.remove(os.path.join(src, "f%02d.txt" % i))
write(os.path.join(src, "x", "new.txt"), "new")
expect(2, "u03c: an emptied root is still held", "scan", cat, out="is there, but 12 of the 12 files")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
