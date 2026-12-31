#!/usr/bin/env python3
"""The table of docs/DESIGN.md, "A disk that looks like a drive", row by row: how alike a
disk without copies is to a drive that is away, what the person said of it, and whether
the drive was plugged in since; and what a wrong answer leaves.

Run as  r17_g1_alike.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import Disk, World, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}
GONE = ("looks wiped", "was wiped", "copies are gone", "is gone", "nothing comes back", "never backed up", "no good copy left", "on no drive", "drive-lost")


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


class Stick(Disk):
    """Its volume's and its partition table's number can be those of an image."""
    volume = table = None

    def ident(self):
        f = super().ident().split("|")
        f[3], f[5] = self.volume or f[3], self.table or f[5]
        return "|".join(f)


class Desk(World):
    def stick(self, name, serial="", model="Portable", size=1000, volume=None, table=None):
        self.disk(name, size=size, serial=serial, model=model)
        old = self.disks[name]
        d = self.disks[name] = Stick(name, serial, model, size)
        d.at, d.volume, d.table = old.at, volume, table
        return d

    def explorer(self, name):
        """Formatted in Explorer: another volume, the same partition table."""
        d = self.disks[name]
        table = d.ident().split("|")[5]
        self.format(name)
        d.volume, d.table = None, table

    def anew(self, name):
        """A new partition table."""
        self.format(name)
        self.disks[name].volume = self.disks[name].table = None

    def swap(self, name, letter="D"):
        for d in list(self.disks.values()):
            if d.at == letter:
                self.unplug(d.name)
        if name:
            self.plug(name, letter)

    def d(self, letter="D"):
        return self.p("mnt", letter)

    def drive(self, *a, code=0):
        return self.cli("drive", self.db, self.d(), *a, code=code)

    def backup(self):
        return self.cli("backup", self.db, "--plugged", "--scan")

    def start(self, first="red"):
        for i in range(1, 9):
            self.write("Photos/p%d.jpg" % i, "photo %d\n" % i)
        self.cli("new", self.db, self.p("PC/Home"), code=0)
        self.swap(first)
        self.drive(first.capitalize())
        self.backup()
        os.remove(self.p("PC/Home/Photos/p1.jpg"))  # only on the drive from now on
        self.cli("scan", self.db, code=0)
        self.swap(None)

    def text(self, *cmds):
        return " ".join(" ".join(self.cli(c, self.db).split()) for c in cmds)

    def why(self, name):
        return self.drives()[name]["uncounted_why"]

    def one_line(self):
        return " ".join(self.out.split())


# How alike: what Red says, and what the other disk does.
OWN, OWN2 = {"serial": "4C530001"}, {"serial": "4C530002"}
DOCK = {"serial": "0123456789ABCDEF", "model": "ASMT 2115"}
LIKE = {
    # other: nothing is said
    "own numbers": (OWN, OWN2, "other"),
    "another size": (DOCK, dict(DOCK, size=2000), "other"),
    "another make": ({}, {"model": "Other"}, "other"),
    # may be
    "make and size": ({}, {}, "may be"),
    "one dock": (DOCK, DOCK, "may be"),
    "one table, no serial": ({"table": "TIMAGE"}, {"table": "TIMAGE"}, "may be"),
    "one table, two serials": (dict(OWN, table="TIMAGE"), dict(OWN2, table="TIMAGE"), "may be"),
    "one image, two serials": (dict(OWN, table="TIMAGE", volume="VIMAGE"), dict(OWN2, table="TIMAGE", volume="VIMAGE"), "may be"),
}
# The same for Red itself, without its copies: how it lost them.
SELF = {
    "own serial, formatted": (OWN, "explorer", "surely"),
    "own serial, emptied": (OWN, "empty", "surely"),
    "own serial, partitioned anew": (OWN, "anew", "may be"),
    "in a dock, partitioned anew": (DOCK, "anew", "may be"),
    "no serial, formatted": ({}, "explorer", "may be"),
    "no serial, emptied": ({}, "empty", "may be"),
    "no serial, partitioned anew": ({}, "anew", "may be"),
}


def in_doubt(w, why, asked):
    """Red's copies do not count, and are not said to be gone."""
    want(w.why("Red") == why, "Red stands as %r, not %r" % (w.why("Red"), why), w)
    text = w.text("need", "status", "drives", "deleted")
    for bad in GONE:
        want(bad not in text, "of a drive that may be whole it says: " + bad, w)
    want("Photos/p1.jpg" in text, "the deleted file is not listed", w)
    out = w.cli("restore", w.db, w.p("o"), "--deleted")
    want("1 on drives that are not connected, 0 never backed up" in " ".join(out.split()), "a restore does not ask for Red", w)
    need = " ".join(w.cli("need", w.db, code=2).split())
    at = need.lower().find("plug")
    want(at >= 0 and "Red" in need[at:at + 12] or 'Is "Red" at hand? Plug it in' in need, "it is not said to plug Red in", w)
    want("set up another drive" not in need and (need.find("set up 1 drive") < 0 or at < need.find("set up 1 drive")), "another drive comes first", w)
    risk = " ".join(w.cli("at-risk", w.db, code=2).split())
    want("set up another drive" not in risk and "plug" in risk.lower(), "at-risk: another drive comes first", w)
    want(('is not for backups' in need or "--not-for-backups" in need) == asked and ("--new" in need) == asked, "asked: %s" % need, w)
    w.check("in doubt")


def surely(w):
    want(w.why("Red") == "wiped", "Red, formatted, stands as %r" % w.why("Red"), w)
    want("looks wiped" in w.text("need"), "it is not said to look wiped", w)
    w.check("surely wiped")


def counts(w, what):
    want(w.why("Red") == "", "%s: Red does not count: %s" % (what, w.why("Red")), w)
    text = w.text("need", "status", "drives", "deleted")
    for bad in GONE:
        want(bad not in text or bad == "drive-lost", "%s: it says %s" % (what, bad), w)
    for bad in ("once, so that", "may be drive"):
        want(bad not in text, "%s: something is open still" % what, w)
    w.check(what)


def said(w, answer):
    if answer == "new":
        w.drive("Blue", "--new")
        w.backup()
    elif answer == "films":
        w.drive("--not-for-backups")
    elif answer == "wiped":
        w.drive("--wiped", "Red", "--yes")
        w.backup()


def another_disk(like, answer):
    def run(w):
        red, blue, how = LIKE[like]
        w.stick("red", **red)
        w.stick("blue", **blue)
        w.start()
        w.swap("blue")
        if how == "other":
            counts(w, "another disk")
            if answer == "wiped" and like == "another make":
                return  # it says no number: the person knows better
            said(w, answer) if answer != "wiped" else w.drive("--wiped", "Red", "--yes", code=1)
            counts(w, "another disk, " + answer)
            return
        in_doubt(w, "maybe_wiped", True)
        w.swap(None)
        in_doubt(w, "maybe_wiped", False)
        w.swap("blue")
        said(w, answer)
        if answer == "wiped":
            wrong_wipe(w)
            return
        if answer:
            want('"Red" is another disk: plug it in once' in w.text("need") + " " + w.one_line() or 'plug "Red" in once' in w.text("need"), "nothing says to plug Red in", w)
            in_doubt(w, "plug_in_once", False)
            w.swap(None)
            in_doubt(w, "plug_in_once", False)
            w.swap("blue")
            in_doubt(w, "plug_in_once", False)
        w.swap("red")
        want(w.why("Red") == "", "Red is there, and does not count", w)
        want(w.restored("--deleted").get("Photos/p1.jpg") == b"photo 1\n", "the deleted file does not come back", w)
        w.backup()
        counts(w, "Red was there")
        # For good: that disk again, also formatted, or with a film on it.
        for more in (None, "explorer", "film"):
            w.swap(None)
            if more == "explorer" and (blue.get("serial") == "4C530002" or blue is DOCK or not blue):
                w.explorer("blue") if answer != "new" else None
            elif more == "film":
                with open(os.path.join(w.top("blue"), "film.mkv"), "w") as f:
                    f.write("a film")
            w.swap("blue")
            counts(w, "that disk again (%s)" % more)
        if answer == "new":
            d = w.drives()
            want(not d["Blue"]["uncounted_why"] and not d["Blue"]["same_disk_as"] and not d["Red"]["same_disk_as"], "Red and Blue are not two drives on two disks", w)
            w.swap("red")
            w.backup()
            want(w.js("need", w.db)["files_at_risk"] == 0, "backed up to both, files are at risk", w)
    return run


def wrong_wipe(w):
    """Red lies whole in the drawer, and another disk was said to be it, wiped. Once it is
    there, all that it has comes back, and nothing on it is called gone."""
    w.write("Photos/new.jpg", "only on the other disk\n")
    w.backup()
    w.check("a wrong yes")
    w.swap("red")
    for cmd in ("need", "status", "drives", "backup"):
        text = " ".join(w.cli(cmd, w.db, *(["--plugged"] if cmd == "backup" else [])).split())
        want("from before it was set up again" in text and "--new" in text and "never backed up" not in text, "%s does not say that the real Red is there" % cmd, w)
    got = w.restored("--deleted")
    want(got.get("Photos/p1.jpg") == b"photo 1\n" and "0 never backed up" in w.one_line(), "the deleted file is on the disk plugged in, and does not come back", w)
    d = w.drives()
    want(all(not d[n]["uncounted_why"] and not d[n]["same_disk_as"] for n in ("Red", "Red, older copies")), "the two disks are not two drives", w)
    w.check("the real Red")
    for turn in ("blue", "red", "blue"):
        w.swap(turn)
        d = w.drives()
        want(all(not d[n]["uncounted_why"] for n in ("Red", "Red, older copies")), "in turn, with %s: in doubt again" % turn, w)
        got = w.restored()
        want("0 never backed up" in w.one_line(), "with %s: something is said to be never backed up" % turn, w)
        w.check("in turn")


def itself(kind, answer):
    def run(w):
        like, how, sure = SELF[kind]
        w.stick("red", **like)
        w.start()
        getattr(w, how)("red")
        w.truth["red"] = set()
        w.swap("red")
        surely(w) if sure == "surely" else in_doubt(w, "maybe_wiped", True)
        said(w, answer)
        if answer == "wiped":
            want(w.why("Red") == "", "set up again, it does not count", w)
            w.check("set up again")
        elif sure == "surely":
            # The numbers say so, whatever else is said: its copies are gone.
            want(w.why("Red") == "wiped", "it is not wiped any more", w)
            w.check("surely wiped, " + answer)
        else:
            in_doubt(w, "plug_in_once", False)
            w.swap(None)
            in_doubt(w, "plug_in_once", False)
        # One disk is there in the world: no file has two copies.
        want(w.js("need", w.db)["files_at_risk"] == len(w.pc()), "a file is said to have two copies", w)
    return run


for k in LIKE:
    for a in ("", "new", "films", "wiped"):
        CASES["another disk, %s, %s" % (k, a or "nothing said")] = another_disk(k, a)
for k in SELF:
    for a in ("new", "films", "wiped"):
        CASES["Red itself, %s, %s" % (k, a)] = itself(k, a)


@case
def the_other_drive(w):
    """Red and Blue look alike, and Blue was partitioned anew: said to be Red, wiped, it is
    not Blue either, and Blue does not count until it was there."""
    for like in ({}, DOCK):
        w.__init__(CLI, w.t)
        for n in ("red", "blue"):
            w.stick(n, **like)
        w.start()
        w.swap("blue")
        w.drive("Blue", "--new")
        w.backup()
        w.swap("red")
        w.backup()
        w.anew("blue")
        w.truth["blue"] = set()
        w.swap("blue")
        want(w.why("Red") == w.why("Blue") == "maybe_wiped", "not both are asked about", w)
        need = w.text("need")
        want(need.count("--not-for-backups") == 1 and "--wiped Red" in need and "--wiped Blue" in need, "one disk is asked about more than once", w)
        w.drive("--wiped", "Red", "--yes")
        w.backup()
        want(w.why("Blue") == "plug_in_once", "Blue counts, and may be that disk", w)
        w.check("the wrong one")
        want(w.code == 0 and w.js("need", w.db)["files_at_risk"] == len(w.pc()), "files are said to have two copies", w)
        w.swap("red")
        want(w.restored("--deleted").get("Photos/p1.jpg") == b"photo 1\n", "the real Red", w)
        want(w.why("Blue") == "plug_in_once", "Red was not wiped, so that disk was Blue: and Blue counts", w)
        w.check("the real Red")


@case
def films_in_the_dock(w):
    """A disk for films in the dock of two drives: answered once, for both."""
    for n in ("red", "blue", "film"):
        w.stick(n, **DOCK)
    w.start()
    w.swap("blue")
    w.drive("Blue", "--new")
    w.backup()
    w.swap("red")
    w.backup()
    w.swap("film")
    w.drive("--not-for-backups")
    want(w.one_line().count("plug it in once") == 2, "it is not said for each", w)
    need = " ".join(w.cli("need", w.db, code=2).split())
    want("the 2 drives said above" in need and "set up another" not in need, "to plug them in does not come first", w)
    w.swap("red")
    want(w.why("Red") == "" and w.why("Blue") == "plug_in_once", "one was there", w)
    w.swap("blue")
    w.cli("need", w.db)
    for turn in ("film", None, "red", "film"):
        w.swap(turn)
        want(w.why("Red") == w.why("Blue") == "", "both were there", w)
        want(w.js("need", w.db)["files_at_risk"] == 0, "both have everything", w)
    # A drive set up after that is not taken for the disk either.
    w.stick("green", **DOCK)
    w.swap("green")
    w.drive("Green", "--new")
    w.backup()
    w.swap("film")
    want(w.why("Green") == "", "the disk for films is asked about for a drive set up since", w)
    # A drive of this database, or no folder, is not for that.
    w.swap("red")
    w.cli("drive", w.db, w.d(), "--not-for-backups", code=1)
    w.cli("drive", w.db, w.d("H"), "--not-for-backups", code=1)
    want(w.why("Red") == "", "Red changed", w)


@case
def dock_and_image(w):
    """Disks of one dock, written from one image: a formatted drive to the letter. Once the
    drive itself was there, that is over, for good."""
    for answer in ("", "new", "films", "wiped"):
        w.__init__(CLI, w.t)
        for n in ("red", "blue"):
            w.stick(n, table="TIMAGE", **DOCK)
        w.start()
        w.swap("blue")
        surely(w)
        said(w, answer)
        w.check("answered")
        w.swap("red")
        want(w.restored("--deleted").get("Photos/p1.jpg") == b"photo 1\n", "%r: the deleted file does not come back" % answer, w)
        for turn in ("red", "blue", "red", "blue"):
            w.swap(turn)
            w.cli("need", w.db)
            want(w.why("Red") == "", "%r: Red was there, and does not count" % answer, w)
            want("never backed up" not in w.text("deleted", "need"), "%r: never backed up" % answer, w)
            w.check("in turn")


@case
def together(w):
    """Seen at once, two disks are two, whatever they say of themselves."""
    for like in ({}, DOCK, {"table": "TIMAGE"}):
        w.__init__(CLI, w.t)
        for n in ("red", "blue"):
            w.stick(n, **like)
        w.start()
        w.swap("red")
        w.plug("blue", "E")
        w.cli("need", w.db)
        w.unplug("red")
        w.cli("need", w.db)
        want(w.why("Red") == "", "%s: Red was there with that disk, and is in doubt" % like, w)
        w.unplug("blue")
        w.swap("blue")
        want(w.why("Red") == "", "%s: nor in its place" % like, w)


@case
def found_formatted(w):
    """Marked lost, and found: formatted, its copies do not count again."""
    w.stick("red", **OWN)
    w.stick("blue", **OWN2)
    w.start()
    w.cli("drive-lost", w.db, "Red", "lost", "--yes", code=0)
    w.explorer("red")
    w.truth["red"] = set()
    w.swap("red")
    out = " ".join(w.cli("drive-found", w.db, "Red", code=0).split())
    want("counts again" not in out and "looks wiped" in out and "--wiped Red" in out, "it is said to count again", w)
    want(w.why("Red") == "wiped", "and does", w)
    # One that is whole does.
    w.swap("blue")
    w.drive("Blue")
    w.backup()
    w.cli("drive-lost", w.db, "Blue", "lost", "--yes", code=0)
    want("counts again" in w.cli("drive-found", w.db, "Blue", code=0), "a whole one does not", w)


@case
def lost_in_doubt(w):
    """Marked lost while it was to be plugged in: found, it is to be so still."""
    for n in ("red", "blue"):
        w.stick(n)
    w.start()
    w.swap("blue")
    w.drive("Blue", "--new")
    w.backup()
    w.cli("drive-lost", w.db, "Red", "lost", "--yes", code=0)
    w.swap(None)
    out = " ".join(w.cli("drive-found", w.db, "Red", code=0).split())
    want("Plug it in once" in out and w.why("Red") == "plug_in_once", "it counts again", w)
    w.swap("red")
    counts(w, "there")


def main():
    names = sys.argv[3:] or list(CASES)
    bad = 0
    for name in names:
        w = Desk(CLI, os.path.join(WORK, re.sub(r"\W+", "_", name)))
        try:
            CASES[name](w)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (name, str(e)[:int(os.environ.get("SHOW", "1500"))]), flush=True)
    print("%d cases, %d wrong" % (len(names), bad))
    return bad != 0


sys.exit(main())
