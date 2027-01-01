#!/usr/bin/env python3
"""Alike disks used one after the other at one place, formatted and used again; and a new
PC with only the older of two such drives at hand.

Run as  r18_h1_reuse.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import Disk, World, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
DOCK = {"serial": "0123456789AB", "model": "USB Stick"}
CASES = {}


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


class Stick(Disk):
    """table: "" says none (an MBR signature of 0), or one given; None: its own."""
    table = None

    def ident(self):
        f = super().ident().split("|")
        if self.table is not None:
            f[5] = self.table
        return "|".join(f)


class Desk(World):
    def stick(self, name, table=None, **kw):
        self.disk(name, **kw)
        d = self.disks[name]
        s = self.disks[name] = Stick(name, d.serial, d.model, d.size, d.parts)
        s.table = table

    def swap(self, name, letter="D"):
        for d in list(self.disks.values()):
            if d.at:
                self.unplug(d.name)
        if name:
            self.plug(name, letter)

    def setup(self, name, label, *how):
        self.swap(name)
        self.cli("drive", self.db, self.p("mnt", "D"), *(how or (label,)), code=0)
        self.cli("backup", self.db, label, "--scan", code=0)

    def wiped(self, name, label):
        """Formatted, and set up again as the drive that it was."""
        self.format(name)
        self.setup(name, label, "--wiped", label, "--yes")

    def round(self, *names):
        for n in names:
            self.swap(n)
            self.cli("status", self.db)
            self.cli("backup", self.db, n.capitalize(), "--scan", code=0)

    def start(self):
        for i in range(4):
            self.write("Docs/f%d.txt" % i, "text %d\n" % i)
        self.cli("new", self.db, self.p("PC/Home"), code=0)

    def two_places(self, what):
        """Every file is on two disks, and is said to be; no word of one disk."""
        self.swap(None)
        said = " ".join((self.cli("status", self.db) + self.cli("drives", self.db) + self.cli("need", self.db)).split())
        want("same disk" not in said, what + ": said to be one disk", self)
        want(self.check(what)["files_at_risk"] == 0, what + ": files at risk", self)


@case
def formatted_in_turn(w):
    """Two with one serial number, which say no table ID, or one each; the first, the
    second, or both formatted, once or twice."""
    top = w.t
    for table in ("", None):
        for order in ("b", "a", "ba", "ab", "baa", "aa", "bb", "abab"):
            shutil.rmtree(top)
            w = Desk(CLI, top)
            w.start()
            for n in ("red", "blue"):
                w.stick(n, table, **DOCK)
            w.setup("red", "Red")
            w.setup("blue", "Blue", "Blue", "--new")
            w.round("red", "blue")
            for o in order:
                w.wiped(*{"a": ("red", "Red"), "b": ("blue", "Blue")}[o])
                w.round("red", "blue")
            w.two_places("table %r, %s" % (table, order))


@case
def three_in_a_dock(w):
    """Proper tables of their own, partitioned anew with the format."""
    w.start()
    for n in ("red", "blue", "green"):
        w.stick(n, **DOCK)
        w.setup(n, n.capitalize(), n.capitalize(), "--new")
    w.round("red", "blue", "green")
    w.wiped("red", "Red")
    w.wiped("blue", "Blue")
    w.round("red", "blue", "green")
    w.two_places("three")


@case
def onto_anothers_disk(w):
    """Set up again on a partition of the other drive's disk: that disk's own numbers say
    so, and the two are one place."""
    w.start()
    w.stick("red", "TRED", parts=2, **DOCK)
    w.stick("blue", "TBLUE", **DOCK)
    w.setup("red", "Red")
    w.setup("blue", "Blue", "Blue", "--new")
    w.round("red", "blue")
    w.two_places("before")
    w.format("blue")
    w.disks["blue"].table, w.disks["blue"].parts = "TRED", 2
    w.setup("blue", "Blue", "--wiped", "Blue", "--yes")
    w.swap(None)
    want("same disk" in w.cli("status", w.db), "two partitions of one disk count as two places", w)
    want(w.js("need", w.db)["files_at_risk"] == 4, "two partitions of one disk count as two copies", w)


@case
def older_of_two(w):
    """Two drives that take turns at one place; the PC is gone, and the older one is at hand."""
    w.start()
    for n in ("red", "blue"):
        w.stick(n)
    w.setup("red", "Red")
    w.setup("blue", "Blue", "Blue", "--new")
    w.round("red")
    w.write("Docs/novel.txt", "the last chapter\n")
    w.write("Docs/f1.txt", "edited\n")
    w.round("blue")
    w.swap(None)
    os.rename(w.p("PC"), w.p("gone"))
    os.remove(w.db)
    os.makedirs(w.p("PC/Home"))
    w.swap("red")
    out = " ".join(w.cli("recover", w.p("mnt", "D"), w.db).split())
    want('Not looked at, as it is not plugged in: "Blue"' in out and "take-in" in out, "recover: no word of Blue", w)
    want('"Red"' not in re.search("Not looked at.*", out).group(0).split("If it")[0], "recover: Red was looked at", w)
    got = w.restored()
    said = " ".join(w.out.split())
    want("Docs/novel.txt" not in got, "the older drive has the novel", w)
    want("recovered from a drive, and another one was not plugged in since" in said and '"Blue"' in said and "take-in" in said,
         "restore: ends as if all was well", w)
    want(w.js("restore", w.db, w.p("o"))["drives_not_seen_since_recovered"] == '"Blue"', "restore --json: no word of Blue", w)
    # As it says.
    w.swap("blue")
    w.cli("take-in", w.db, w.p("mnt", "D"))
    got = w.restored()
    want(got.get("Docs/novel.txt") == b"the last chapter\n" and got.get("Docs/f1.txt") == b"edited\n", "not all is back", w)
    want("not plugged in since" not in " ".join(w.out.split()), "still said, with Blue looked at", w)


@case
def emptied_before_the_loss(w):
    """A drive was emptied and set up under another name; then a new PC, with an older
    drive first. What take-in brings says so of the old name too: one disk never counts
    under both."""
    top = w.t
    for serial, table, anew in (("own", None, True), ("dock", None, True), ("dock", "", False), ("none", None, True), ("none", "", False)):
        shutil.rmtree(top)
        w = Desk(CLI, top)
        w.start()
        w.cli("target", w.db, "4", code=0)
        for n in ("blue", "green", "red"):
            w.stick(n, table, **({"own": {"serial": "WD-" + n, "model": "Stick"}, "dock": DOCK, "none": {"model": "Stick"}}[serial]))
            w.setup(n, n.capitalize(), n.capitalize(), "--new")
        w.round("blue", "green", "red")
        w.format("green")
        w.setup("green", "Gold", "Gold", "--new")
        w.round("red")
        w.swap(None)
        os.remove(w.db)
        w.swap("blue")
        w.cli("recover", w.p("mnt", "D"), w.db)
        for n, label in (("red", "Red"), ("green", "Gold"), ("blue", "Blue"), ("red", "Red"), ("green", "Gold")):
            w.swap(n)
            w.cli("take-in", w.db, w.p("mnt", "D"))
            w.cli("backup", w.db, label, "--scan")
        w.swap(None)
        what = "serial %s, table %r" % (serial, table)
        w.check(what)
        w.cli("target", w.db, "2", code=0)
        for n in ("Red", "Blue"):
            w.cli("drive-lost", w.db, n, "lost", "--yes", code=0)
        want(w.js("need", w.db)["files_at_risk"] == 4, what + ": one disk counts as two places", w)
        want("looks wiped" in w.cli("drives", w.db) or w.drives()["Green"]["uncounted_why"] in ("plug_in_once", "maybe_wiped", "wiped"),
             what + ": Green stands as if it were there", w)


@case
def both_at_hand(w):
    """Nothing is said with both there, nor of a drive marked lost."""
    w.start()
    for n in ("red", "blue", "old"):
        w.stick(n)
        w.setup(n, n.capitalize(), n.capitalize(), "--new")
    w.cli("drive-lost", w.db, "Old", "lost", "--yes", code=0)
    w.round("red", "blue")
    os.remove(w.db)
    w.plug("red", "E")
    out = w.cli("recover", w.p("mnt", "E"), w.db)
    want("Not looked at" not in out, "recover: said of a drive that is there, or lost", w)
    w.restored()
    want("not plugged in since" not in " ".join(w.out.split()), "restore: said of a drive that is there, or lost", w)


def main():
    names = sys.argv[3:] or list(CASES)
    bad = 0
    for name in names:
        w = Desk(CLI, os.path.join(WORK, name))
        try:
            CASES[name](w)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (name, str(e)[:int(os.environ.get("SHOW", "1500"))]), flush=True)
    print("%d cases, %d wrong" % (len(names), bad))
    return bad != 0


sys.exit(main())
