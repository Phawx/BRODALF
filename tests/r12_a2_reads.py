#!/usr/bin/env python3
"""A command that only reads, or that refuses, changes nothing: the database's
file, a log beside it and the drives are the same afterwards, byte for byte,
however the drives stand. What a look learns of the drives is noted once
(src/looked.c, docs/DESIGN.md): the first command that finds a drive moved or
wiped may write that, and nothing else; the next one, the same command or
another, writes nothing. After a job cut short the first command that opens
the database to change it takes in the log beside it and closes that job,
whatever else becomes of the command; the next one, too, changes nothing.
(drive-lost asks its question with what the drives hold now, so a no to it
leaves when they were last seen.)

Each command runs twice, from the database as it was before any of them, with
Blue plugged in, away, moved, wiped, likely wiped, or its copies damaged; and
with a job cut short and its log beside the database.

Run as  r12_a2_reads.py <brodalf-cli-hw> <cli_fixture> <kill_at_rename.so> <empty work folder> [name of a state]..."""
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World, files  # noqa: E402

CLI, FIXTURE, KILL, WORK = (os.path.abspath(a) for a in sys.argv[1:5])
BAD, NOT_DONE = [], {}

# What a look may write: how a drive stands and where it was seen, what became
# of its copies, and the notes about volumes that are or are not a drive's.
MAY = {"media", "copies", "settings", "media_hardware", "disks", "space_log", "nodes", "kinds", "meta"}


def held(top):
    """Every file and folder under top, with its contents and its time."""
    out = {}
    for d, dirs, names in os.walk(top):
        out[os.path.relpath(d, top) + "/"] = None
        for n in names:
            p = os.path.join(d, n)
            with open(p, "rb") as f:
                out[os.path.relpath(p, top)] = (f.read(), os.stat(p).st_mtime_ns)
    return out


def bytes_of(h):
    return {k: v and v[0] for k, v in h.items()}


def differs(a, b):
    return sorted(k for k in set(a) | set(b) if a.get(k, 0) != b.get(k, 0))


def rows(db):
    def sql(s):
        r = subprocess.run([FIXTURE, "sql", db, s], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        return r.stdout.decode("utf-8", "replace").splitlines()
    return {t: sorted(sql('SELECT * FROM "%s"' % t)) for t in sql("SELECT name FROM sqlite_schema WHERE type='table' AND sql NOT LIKE '%VIRTUAL%'")}


def made(name, serial=True):
    w = World(CLI, os.path.join(WORK, name))
    w.disk("red", "A", serial="RED-4711-0815")
    w.disk("blue", "B", serial="BLUE-1234-9876" if serial else "")
    for i in range(1, 7):
        w.write("Photos/2019/p%d.jpg" % i, "photo %d\n" % i)
    w.write("Letters/to-ann.txt", "Dear Ann\n")
    w.cli("new", w.db, w.p("PC/Home"), code=0)
    w.cli("scan", w.db, code=0)
    w.cli("drive", w.db, w.p("mnt/A"), "Red", code=0)
    w.cli("drive", w.db, w.p("mnt/B"), "Blue", code=0)
    w.cli("backup", w.db, "--plugged", code=0)
    w.write("Letters/to-ann.txt", "Dear Ann, again\n")
    w.write("Letters/to-bob.txt", "Dear Bob\n")
    os.remove(w.p("PC/Home/Photos/2019/p6.jpg"))
    w.cli("scan", w.db, code=0)
    w.cli("star", w.db, "Home", "Letters", code=0)
    w.cli("need", w.db)
    return w


def present(w):
    pass


def away(w):
    w.unplug("blue")


def both_away(w):
    w.unplug("red")
    w.unplug("blue")


def moved(w):
    w.move("blue", "BRODALF", "Old/BRODALF")


def moved_elsewhere(w):
    w.unplug("blue")
    w.move("blue", "BRODALF", "Backups of the PC")
    w.plug("blue", "D")


def wiped(w):
    w.empty("blue")


def wiped_elsewhere(w):
    w.unplug("blue")
    w.format("blue")
    w.plug("blue", "D")


def likely_wiped(w):
    """Another disk of the same make, that says no serial number."""
    w.unplug("blue")
    w.disk("twin", None, model="MODEL blue")
    w.plug("twin", "D")


def taken(w):
    """Another disk at Blue's place."""
    w.unplug("blue")
    w.disk("other", "B", serial="OTHER-1", size=4000)


def damaged(w):
    top = w.top("blue")
    for k in files(top):
        if k.endswith(".jpg"):
            with open(os.path.join(top, k), "r+b") as f:
                f.write(b"XXXXXX")


def cut(w):
    """A backup to Red killed as the first of two files got its name: its job
    and the log are left beside the database."""
    r = subprocess.run([CLI, "backup", w.db, "Red"], cwd=w.t, env=dict(w.env(), LD_PRELOAD=KILL, KILL_AT_RENAME=".txt"), stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    if r.returncode != -9 or not os.path.exists(w.db + "-wal"):
        BAD.append("the backup was not killed with its log there (%d): %s" % (r.returncode, r.stdout.decode("utf-8", "replace")))
    w.unplug("red")


def cut_away(w):
    cut(w)
    w.unplug("blue")


def cut_moved(w):
    cut(w)
    moved(w)


def cut_wiped(w):
    cut(w)
    wiped(w)


STATES = [present, away, both_away, moved, moved_elsewhere, wiped, wiped_elsewhere, likely_wiped, taken, damaged, cut_away, cut_moved, cut_wiped]

READS = ["at-risk", "changed", "changed Blue", "deleted", "drives", "encrypted-folders", "export @csv --replace", "largest", "need", "old-versions",
         "pending", "pending Blue", "pending --all", "places", "preview Red", "preview Blue", "restore-plan", "restore-plan --drive @blue", "roots",
         "search ann", "sets", "stars", "status", "status Blue", "tree", "tree --drive @blue", "versions Home Letters/to-ann.txt", "option",
         "compress Blue", "drive-test Blue", "target", "leftovers Blue", "leftovers Red", "skip"]
# Refused, whatever stands where: none of these is to change a thing.
REFUSED = ["root-stop Nowhere", "root-resume Nowhere", "root-move Nowhere @new", "wait Home perhaps", "deleted-ack Nowhere x", "deleted-forget Home nothing-there --yes",
           "drive @nowhere Green", "drive-location Green here", "drive-rename Green Grey", "drive-rename Red Blue", "drive-lost Green lost --yes",
           "drive-found Green", "drive-test Green write --yes", "backup Green", "backup @nowhere", "check Green", "verify Green", "take-in Green", "star Nowhere",
           "star Home not/there", "unstar Nowhere", "place @nowhere x --limit none-such", "place-limit nowhere 2GB", "encrypt-folder Nowhere", "plain-folder Nowhere",
           "restore @new --root Nowhere", "restore @new --path not/there", "restore-version Home Letters/to-ann.txt 99 @new", "recovery-key", "recovery-key --sheet @csv",
           "sheet @csv", "option nonesuch 3", "option scan_bitrot nonsense", "target 99", "scan --gone Nowhere", "catch-up --root Nowhere",
           "encrypt-database perhaps", "leftovers Green --remove --yes", "drive-lost Red mislaid", "deleted-forget --all", "skip --root Nowhere --add *.x", "compress Green on"]

# Refused where Blue cannot be used.
NO_BLUE = ["backup Blue", "check Blue", "verify Blue", "verify Blue --unread", "take-in Blue", "drive-test Blue write --yes", "drive-test Blue read",
           "leftovers Blue --remove --yes", "compress Blue on", "restore @new --drive @blue"]


def argv(w, line):
    at = {"@csv": w.p("PC", "out.csv"), "@new": w.p("PC", "new"), "@nowhere": w.p("PC", "nowhere"), "@blue": w.p("mnt", "B"), "@red": w.p("mnt", "A")}
    words = [at.get(x, x) for x in line.split()]
    return [words[0], w.db] + words[1:]


def go(w, line):
    r = subprocess.run([CLI] + argv(w, line), cwd=w.t, env=w.env(), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    return r.returncode, r.stdout.decode("utf-8", "replace").replace(w.t + "/", "")


def back_to(w, kept):
    shutil.rmtree(w.p("db"))
    shutil.copytree(kept, w.p("db"))


def run(w, name, finds):
    """finds: a look has something to note in this state."""
    kept, wrote = w.p("db-kept"), 0
    shutil.copytree(w.p("db"), kept)
    was, was_rows = bytes_of(held(kept)), rows(os.path.join(kept, "x.brodalf"))
    drives = {d: held(w.p(d)) for d in ("mnt", "away")}
    open(w.p("PC", "out.csv"), "w").close()
    for refused, line in [(0, x) for x in READS] + [(1, x) for x in REFUSED + (NO_BLUE if name not in ("present", "damaged") else [])]:
        what = "%s: %s" % (name, line)
        back_to(w, kept)
        code, said = go(w, line)
        if refused and code == 0:
            BAD.append("%s was not refused:\n%s" % (what, said))
        if not refused and code not in (0, 2):
            NOT_DONE.setdefault(line, []).append(name)
        first = bytes_of(held(w.p("db")))
        if first != was:
            wrote += 1
            now = rows(w.db)
            other = [t for t in now if now[t] != was_rows.get(t)]
            if refused and name.startswith("cut"):
                if set(other) - MAY - {"jobs"}:
                    BAD.append("%s wrote %s\n%s" % (what, " ".join(other), said))
            elif not finds:
                BAD.append("%s changed %s (%s):\n%s" % (what, ", ".join(differs(was, first)), " ".join(other), said))
            elif set(other) - MAY:
                BAD.append("%s wrote more than what it found of the drives: %s\n%s" % (what, " ".join(other), said))
        code2, said2 = go(w, line)
        second = bytes_of(held(w.p("db")))
        if second != first:
            BAD.append("%s, run again, changed %s\nfirst (exit %d):\n%s\nthen (exit %d):\n%s" % (what, ", ".join(differs(first, second)), code, said, code2, said2))
        for d in drives:
            now = held(w.p(d))
            if now != drives[d]:
                BAD.append("%s changed %s on the drives" % (what, ", ".join(differs(drives[d], now))))
                drives[d] = now
    # One after the other: once noted, nothing more is written.
    back_to(w, kept)
    go(w, "status")
    if name.startswith("cut"):
        go(w, REFUSED[0])
    settled = bytes_of(held(w.p("db")))
    for line in READS + REFUSED:
        go(w, line)
        now = bytes_of(held(w.p("db")))
        if now != settled:
            BAD.append("%s: %s changed %s after status had looked at the drives" % (name, line, ", ".join(differs(settled, now))))
            settled = now
    print("%s: %d of %d commands noted what they found" % (name, wrote, len(READS) + len(REFUSED)))


def main():
    os.makedirs(WORK, exist_ok=True)
    only = sys.argv[5:]
    for s in STATES:
        if only and s.__name__ not in only:
            continue
        w = made(s.__name__, serial=s is not likely_wiped)
        s(w)
        run(w, s.__name__, s not in (present, away, both_away, taken, cut_away))
    for line, names in NOT_DONE.items():
        print("%s is refused with Blue %s" % (line, ", ".join(names)))
        if names and "present" in names:
            BAD.append(line + " is refused though all is well: this test asks for something that is not there")
    for b in BAD:
        print("FAIL:", b)
    print("%d wrong" % len(BAD))
    return 1 if BAD else 0


sys.exit(main())
