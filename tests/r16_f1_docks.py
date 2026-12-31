#!/usr/bin/env python3
"""Disks that look alike, used one after the other: bare disks in one dock or USB
case, which gives each of them its own serial number, and disks that say none. A
disk with that number, and another volume and partition table, is the drive wiped or
another disk; once the person has said which, nothing is lost by a wrong answer
either: the drive that turns up after all is known, and its copies count again.

Run as  r16_f1_docks.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}
DOCK = {"serial": "0123456789ABCDEF", "model": "ASMT 2115"}
BARE = {"serial": "", "model": "Portable SSD"}


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


class Desk(World):
    """One dock: a disk in it is at D. kind: how the drives are set up."""
    def __init__(self, cli, top):
        super().__init__(cli, top)
        self.flags = []

    def env(self):
        e = super().env()
        if self.flags:
            e["BRODALF_PASSPHRASE"] = e["BRODALF_NEW_PASSPHRASE"] = "a long pass phrase"
        return e

    def bare(self, name, like, size=1000):
        self.disk(name, size=size, **like)

    def swap(self, name, letter="D"):
        for d in list(self.disks.values()):
            if d.at == letter:
                self.unplug(d.name)
        if name:
            self.plug(name, letter)

    def start(self, like=DOCK, folder="", flags=()):
        self.flags, self.folder = list(flags), folder
        for i in range(1, 9):
            self.write("Photos/p%d.jpg" % i, "photo %d\n" % i)
        self.cli("new", self.db, self.p("PC/Home"), code=0)
        if self.flags:
            self.cli("passphrase", self.db, code=0)
        self.bare("red", like)
        self.swap("red")
        self.set_up("Red")
        self.cli("backup", self.db, "--plugged", "--scan", code=0)
        # Only Red has these from now on: a deleted file, and one that was changed.
        os.remove(self.p("PC/Home/Photos/p1.jpg"))
        self.write("Photos/p2.jpg", "photo 2, edited\n")
        self.swap(None)

    def at(self):
        return self.p("mnt/D", self.folder) if self.folder else self.p("mnt/D")

    def set_up(self, name, *how):
        os.makedirs(self.at(), exist_ok=True)
        self.cli("drive", self.db, self.at(), name, *how, *self.flags, code=0)

    def wiped(self, name):
        self.cli("drive", self.db, self.at(), "--wiped", name, "--yes", code=0)

    def texts(self, *cmds):
        return " ".join(" ".join(" ".join(self.cli(c, self.db).split()) for c in cmds).split())

    def drives(self):
        d = super().drives()
        for x in d.values():
            x["counts"] = not x["uncounted_why"] and not x["lost"]
        return d

    def check(self, what):
        if not self.flags:
            super().check(what)

    def back(self):
        """The deleted file, from what is plugged in now."""
        return self.restored("--deleted").get("Photos/p1.jpg") == b"photo 1\n"


def two_drives(w, a, b):
    """Two drives that count, on two disks."""
    d = w.drives()
    want(a in d and b in d and d[a]["counts"] and d[b]["counts"], "%s and %s do not both count: %s" % (a, b, {k: v["uncounted_why"] for k, v in d.items()}), w)
    want(not d[a]["same_disk_as"] and not d[b]["same_disk_as"], "%s and %s are said to be on one disk" % (a, b), w)
    want(not d[a]["wiped"] and not d[b]["wiped"], "one is called wiped", w)


def open_question(w, name="Red"):
    """That disk is in the dock, and nothing was said yet."""
    text = w.texts("need", "status", "drives")
    d = w.drives()[name]
    want(d["uncounted_why"] == "maybe_wiped", "%s: %s" % (name, d["uncounted_why"]), w)
    want("or another disk" in text and "--new" in text and "--wiped " + name in text, "both ways are not said", w)
    want(text.index("--new") < text.index("--wiped " + name), "the way that loses nothing is not first", w)
    for bad in ("looks wiped", "was wiped", "copies are gone", "nothing comes back", "drive-lost"):
        want(bad not in text, "it says: " + bad, w)
    w.cli("need", w.db, code=2)


def as_new(w, name="Blue"):
    """Told that it is another disk, Red counts once it was plugged in: that alone shows
    that the disk was not Red. It is said so, and nothing more."""
    w.set_up(name, "--new")
    want('"Red" is another disk' in " ".join(w.out.split()), "it is not said that Red counts again", w)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    text = w.texts("need", "status", "drives", "deleted")
    for bad in ("wiped", "is gone", "are gone", "nothing comes back", "mark it lost"):
        want(bad not in text, "it says of a drive in the drawer: " + bad, w)
    want(w.drives()["Red"]["uncounted_why"] == "plug_in_once", "Red was not there since, and counts", w)
    want('plug "Red" in once' in text and 'plug "Red" in first' in text and "set up another drive" not in text, "it is not said to plug Red in", w)
    w.check("told apart")


def right_answer(w, like, folder="", flags=()):
    w.start(like, folder, flags)
    w.bare("blue", like)
    w.swap("blue")
    open_question(w)
    as_new(w)
    want(not w.back() and "1 on drives that are not connected" in w.out, "what is on Red in the drawer is not said to be there", w)
    w.swap("red")
    # The 6 files that did not change are on both.
    want(w.js("need", w.db)["files_at_risk"] == 1, "the files on both do not have two copies", w)
    two_drives(w, "Red", "Blue")
    w.check("two disks in turn")
    want(w.back(), "Red in the dock again: the deleted file does not come back", w)
    w.cli("backup", w.db, "--plugged", code=0)
    want(w.js("need", w.db)["files_at_risk"] == 0, "both have everything", w)
    # A third one: it may be either of them.
    w.bare("green", like)
    w.swap("green")
    text = w.texts("need")
    want("--new" in text and "wiped, or another disk" in text, "the third is not asked about", w)
    w.set_up("Green", "--new")
    w.cli("backup", w.db, "--plugged", code=0)
    seen = {"green"}
    for turn in ("blue", "red", "green", "red", "blue"):
        seen.add(turn)
        w.swap(turn)
        w.cli("backup", w.db, "--plugged", "--scan", code=0)
        w.check("in turn: " + turn)
        for a, b in (("Red", "Blue"), ("Blue", "Green"), ("Red", "Green")):
            if a.lower() in seen and b.lower() in seen:
                two_drives(w, a, b)
        want(len(seen) < 3 or w.js("need", w.db)["files_at_risk"] == 0, "in turn: not all is backed up twice", w)


@case
def dock_right(w):
    right_answer(w, DOCK)


@case
def dock_right_folder(w):
    right_answer(w, DOCK, "Backups")


@case
def dock_right_sealed(w):
    right_answer(w, DOCK, flags=("--encrypt",))


@case
def bare_right(w):
    right_answer(w, BARE)


@case
def other_sizes(w):
    """Disks of other sizes in the dock are other disks: nothing is asked."""
    w.start()
    w.bare("blue", DOCK, size=2000)
    w.swap("blue")
    text = w.texts("need", "status", "drives")
    want("wiped" not in text, "another size is taken for Red", w)
    w.set_up("Blue")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    two_drives(w, "Red", "Blue")
    w.swap("red")
    want(w.back(), "Red in the dock again", w)


def wrong_answer(w, like, folder="", flags=(), by_restore=False, hidden=False):
    w.start(like, folder, flags)
    w.bare("blue", like)
    w.swap("blue")
    open_question(w)
    w.wiped("Red")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.write("Photos/only-blue.jpg", "only on blue\n")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.check("a wrong yes")
    # The real one again: said at once, with the way to have its copies count.
    w.swap("red")
    if by_restore:
        want(w.back() and ("again, as it was before" if hidden else "count again now") in w.out, "a restore does not use the real Red", w)
    else:
        for cmd in ("need", "status", "drives", "backup"):
            text = " ".join(w.cli(cmd, w.db, *(["--plugged"] if cmd == "backup" else [])).split())
            want("from before it was set up again" in text and "--new" in text, "%s does not say that the real Red is there" % cmd, w)
        cmd = re.search(r"brodalf-cli drive db/x\.brodalf (\S+) \"(Red, older copies)\" --new", w.cli("need", w.db))
        want(cmd, "no command to have them count", w)
        w.cli("drive", w.db, w.p(cmd.group(1)), cmd.group(2), "--new", code=0)
    want("from before it was set up again" not in w.cli("need", w.db), "it is said still", w)
    want(w.back(), "the deleted file does not come back from the real Red", w)
    if not hidden:
        two_drives(w, "Red", "Red, older copies")
        w.check("the real Red counts again")
    # Each in turn: what it has comes back, and what the other has is said to be there.
    for turn in ("blue", "red", "blue", "red", "blue"):
        w.swap(turn)
        got = w.restored()
        want("0 never backed up" in w.out, "with %s plugged in, a file of the other is said to be never backed up" % turn, w)
        pc = w.pc()
        there = w.truth[turn]
        for k, v in pc.items():
            if not flags and v in there:
                want(got.get(k) == v, "with %s plugged in %s does not come back" % (turn, k), w)
        if not hidden:
            two_drives(w, "Red", "Red, older copies")
            w.check("in turn: " + turn)
    if hidden:
        return
    w.swap("red")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    want(w.js("need", w.db)["files_at_risk"] == 0, "both backed up to: all has two copies", w)


@case
def dock_wrong(w):
    wrong_answer(w, DOCK)


@case
def dock_wrong_folder(w):
    wrong_answer(w, DOCK, "Backups")


@case
def dock_wrong_sealed(w):
    wrong_answer(w, DOCK, flags=("--encrypt",))


@case
def dock_wrong_hidden(w):
    wrong_answer(w, DOCK, flags=("--encrypt", "--hide-names"), by_restore=True, hidden=True)


@case
def bare_wrong_hidden(w):
    wrong_answer(w, BARE, flags=("--encrypt", "--hide-names"), by_restore=True, hidden=True)


@case
def wrong_twice_hidden(w):
    """Red, on two disks since the first wrong yes, and a third disk taken for it as well:
    the first one, in the dock again, is known, and the way to have it count is said."""
    w.start(DOCK, "", ("--encrypt", "--hide-names"))
    for name in ("blue", "green"):
        w.bare(name, DOCK)
        w.swap(name)
        w.wiped("Red")
        w.cli("backup", w.db, "--plugged", "--scan", code=0)
        w.swap("red")
        text = " ".join(w.cli("need", w.db).split())
        want("from before it was set up again" in text and "--new" in text, "after %s: the real Red is not known" % name, w)
        w.cli("drive", w.db, w.at(), "Red, older copies", "--new", code=0)
        w.cli("check", w.db, w.at())
        want("from before it was set up again" not in w.cli("need", w.db), "it is said still", w)
        want(w.back(), "the deleted file does not come back from the real Red", w)
        want(w.drives()["Red"]["counts"], "Red, checked, does not count", w)
        for turn in (name, "red", name):
            w.swap(turn)
            w.cli("need", w.db)


@case
def bare_wrong(w):
    wrong_answer(w, BARE)


@case
def dock_wrong_restore(w):
    wrong_answer(w, DOCK, by_restore=True)


@case
def bare_wrong_restore(w):
    wrong_answer(w, BARE, "Backups", by_restore=True)


@case
def wrong_other_place(w):
    """Red was set up in a folder, and the disk taken for it at its top; the real one
    comes back at another letter."""
    w.start(BARE, "Backups")
    w.bare("blue", BARE)
    w.swap("blue")
    w.folder = ""
    w.wiped("Red")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.swap(None)
    w.plug("red", "F")
    text = " ".join(w.cli("need", w.db).split())
    want('drive db/x.brodalf mnt/F/Backups "Red, older copies" --new' in text, "the real Red is not known at another letter", w)
    want(w.back(), "and nothing comes back from it", w)


@case
def wiped_for_real(w):
    """Red itself, partitioned anew in the dock: found out by the question at the latest,
    and its copies do not count meanwhile."""
    for says in ("wiped", "new", "nothing"):
        w.__init__(CLI, w.t)
        w.start()
        w.format("red")
        w.truth["red"] = set()
        w.swap("red")
        open_question(w)
        w.check("partitioned anew")
        w.swap(None)
        want(w.drives()["Red"]["uncounted_why"] == "maybe_wiped", "away again, it counts", w)
        w.check("and away")
        w.swap("red")
        if says == "wiped":
            w.wiped("Red")
            w.cli("backup", w.db, "--plugged", "--scan", code=0)
            want(w.drives()["Red"]["counts"], "set up again, it does not count", w)
            w.check("set up again")
            want("from before" not in w.cli("need", w.db), "an older folder is made up", w)
        elif says == "new":
            as_new(w) # it counts for nothing, for good: no copy is counted twice


@case
def wiped_and_others(w):
    """Red, emptied, was in the dock and nobody answered; two other disks after it are told
    apart from it. That says nothing of the first: Red counts again only once it is there."""
    for like in (DOCK, BARE):
        w.__init__(CLI, w.t)
        w.start(like)
        w.bare("blue", like)
        w.swap("blue")
        w.set_up("Blue", "--new")
        w.cli("backup", w.db, "--plugged", "--scan", code=0)
        w.swap(None)
        if like == DOCK:
            w.format("red")
        else:
            w.empty("red")
        w.truth["red"] = set()
        w.plug("red", "D" if like == DOCK else "F")
        want(w.drives()["Red"]["uncounted_why"] == "maybe_wiped", "emptied, it is not asked about", w)
        w.unplug("red")
        for name in ("green", "white"):
            w.bare(name, like)
            w.swap(name)
            w.texts("need", "drives")
            w.set_up(name.capitalize(), "--new")
            w.cli("backup", w.db, "--plugged", "--scan", code=0)
            text = w.texts("need", "status", "drives")
            want(w.drives()["Red"]["uncounted_why"], "%s was set up, and Red counts again" % name, w)
            want("mnt/D --wiped Red" not in text, "it says to set the other disk up as Red", w)
            w.check("another disk after the one that is Red, wiped")
        w.swap("blue")
        want(w.drives()["Blue"]["counts"], "Blue does not count", w)
        w.check("Blue again")


@case
def formatted_in_place(w):
    """Red formatted as Windows does it: the partition table stays, so it is surely Red."""
    w.start()
    d = w.disks["red"]
    was = d.ident().split("|")
    w.format("red")
    now = d.ident().split("|")
    d.ident = lambda: "|".join(now[:5] + [was[5]] + now[6:])
    w.swap("red")
    text = w.texts("need", "status")
    want(w.drives()["Red"]["uncounted_why"] == "wiped" and "looks wiped" in text, "Red, formatted, is not found wiped", w)
    out = w.cli("drive", w.db, w.at(), "Blue")
    want(w.code != 0 and "it is this disk, by the numbers" in out, "the question does not say that it is Red", w)


@case
def case_swapped(w):
    """Red goes from the dock into a case with a number of its own, and back; another disk
    is in the dock meanwhile, also at the same time."""
    w.start()
    w.bare("blue", DOCK)
    w.swap("blue")
    w.set_up("Blue", "--new")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.swap("red")
    w.cli("need", w.db)
    w.swap("blue")
    w.disks["red"].serial, w.disks["red"].model = "CASE-77-1234", "JMicron"
    w.plug("red", "F")
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    two_drives(w, "Red", "Blue")
    want(w.back(), "Red in its case", w)
    w.unplug("red")
    two_drives(w, "Red", "Blue")
    w.disks["red"].serial, w.disks["red"].model = DOCK["serial"], DOCK["model"]
    w.swap("red")
    # A number it had before: a copy of the whole disk would look so, and a check tells.
    w.cli("check", w.db, "Red", code=0)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    two_drives(w, "Red", "Blue")
    w.check("in the dock again")
    # Blue in that case: and an empty disk in the dock.
    w.disks["blue"].serial, w.disks["blue"].model = "CASE-77-1234", "JMicron"
    w.plug("blue", "F")
    w.cli("need", w.db)
    two_drives(w, "Red", "Blue")
    w.check("each in the other's case")


@case
def two_partitions(w):
    """Two partitions of one disk in the dock are one disk still, whoever says new."""
    w.start()
    w.disk("red2", size=1000, parts=2, **DOCK)
    w.disks["red"].parts = 2
    w.disks["red2"].ident = lambda: "|".join([DOCK["model"], DOCK["serial"], str(1000 * 10**9), "VSECOND", "devred", "Tred0", "2"])
    w.plug("red", "D")
    w.plug("red2", "E")
    w.cli("drive", w.db, w.p("mnt/E"), "Second", "--new", code=0)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.unplug("red")
    w.cli("need", w.db)
    both = w.drives()
    want(both["Second"]["same_disk_as"] == "Red", "two partitions count as two disks", w)
    want(w.js("need", w.db)["files_at_risk"] == len(w.pc()), "their copies count twice", w)


def main():
    names = sys.argv[3:] or list(CASES)
    bad = 0
    for name in names:
        w = Desk(CLI, os.path.join(WORK, name))
        try:
            CASES[name](w)
            print("%s: ok" % name, flush=True)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (name, str(e)[:3000]), flush=True)
    return bad != 0


sys.exit(main())
