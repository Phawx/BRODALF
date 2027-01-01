#!/usr/bin/env python3
"""A drive set up in a folder of its disk, in a drawer, and another disk that
looks like it, plugged in: once that one is a drive of its own, the first is not
said to be wiped any more and counts again when it was plugged in once, as one set
up at the top of its disk does. And that disk is asked about before it is made a
new drive.

Run as  r12_b2_folder.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


def setup(w, folder):
    """Six photos on Blue, whose disk says no serial number; it is unplugged,
    and a disk of the same make and size is plugged in, empty."""
    w.disk("blue", "B", serial="")
    for i in range(1, 7):
        w.write("Photos/2019/p%d.jpg" % i, "photo %d\n" % i)
    w.cli("new", w.db, w.p("PC/Home"))
    w.cli("scan", w.db, code=0)
    w.cli("target", w.db, "1", code=0)
    at = w.p("mnt/B", folder)
    os.makedirs(at, exist_ok=True)
    w.cli("drive", w.db, at, "Blue", code=0)
    w.cli("backup", w.db, "--plugged", code=0)
    w.cli("need", w.db, code=0)
    w.unplug("blue")
    w.disk("twin", "D", model="MODEL blue", serial="")
    maybe(w, True, "a disk that looks like Blue")


def maybe(w, is_so, when):
    d = w.drives()["Blue"]
    want(d["maybe_wiped"] == is_so and (d["uncounted_why"] == "maybe_wiped") == is_so, "%s: Blue %s wiped" % (when, "is not said to be maybe" if is_so else "may be"), w)
    w.cli("need", w.db, code=2 if is_so else 0)


def once(w, when):
    """That disk was answered for. No number says that the answer is right, so Blue
    counts from when it was plugged in itself; nothing calls its copies gone."""
    d = w.drives()["Blue"]
    want(not d["maybe_wiped"] and d["uncounted_why"] == "plug_in_once", "%s: it is not said to plug Blue in once" % when, w)
    out = w.cli("need", w.db, code=2)
    want('plug "Blue" in once' in out and "wiped" not in out and "gone" not in out, "%s: that is not said calmly" % when, w)


def seen(w, twin):
    """Blue itself is plugged in: settled for good, whichever of them is away."""
    w.plug("blue", "B")
    maybe(w, False, "Blue plugged in")
    w.unplug("blue")
    maybe(w, False, "Blue away again")
    w.unplug(twin) if twin else None
    w.plug("twin", "D")
    maybe(w, False, "the other one alone")


def new_drive(w, folder):
    setup(w, folder)
    # Asked first, and nothing is done.
    out = w.cli("drive", w.db, w.p("mnt/D"), "Third")
    want(w.code != 0 and "Blue" in out and "--new" in out, "it is not asked whether that disk is Blue", w)
    maybe(w, True, "asked")
    w.cli("drive", w.db, w.p("mnt/D"), "Third", "--new", code=0)
    once(w, "that disk is another drive")
    w.unplug("twin")
    once(w, "that drive unplugged")
    w.plug("twin", "E")
    once(w, "and at another letter")
    seen(w, "twin")


def new_elsewhere(w, folder):
    """It is at another letter by the time it is made a drive."""
    setup(w, folder)
    w.unplug("twin")
    maybe(w, True, "that disk away")
    w.disk("stick", "D", serial="STICK-1-1", size=64)
    maybe(w, True, "a stick at the letter it had")
    w.unplug("stick")
    w.plug("twin", "E")
    maybe(w, True, "that disk at another letter")
    w.unplug("twin")
    w.plug("twin", "D")
    maybe(w, True, "and where it was")
    w.unplug("twin")
    w.plug("twin", "E")
    w.cli("drive", w.db, w.p("mnt/E"), "Third", "--new", code=0)
    once(w, "that disk is another drive")
    w.unplug("twin")
    once(w, "that drive unplugged")
    seen(w, None)


@case
def folder_new(w):
    new_drive(w, "Backups")


@case
def top_new(w):
    new_drive(w, "")


@case
def folder_elsewhere(w):
    new_elsewhere(w, "Backups")


@case
def top_elsewhere(w):
    new_elsewhere(w, "")


@case
def folder_emptied(w):
    """Its own disk, formatted: likely wiped stays likely wiped, wherever it is
    plugged in, until it is set up again."""
    setup(w, "Backups")
    w.unplug("twin")
    w.format("blue")
    for at in "DBE":
        w.plug("blue", at)
        maybe(w, True, "formatted, at %s" % at)
        w.unplug("blue")
        maybe(w, True, "and away")
    w.plug("blue", "E")
    # As it says: the folder went with the format, and is made again.
    want("brodalf-cli drive db/x.brodalf mnt/E/Backups --wiped Blue" in w.cli("need", w.db), "it is not said how to set it up again", w)
    w.cli("drive", w.db, w.p("mnt/E/Backups"), "--wiped", "Blue", "--yes", code=0)
    w.cli("backup", w.db, "Blue", code=0)
    maybe(w, False, "set up again")


@case
def files_on_it(w):
    """Its own disk, formatted, and then files of the PC are on it that are backed
    up from there: that does not say that its copies are anywhere."""
    for folder in ("Backups", ""):
        w.__init__(CLI, w.t)
        setup(w, folder)
        w.unplug("twin")
        w.plug("blue", "B")
        maybe(w, False, "plugged in")
        w.unplug("blue")
        w.format("blue")
        w.plug("blue", "D")
        maybe(w, True, "formatted")
        os.makedirs(w.p("mnt/D/Work"))
        with open(w.p("mnt/D/Work/a.txt"), "w") as f:
            f.write("new work\n")
        w.cli("add", w.db, w.p("mnt/D/Work"), code=0)
        w.cli("scan", w.db, code=0)
        maybe(w, True, "files backed up from it")


@case
def folder_recovered(w):
    """A folder in the drive's folder renamed, or that moved, and the PC lost: the
    database is recovered, and it is said to put it back where it was."""
    for at in ("Backups/BRODALF/%s.old", "Old/My copies"):
        w.disk("blue%d" % len(w.disks), "B", serial="")
        name = [n for n, d in w.disks.items() if d.at == "B"][0]
        w.write("Photos/p.jpg", "a photo\n")
        db = w.p("db", name + ".brodalf")
        w.cli("new", db, w.p("PC/Home"))
        os.makedirs(w.p("mnt/B/Backups"))
        w.cli("drive", db, w.p("mnt/B/Backups"), "Blue", code=0)
        w.cli("backup", db, "Blue", "--scan", code=0)
        own = [n for n in os.listdir(w.p("mnt/B/Backups/BRODALF")) if "-" in n][0]
        to = at.replace("%s", own)
        was = "Backups/BRODALF/" + own if "%s" in at else "Backups/BRODALF"
        w.unplug(name)
        w.move(name, was, to)
        w.plug(name, "E")
        new = w.p("db", name + "-new.brodalf")
        out = w.cli("recover", w.p("mnt/E"), new)
        want("mnt/E/%s\nnow. Put it back to\n  mnt/E/%s\n" % (to, was) in out, "it is not said where the folder goes", w)
        w.move(name, to, was)
        w.cli("status", new)
        want("was moved" not in w.out and "plugged in at mnt/E/Backups" in w.out, "put back, it is still said to be moved", w)
        w.unplug(name)


def main():
    names = sys.argv[3:] or list(CASES)
    bad = 0
    for name in names:
        w = World(CLI, os.path.join(WORK, name))
        try:
            CASES[name](w)
            print("%s: ok" % name)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (name, e))
    return bad != 0


sys.exit(main())
