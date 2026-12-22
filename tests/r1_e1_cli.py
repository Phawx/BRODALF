#!/usr/bin/env python3
"""What a scan finds, by the command line.

folder   a file moved into a new folder of its own name, beside new files, or
         replaced by one: every file is in the database, on the drive and in
         a restore, and the two are not taken for look-alike names.
forget   deleted-forget on a name a file and then a folder had: the file and
         what is deleted in the folder.
moved    thousands of folders, each with a file of the same contents under
         another name, renamed: matched in about the time of a scan.

Run as  r1_e1_cli.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import os
import resource
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE, TMPDIR=STATE, HOME=STATE)


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def run(*args):
    """Exit code, output, and the processor time it took."""
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    r = subprocess.run([CLI, *args], env=ENV, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=900)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.returncode, r.stdout + r.stderr, after.ru_utime + after.ru_stime - before.ru_utime - before.ru_stime


def expect(what, code, *args, has=(), lacks=()):
    got, out, cpu = run(*args)
    if code is not None and got != code:
        bad("%s: exit %d, expected %d\n%s" % (what, got, code, out))
    for t in has:
        if t not in out:
            bad("%s: lacks %r\n%s" % (what, t, out))
    for t in lacks:
        if t in out:
            bad("%s: has %r\n%s" % (what, t, out))
    return out, cpu


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def tree(top):
    r = {}
    for d, _, fs in os.walk(top):
        for f in fs:
            p = os.path.join(d, f)
            r[os.path.relpath(p, top)] = open(p).read()
    return r


def begin(name):
    base = os.path.join(WORK, name)
    src, drive = os.path.join(base, "s"), os.path.join(base, "d")
    os.makedirs(src)
    os.makedirs(drive)
    return base, src, os.path.join(base, "c.brodalf"), drive


def whole(what, base, src, cat, n):
    """The database's files, and a restore, are what is in src."""
    out = os.path.join(base, "r%d" % n)
    expect(what + ": restore", 0, "restore", cat, out)
    if tree(out) != tree(src):
        bad("%s: restored %r, not %r" % (what, sorted(tree(out)), sorted(tree(src))))


base, src, cat, drive = begin("folder")
write(src + "/Garden", "version 1")
write(src + "/keep.txt", "keep")
expect("folder: new", 0, "new", cat, src)
expect("folder: drive", 0, "drive", cat, drive, "One")
expect("folder: back up", None, "backup", cat, drive, "--scan", has=["2 copied"])
write(src + "/Garden", "version 2, longer")
expect("folder: back up v2", None, "backup", cat, drive, "--scan", has=["1 copied"])
os.rename(src + "/Garden", src + "/x")
os.makedirs(src + "/Garden")
os.rename(src + "/x", src + "/Garden/Garden")
write(src + "/Garden/photo1.jpg", "photo")
write(src + "/Garden/2026/budget.xlsx", "budget")
expect("folder: back up the folder", None, "backup", cat, drive, "--scan",
       has=["scanned 4 files", "2 new", "1 moved or renamed", "s/Garden -> s/Garden/Garden", "2 copied"],
       lacks=["a file is a folder now", "nothing new"])
whole("folder", base, src, cat, 1)
expect("folder: both versions", 0, "versions", cat, "s", "Garden/Garden", has=["v2", "v1", "s/Garden"], lacks=["no copy"])
# Moved elsewhere, and a folder in its place.
os.rename(src + "/keep.txt", src + "/old.txt")
write(src + "/keep.txt/a/1", "one")
write(src + "/keep.txt/2", "two")
expect("folder: moved elsewhere", None, "backup", cat, drive, "--scan", has=["1 moved or renamed", "2 new", "2 copied"])
whole("folder: moved elsewhere", base, src, cat, 2)
# Replaced: a deleted file, and a folder of its name.
os.remove(src + "/old.txt")
write(src + "/old.txt/now.txt", "now")
expect("folder: replaced", None, "backup", cat, drive, "--scan", has=["a file is a folder now: old.txt", "1 deleted", "1 copied"])
whole("folder: replaced", base, src, cat, 3)
expect("folder: tree", 0, "tree", cat, has=["     old.txt/", " x   old.txt  "], lacks=["looks like another name"])
expect("folder: search", 0, "search", cat, "old.txt", has=["s/old.txt/"], lacks=["looks like another name"])

expect("forget: versions are the file's", 0, "versions", cat, "s", "old.txt", has=["v1"])
os.remove(src + "/old.txt/now.txt")
write(src + "/old.txt/later.txt", "later")
expect("forget: scan", 0, "scan", cat)
expect("forget: both", 0, "deleted-forget", cat, "s/old.txt", "--yes", has=["2 deleted files"])
expect("forget: none left", 0, "deleted", cat, has=["no deleted files"])
expect("forget: the folder stays", 0, "scan", cat, has=["0 new, 0 changed, 0 moved or renamed, 0 deleted"])

base, src, cat, drive = begin("moved")
N = 4000
for i in range(N):
    write("%s/a/f%05d/m%05d" % (src, i, i), "the same in each")
expect("moved: new", 0, "new", cat, src)
_, first = expect("moved: first scan", 0, "scan", cat, has=["%d new" % N])
os.rename(src + "/a", src + "/b")
_, after = expect("moved: scan after the rename", 0, "scan", cat, has=["0 new, 0 changed, %d moved or renamed, 0 deleted" % N])
print("moved: first scan %.2f s of processor time, after the rename %.2f s" % (first, after))
if after > 8 * first + 1:  # 25 times and more when each folder went through every file alike
    bad("moved: the scan after the rename took %.1f s of processor time, the first %.1f s" % (after, first))

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
