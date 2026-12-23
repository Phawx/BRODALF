#!/usr/bin/env python3
"""What BRODALF says of drives that are not what they seem, command line.

gone     copies deleted from a plugged-in drive are noticed by the next command
         (a folder of them, or one alone) and copied again by the next backup;
         one met missing by verify has all of them looked for; a drive that
         went is not one whose copies are gone.
clone    a drive on two disks at once: said once a command, the same place
         first each time, in the past tense once one is unplugged; a check
         with both plugged in says that it settles nothing (exit 2); --new makes
         the copy a drive of its own, whose copies count once read back, and
         the original counts again when its disk is told from the copy's.
older    an older image put back is not said to be on another disk.
wiped    need, at-risk and backup --plugged end with 0 while no file is short;
         status and its JSON call nothing on it, or on a drive marked lost,
         up to date.
noid     a plugged-in drive with no ID file is said by need, at-risk, status
         and drives, with the command.
stopped  at-risk, pending and sets name a stopped root; the JSON counts them.
tree     says how many files are there only as an older version.
test     a passed drive test says when the system does not tell whether the
         drive was unplugged.
image    a drive in a disk image file on the disk of the files is on that disk
         (needs root and loop devices; else skipped).

Run as  r1_e2_drives.py <brodalf-cli-hw> <empty work folder> [name ...]
(POSIX only). brodalf-cli-hw is the command line with tests/hw_hook.c.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
ONLY = set(sys.argv[3:])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE, HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["HOME"])
HW = {}


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def run(code, what, *args, has=(), lacks=(), env=None, cli=None):
    e = dict(ENV, **(env or {}))
    if HW:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    p = subprocess.run([cli or CLI, *args], cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=180)
    o = p.stdout + p.stderr
    if code is not None and p.returncode != code:
        bad("%s: exit %d, not %d\n%s" % (what, p.returncode, code, o))
    for w in [has] if isinstance(has, str) else has:
        if w not in o:
            bad("%s: lacks %r\n%s" % (what, w, o))
    for w in [lacks] if isinstance(lacks, str) else lacks:
        if w in o:
            bad("%s: has %r\n%s" % (what, w, o))
    return p.stdout if "--json" in args else o


def disk(folder, tag):
    HW[folder] = "Disk|S-%s|1000000000|V-%s|%s" % (tag, tag, tag)


def story(tag, *drives, roots=("Home", "Pics")):
    """A database of roots of 6 files each, backed up to the drives, each a
    disk of its own. The folder all of it is in is looked in for drives."""
    HW.clear()
    b = os.path.join(WORK, tag)
    for r in roots:
        os.makedirs(os.path.join(b, "src", r, "sub"))
        for i in range(6):
            with open(os.path.join(b, "src", r, "sub" if i % 2 else "", "%s%d.txt" % (r, i)), "w") as f:
                f.write("%s %d\n" % (r, i))
    disk(b, tag + "PC")
    ENV["BRODALF_TEST_MOUNTS"] = b
    db = os.path.join(b, "c.brodalf")
    run(0, tag, "new", db, *[os.path.join(b, "src", r) for r in roots])
    run(0, tag, "scan", db)
    for d in drives:
        os.makedirs(os.path.join(b, d))
        disk(os.path.join(b, d), tag + d)
        run(0, tag, "drive", db, os.path.join(b, d), d)
    if drives:
        run(0, tag, "backup", db, *drives)
    return b, db


def held(b, d):
    return glob.glob(os.path.join(b, d, "BRODALF", "*-*-*"))[0]


def tests(name):
    return not ONLY or name in ONLY


if tests("gone"):
    b, db = story("gone", "Red", "Blue")
    run(0, "gone: before", "need", db, lacks="gone")
    shutil.rmtree(os.path.join(held(b, "Red"), "Home"))
    run(2, "gone: a folder", "need", db, has=['6 copies on "Red" are gone', "6 of 12 files"])
    # A command that only looks keeps what it found: the next one need not
    # find it again.
    run(2, "gone: kept", "need", db, has="6 of 12 files", lacks="are gone")
    run(0, "gone: copied again", "backup", db, "--plugged", has="6 copied")
    run(0, "gone: whole again", "need", db)
    os.remove(os.path.join(held(b, "Red"), "Pics", "Pics0.txt"))
    # Written at once, and noticed by the backup itself.
    run(0, "gone: one copy, seen by the backup", "backup", db, "Red", has=['1 copy on "Red" is gone', "1 copied"])
    # Met by verify, which reads only what is due: the rest is looked for too.
    top = held(b, "Red")
    run(0, "gone: read back", "check", db, "Red")
    os.remove(os.path.join(top, "Home", "Home0.txt"))
    os.utime(os.path.join(top, "Home", "Home2.txt"))
    with open(os.path.join(top, "Home", "Home2.txt"), "a") as f:
        f.write("longer")
    o = run(None, "gone: sizes", "status", db, "Red", has=["has another size than it was written with", "1 copy on \"Red\" is gone"])
    if "2 copies missing or damaged" not in o:
        bad("gone: status\n" + o)
    # The drive itself went, its mount point still there: nothing is marked.
    os.rename(os.path.join(b, "Blue"), os.path.join(b, "Blue-away"))
    os.makedirs(os.path.join(b, "Blue"))
    run(None, "gone: an empty mount point", "need", db, lacks='copies on "Blue" are gone')
    os.rmdir(os.path.join(b, "Blue"))
    os.rename(os.path.join(b, "Blue-away"), os.path.join(b, "Blue"))

if tests("clone"):
    for tell in (1, 0):
        b, db = story("clone%d" % tell, "Red", "Blue")
        red, copy = os.path.join(b, "Red"), os.path.join(b, "Copy")
        shutil.copytree(red, copy)
        if tell:
            disk(copy, "cloneC")
        else:  # neither disk says anything of itself, as sector for sector copies on cheap sticks
            HW[red] = HW[copy] = "||1000000000|V-same|"
        first = "%s, where it was seen first, and %s." % (red, copy)
        for cmd in ("need", "status", "sets", "at-risk"):
            o = run(None, "clone: " + cmd, cmd, db, has=first)
            if o.count("two places at once") != 1:
                bad("clone: %s says it %d times\n%s" % (cmd, o.count("two places at once"), o))
        run(2, "clone: a check with both", "check", db, "Red", has=["12 read back ok", "still plugged in at two places"])
        os.rename(copy, copy + "-off")
        ENV["BRODALF_TEST_MOUNTS"] = os.path.join(b, "none")
        run(2, "clone: one unplugged", "need", db, has="was plugged in at two places at once", lacks="is plugged in at two places")
        ENV["BRODALF_TEST_MOUNTS"] = b
        os.rename(copy + "-off", copy)
        run(1, "clone: another name", "drive", db, copy, "Big one", has=["is a copy of the other", 'drive %s %s "Big one" --new' % (db, copy)],
            lacks="drive-rename")
        run(1, "clone: a name taken", "drive", db, copy, "Blue", "--new", has="already")
        n = len(os.listdir(held(b, "Copy")))
        o = run(0, "clone: a drive of its own", "drive", db, copy, "Big one", "--new", has=["12 copies", "read back"])
        if len(os.listdir(held(b, "Copy"))) < n + 1 or not os.path.exists(os.path.join(held(b, "Copy"), "BRODALF.media.copied")):
            bad("clone: the old ID file was not kept")
        run(0 if tell else 2, "clone: the original", "need", db, lacks="is plugged in at two places")
        if ("Check \"Red\" too" in o) == bool(tell):
            bad("clone: Red counts again %s\n%s" % ("at once" if not tell else "only after a check", o))
        if not tell:
            run(0, "clone: check Red", "check", db, "Red")
        run(0, "clone: check the copy", "check", db, "Big one", has="12 read back ok")
        ds = {d["label"]: d for d in json.loads(run(0, "clone: drives", "drives", db, "--json"))}
        if ds["Big one"]["copies"] != 12 or (tell and any(d["uncounted"] for d in ds.values())):
            bad("clone: %r" % ds)
        run(0, "clone: nothing to copy", "backup", db, "Big one", has="nothing new")
        run(1, "clone: a drive that is no copy", "drive", db, red, "Other", "--new", has="already is the drive \"Red\"")

if tests("older"):
    b, db = story("older", "Red", "Blue")
    red = os.path.join(b, "Red")
    shutil.copytree(red, os.path.join(b, "image"))
    shutil.rmtree(os.path.join(held(b, "image")))  # not a drive that is plugged in
    keep = os.path.join(WORK, "older-image")
    shutil.copytree(red, keep)
    with open(os.path.join(b, "src", "Home", "later.txt"), "w") as f:
        f.write("later")
    run(0, "older: scan", "scan", db)
    run(0, "older: backup", "backup", db, "Red", "Blue")
    shutil.rmtree(red)
    shutil.copytree(keep, red)
    run(2, "older: need", "need", db, has="is it an older copy of the drive")
    for cmd in ("drives", "status"):
        run(0, "older: " + cmd, cmd, db, has="an older copy of the drive", lacks=["ID was found on two disks", "turned up on another disk"])
    if [d["uncounted_why"] for d in json.loads(run(0, "older: json", "drives", db, "--json")) if d["label"] == "Red"] != ["older_copy_of_the_drive"]:
        bad("older: uncounted_why")

if tests("wiped"):
    b, db = story("wiped", "Red", "Blue", "Green")
    shutil.rmtree(os.path.join(b, "Green", "BRODALF"))
    for cmd in (("need", db), ("at-risk", db), ("backup", db, "--plugged")):
        run(0, "wiped: " + cmd[0], *cmd, has='"Green" looks wiped')
    run(0, "wiped: status", "status", db, "Green", has="held, but not counted: 12 files", lacks=["up to date", "copies of the database", "not read back"])
    s = json.loads(run(0, "wiped: json", "status", db, "Green", "--json"))[0]
    if (s["files_current"], s["files_held"], s["counts"]) != (0, 12, False):
        bad("wiped: %r" % s)
    shutil.rmtree(os.path.join(b, "Blue", "BRODALF"))
    for cmd in (("need", db), ("at-risk", db), ("backup", db, "--plugged")):
        run(2, "wiped: files short: " + cmd[0], *cmd)
    run(0, "wiped: lost", "drive-lost", db, "Red", "lost", "--yes")
    run(0, "wiped: lost, status", "status", db, "Red", has="held, but not counted: 12 files", lacks="up to date")

if tests("noid"):
    b, db = story("noid", "Red", "Blue")
    f = os.path.join(held(b, "Red"), "BRODALF.media")
    for how, word in ((lambda: os.rename(f, f + "-x"), "gone"), (lambda: open(f, "w").close(), "damaged")):
        how()
        for cmd in ("need", "at-risk", "status", "drives"):
            run(0, "noid: " + cmd, cmd, db, has=["its drive ID file is " + word, "drive %s %s --same Red" % (db, os.path.join(b, "Red"))])

if tests("stopped"):
    b, db = story("stopped", "Red", "Blue")
    run(0, "stopped", "root-stop", db, "Pics")
    for cmd in ("at-risk", "pending", "sets", "need", "status"):
        run(0, "stopped: " + cmd, cmd, db, has="is stopped: its 6 files are no longer backed up")
    for cmd in ("at-risk", "pending", "need"):
        if json.loads(run(0, "stopped: json", cmd, db, "--json")).get("roots_stopped") != 1:
            bad("stopped: %s --json" % cmd)

if tests("tree"):
    b, db = story("tree", "Red", "Blue")
    with open(os.path.join(b, "src", "Home", "sub", "Home1.txt"), "a") as f:
        f.write("changed")
    run(0, "tree: scan", "scan", db)
    run(0, "tree", "tree", db, has=["Home  (%s)  6 of 6 available, 1 only as an older version" % os.path.join(b, "src", "Home"),
                                    "(3 of 3 available, 1 only as an older version)"])

if tests("test"):
    b, db = story("test", "Red")
    env = {"BRODALF_TEST_FREE": "1000000"}
    for plugged, has, lacks in ((None, "counts only if", "was not unplugged since"), ("a", "was not unplugged since", "counts only if")):
        e = dict(env, **({"BRODALF_TEST_PLUGGED": plugged} if plugged else {}))
        run(0, "test: write", "drive-test", db, "Red", "write", "--yes", env=e)
        run(0, "test: read", "drive-test", db, "Red", "read", env=e, has=["passed the drive test", has], lacks=lacks)

if tests("image"):
    b, db = story("image")
    HW.clear()
    ENV.pop("BRODALF_TEST_MOUNTS")
    real = os.path.join(os.path.dirname(CLI), "brodalf-cli")
    img, at = os.path.join(b, "drive.img"), os.path.join(b, "mnt")
    os.makedirs(at)
    with open(img, "wb") as f:
        f.truncate(60 << 20)
    ok = os.geteuid() == 0 and shutil.which("mkfs.ext4") and subprocess.run(["mkfs.ext4", "-q", img]).returncode == 0 and \
        subprocess.run(["mount", "-o", "loop", img, at], stderr=subprocess.DEVNULL).returncode == 0
    if not ok:
        print("image: skipped (no loop devices, or not root)")
    else:
        try:
            db = os.path.join(b, "real.brodalf")
            run(0, "image: new", "new", db, os.path.join(b, "src", "Home"), cli=real)
            run(0, "image: scan", "scan", db, cli=real)
            run(0, "image", "drive", db, at, "Image", has="on the same disk as your files", cli=real)
        finally:
            subprocess.run(["umount", at])

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
