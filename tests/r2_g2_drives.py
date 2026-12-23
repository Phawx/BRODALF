#!/usr/bin/env python3
"""What a plugged-in drive really holds decides what counts, command line.

trunc    every copy cut to nothing: none counts, and a backup writes them again.
same     every copy overwritten in place, same size; encid: encrypted and renamed, the drive ID file left; enc: that too.
         need says so (exit 2) and what to do now, nothing on the drive counts
         or is written to, and the way on it names ends with nothing short.
some     most copies encrypted, a few left, no ID file: --same, then check.
empty    the folder left, nothing in it: wiped, not "still counts".
few      a handful of copies replaced: marked, and copied again by a backup.
others   a backup of all drives leaves the one that was hit alone.
db       the copies of the database gone, or overwritten: said, and put there.
letter   a place is no identity: another disk at a drive's place can hold a
         backup root, and a new disk at a root's place can be a drive; the
         root's own disk cannot.
place    an extra place in a backup root, set up in either order; its copies
         are not backed up as files.
key      a drive the newest recovery key does not open yet is said to be so.

Run as  r2_g2_drives.py <brodalf-cli-hw> <empty work folder> [name ...]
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


def story(tag, *drives, roots=("Home", "Pics"), each=30):
    """A database of roots of so many files each, backed up to the drives, each a
    disk of its own. The folder all of it is in is looked in for drives."""
    HW.clear()
    b = os.path.join(WORK, tag)
    for r in roots:
        os.makedirs(os.path.join(b, "src", r, "sub"))
        for i in range(each):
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


def files(top, keep=()):
    return sorted(os.path.join(r, f) for r, _, ff in os.walk(top) for f in ff if f not in keep)


def noise(n):
    return os.urandom(n)


def hit(b, d, how):
    """What ransomware does to a plugged-in drive's folder."""
    top = held(b, d)
    if how in ("trunc", "same"):
        for f in files(os.path.join(top, "Home")) + files(os.path.join(top, "Pics")):
            n = os.path.getsize(f)
            with open(f, "wb") as o:
                o.write(b"" if how == "trunc" else noise(n))
        return
    for k, f in enumerate(files(top, ("BRODALF.media",) if how == "encid" else ())):
        if how == "some" and "Home" in f and k % 5 == 0:
            continue
        n = os.path.getsize(f)
        with open(f + ".locked", "wb") as o:
            o.write(noise(n + 64))
        os.remove(f)


def tree_of(b, d):
    r = {}
    for f in files(os.path.join(b, d)):
        with open(f, "rb") as i:
            r[f] = i.read()
    return r


def whole(what, b, db, d):
    run(0, what + ": nothing short after it", "need", db, lacks=["ransomware", "wiped"])
    run(0, what + ": every copy reads back", "check", db, d, lacks="damaged:")


for how in ("same", "encid", "enc"):
    if not tests(how):
        continue
    b, db = story(how, "Red", "Blue")
    red = os.path.join(b, "Red")
    hit(b, "Red", how)
    before = tree_of(b, "Red")
    o = run(2, how + ": need", "need", db, has=["looks hit by ransomware", "Unplug it now", "60 of 60 files"])
    way = "--wiped Red" if how == "enc" else "brodalf-cli check "
    if way not in o:
        bad("%s: need does not name the way on (%s)\n%s" % (how, way, o))
    run(2, how + ": and again", "need", db, has="looks hit by ransomware")
    run(None, how + ": drives", "drives", db, has="looks hit by ransomware")
    j = json.loads(run(None, how + ": drives --json", "drives", db, "--json"))
    d = [x for x in j if x["label"] == "Red"][0]
    if not d.get("looks_hit_by_ransomware"):
        bad("%s: JSON %r" % (how, d))
    o = run(None, how + ": backup", "backup", db, red, has="ransomware")
    if tree_of(b, "Red") != before:
        bad(how + ": the backup wrote to the drive")
    if how == "enc":
        run(None, how + ": not with its copies", "drive", db, red, "--same", "Red", "--yes")
        if tree_of(b, "Red") != before:
            bad(how + ": --same wrote to the drive")
        run(0, how + ": wiped", "drive", db, red, "--wiped", "Red", "--yes")
    else:
        run(None, how + ": check", "check", db, red)
        run(2, how + ": checked, none was whole", "need", db, lacks="ransomware", has="60 of 60 files")
    run(0, how + ": backup after", "backup", db, red, has="60 copied")
    whole(how, b, db, red)
    # Nothing that was there went.
    now = tree_of(b, "Red")
    if how == "enc" and any(now.get(f) != t for f, t in before.items()):
        bad(how + ": a file on the drive changed")

if tests("trunc"):
    b, db = story("trunc", "Red", "Blue")
    hit(b, "Red", "trunc")
    run(2, "trunc: need", "need", db, has=['60 copies on "Red" have another size', "60 of 60 files"])
    run(0, "trunc: backup", "backup", db, "Red", has="60 copied")
    whole("trunc", b, db, "Red")

if tests("some"):
    b, db = story("some", "Red", "Blue")
    red = os.path.join(b, "Red")
    hit(b, "Red", "some")
    run(2, "some: need", "need", db, has=["looks hit by ransomware", "--same Red", "brodalf-cli check ", "60 of 60 files"])
    run(0, "some: --same", "drive", db, red, "--same", "Red", "--yes")
    run(2, "some: not counted yet", "need", db, has="60 of 60 files")
    run(None, "some: check", "check", db, red)
    o = run(2, "some: those left count", "need", db, lacks="ransomware")
    if "60 of 60 files" in o:
        bad("some: none of the copies left counts\n" + o)
    run(0, "some: backup", "backup", db, red)
    whole("some", b, db, red)

if tests("empty"):
    b, db = story("empty", "Red", "Blue")
    red = os.path.join(b, "Red")
    for f in files(red):
        os.remove(f)
    run(None, "empty: need", "need", db, has="wiped", lacks="ransomware")
    j = json.loads(run(None, "empty: drives", "drives", db, "--json"))
    d = [x for x in j if x["label"] == "Red"][0]
    if not d.get("wiped"):
        bad("empty: JSON %r" % d)
    run(0, "empty: set up again", "drive", db, red, "--wiped", "Red", "--yes")
    run(0, "empty: backup", "backup", db, red, has="60 copied")
    whole("empty", b, db, red)

if tests("few"):
    b, db = story("few", "Red", "Blue")
    red = os.path.join(b, "Red")
    for i in range(2):
        with open(files(os.path.join(held(b, "Red"), "Home"))[i], "w") as f:
            f.write("something else, longer than it was")
    run(2, "few: need", "need", db, has="have another size than they were written with", lacks="ransomware")
    run(0, "few: backup", "backup", db, red, has="2 copied")
    whole("few", b, db, red)

if tests("others"):
    b, db = story("others", "Red", "Blue")
    hit(b, "Red", "same")
    before = tree_of(b, "Red")
    with open(os.path.join(b, "src", "Home", "new.txt"), "w") as f:
        f.write("new\n")
    run(None, "others: backup", "backup", db, "--plugged", "--scan", has=["looks hit by ransomware", "1 copied"])
    if tree_of(b, "Red") != before:
        bad("others: the backup wrote to the drive that was hit")
    if not glob.glob(os.path.join(held(b, "Blue"), "Home", "new.txt")):
        bad("others: the backup did not go on to the other drive")

if tests("db"):
    for how in ("gone", "over"):
        b, db = story("db" + how, "Red", "Blue")
        red = os.path.join(b, "Red")
        for f in glob.glob(os.path.join(held(b, "Red"), "catalog*")):
            if how == "gone":
                os.remove(f)
            else:
                with open(f, "wb") as o:
                    o.write(noise(5000))
        run(None, "db " + how, "need", db, has="newest copy of the database on \"Red\" " + ("is gone" if how == "gone" else "was written over"),
            lacks="ransomware")
        run(0, "db " + how + ": backup", "backup", db, red)
        run(0, "db " + how + ": recover", "recover", red, os.path.join(b, "r.brodalf"))
        run(0, "db " + how + ": the one recovered", "need", os.path.join(b, "r.brodalf"))

if tests("letter"):
    b, db = story("letter", "Red", each=3)
    z, away = os.path.join(b, "Red"), os.path.join(WORK, "away")

    def swap(out, into, tag):
        """The disk at the place goes to out, the one in into comes."""
        os.rename(z, out)
        if into:
            os.rename(into, z)
        else:
            os.makedirs(z)
        disk(z, tag)

    # Another disk is where Red was: a folder on it can be backed up.
    swap(away, None, "cam")
    os.makedirs(os.path.join(z, "DCIM"))
    for i in range(3):
        with open(os.path.join(z, "DCIM", "p%d.jpg" % i), "w") as f:
            f.write("pic %d\n" % i)
    run(0, "letter: a root where a drive was", "add", db, os.path.join(z, "DCIM"))
    run(0, "letter: scan", "scan", db)
    # The disk of that root is no place for its copies.
    run(None, "letter: the root's own disk", "drive", db, os.path.join(z, "DCIM"), "Cam", "--new", has="backup root")
    # Red again, where the root's folder was: the drive it was.
    swap(os.path.join(WORK, "cam-away"), away, "letterRed")
    run(None, "letter: the drive is back", "backup", db, z, has="on \"Red\"")
    # A new disk, where both were: a drive.
    swap(away, None, "new")
    os.makedirs(os.path.join(z, "DCIM"))
    run(0, "letter: a drive where a root was", "drive", db, os.path.join(z, "DCIM"), "New", "--new")

if tests("place"):
    for order in ("root", "place"):
        b, db = story("place" + order, "Red", each=3)
        home = os.path.join(b, "home")
        box = os.path.join(home, "Dropbox")
        os.makedirs(box)
        os.makedirs(os.path.join(home, "Docs"))
        with open(os.path.join(home, "Docs", "a.txt"), "w") as f:
            f.write("a\n")
        steps = [("add", db, home), ("place", db, box, "Dropbox folder")]
        for s in steps if order == "root" else steps[::-1]:
            run(0, "place, %s first: %s" % (order, s[0]), *s)
        run(0, "place: scan", "scan", db)
        run(0, "place: star", "star", db, os.path.join(home, "Docs"))
        run(0, "place: backup", "backup", db, box, has="1 copied")
        run(0, "place: scan again", "scan", db)
        o = run(0, "place: tree", "tree", db, "--json")
        if '"name":"BRODALF' in o.replace('": "', '":"'): # the folder's own path may hold the word
            bad("place, %s first: its copies are backed up as files\n%s" % (order, o))

if tests("key"):
    b, db = story("key", each=3)
    ENV["BRODALF_PASSPHRASE"] = ENV["BRODALF_NEW_PASSPHRASE"] = "one two three four"
    red = os.path.join(b, "Red")
    os.makedirs(red)
    disk(red, "keyRed")
    run(0, "key: drive", "drive", db, red, "Red", "--encrypt")
    run(0, "key: first key", "recovery-key", db, "--yes")
    run(0, "key: backup", "backup", db, red)
    run(None, "key: whole", "need", db, lacks="recovery key")
    os.rename(red, os.path.join(WORK, "red-away"))
    HW.pop(red)
    run(0, "key: a new one", "recovery-key", db, "--yes")
    says = "the newest recovery key does not open what is encrypted on it until its next backup"
    run(None, "key: need", "need", db, has=says)
    run(None, "key: status", "status", db, "Red", has=says)
    run(None, "key: drives", "drives", db, has=says)
    run(0, "key: sheet", "sheet", db, os.path.join(b, "sheet.html"))
    with open(os.path.join(b, "sheet.html"), encoding="utf-8") as f:
        if says not in f.read():
            bad("key: the sheet does not say it")
    os.rename(os.path.join(WORK, "red-away"), red)
    disk(red, "keyRed")
    run(0, "key: backup again", "backup", db, red)
    run(None, "key: said no more", "need", db, lacks="recovery key")
    del ENV["BRODALF_PASSPHRASE"], ENV["BRODALF_NEW_PASSPHRASE"]

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
