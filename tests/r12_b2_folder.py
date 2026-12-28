#!/usr/bin/env python3
"""A drive set up in a folder of its disk, in a drawer, and another disk that
looks like it, plugged in: once that one is a drive of its own, the first counts
again, as one set up at the top of its disk does. And that disk is asked about
before it is made a new drive.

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


def new_drive(w, folder):
    setup(w, folder)
    # Asked first, and nothing is done.
    out = w.cli("drive", w.db, w.p("mnt/D"), "Third")
    want(w.code != 0 and "Blue" in out and "--new" in out, "it is not asked whether that disk is Blue", w)
    maybe(w, True, "asked")
    w.cli("drive", w.db, w.p("mnt/D"), "Third", "--new", code=0)
    maybe(w, False, "that disk is another drive")
    w.unplug("twin")
    maybe(w, False, "that drive unplugged")
    w.plug("twin", "E")
    maybe(w, False, "and at another letter")
    w.plug("blue", "B")
    maybe(w, False, "both plugged in")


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
    maybe(w, False, "that disk is another drive")
    w.unplug("twin")
    maybe(w, False, "that drive unplugged")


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
