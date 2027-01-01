#!/usr/bin/env python3
"""The newest news about a drive, in two copies of one database that parted: after a lost
PC and a recover from an older drive, or on two PCs.

Run as  r19_drive_news.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import Disk, World, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
ALIVE = ("PC", "db", "state", "log")
CASES = {}


def case(f):
    CASES[f.__name__] = f
    return f


class Stick(Disk):
    """own: a serial number of its own; dock: that of the dock; bare: none. table False: it
    says no partition table ID. A format gives a new volume, and a new table with anew."""
    kind, table, tables = "own", True, 0

    def ident(self):
        model, serial = {"own": ("Portable", "SER%s99" % self.name.upper()), "dock": ("Dock", "0123456789AB"), "bare": ("Portable", "")}[self.kind]
        return "%s|%s|%d|VOL%s%d|dev%s|%s|%d" % (model, serial, self.size * 10**9, self.name, self.gen, self.name,
                                                 "TAB%s%d" % (self.name, self.tables) if self.table else "", self.parts)


KINDS = [(k, t, h) for k in ("own", "dock", "bare") for t in (True, False) for h in ("empty", "format", "anew") if t or h != "anew"]


class Desk(World):
    def __init__(self, top, kind="own", table=True):
        super().__init__(CLI, top)
        self.now = 0  # the PC's clock, in seconds ahead of the real one
        self.pc_name, self.kind, self.table, self.n = "one", kind, table, 0

    def env(self):
        self.now += 60
        e = super().env()
        e["BRODALF_TEST_CLOCK"] = str(self.now)
        return e

    def want(self, cond, what):
        if not cond:
            raise Wrong("%s\n%s" % (what, self.out))

    def stick(self, *names, **kw):
        for n in names:
            self.disk(n)
            s = self.disks[n] = Stick(n, **kw)
            s.kind, s.table = self.kind, self.table

    def only(self, name):
        for d in list(self.disks.values()):
            if d.at:
                self.unplug(d.name)
        if name:
            self.plug(name, "D")

    def clear(self, name, how):
        self.only(None)
        self.format(name) if how != "empty" else self.empty(name)
        self.disks[name].tables += how == "anew"

    def start(self, *labels, goal=2):
        for i in range(3):
            self.write("Docs/f%d.txt" % i, "text %d\n" % i)
        self.cli("new", self.db, self.p("PC/Home"), code=0)
        self.cli("target", self.db, str(goal), code=0)
        for x in labels:
            self.add(x[0].lower(), x)

    def add(self, name, label, *how):
        self.now += 86400
        if name not in self.disks:
            self.stick(name)
        self.only(name)
        self.cli("drive", self.db, self.p("mnt", "D"), *(how or (label, "--new")), code=0)
        self.cli("backup", self.db, label, "--scan", code=0)

    def visit(self, name, label, take=True):
        """Plugged in, what it knows taken in, and backed up to."""
        self.now += 86400
        self.only(name)
        if take:
            self.cli("take-in", self.db, self.p("mnt", "D"))
        self.cli("backup", self.db, label, "--scan")

    def edit(self):
        self.n += 1
        self.write("Docs/new%d.txt" % self.n, "new %d\n" % self.n)

    def lose(self, name):
        """The PC is gone; a new one, with that drive at hand."""
        self.only(None)
        for d in ALIVE:
            if os.path.exists(self.p(d)):
                os.makedirs(self.p("gone"), exist_ok=True)
                shutil.move(self.p(d), self.p("gone", "%s-%d" % (d, self.now)))
        os.makedirs(self.p("PC/Home"))
        os.makedirs(self.p("db"))
        self.now += 86400
        self.only(name)
        self.cli("recover", self.p("mnt", "D"), self.db)
        self.cli("restore", self.db, self.p("PC/Home"))
        self.cli("scan", self.db)

    def use(self, pc):
        """Two PCs, each with its own database file, state and folder, at the same places."""
        if pc == self.pc_name:
            return
        self.only(None)
        os.makedirs(self.p("pcs", self.pc_name), exist_ok=True)
        for d in ALIVE:
            if os.path.exists(self.p(d)):
                os.rename(self.p(d), self.p("pcs", self.pc_name, d))
            if os.path.exists(self.p("pcs", pc, d)):
                os.rename(self.p("pcs", pc, d), self.p(d))
        os.makedirs(self.p("PC/Home"), exist_ok=True)
        os.makedirs(self.p("db"), exist_ok=True)
        self.pc_name = pc

    def stands(self, label):
        d = self.drives()[label]
        return d["uncounted_why"] or ("lost" if d["lost"] else "counts")

    def counted(self, what, goal, on):
        """Every file is on so many disks, and with a goal of one more each is short of it."""
        self.only(None)
        self.check(what)
        self.cli("target", self.db, str(on + 1), code=0)
        need = self.js("need", self.db)["files_at_risk"]
        self.want(need == len(self.pc()), "%s: %d of %d files are short of %d copies, and no more than %d disks have them" % (what, need, len(self.pc()), on + 1, on))
        self.cli("target", self.db, str(goal), code=0)


def each(w, kinds):
    for kind, table, how in kinds:
        top = w.t
        shutil.rmtree(top)
        yield Desk(top, kind, table), how, "%s, %s, %s" % (kind, "table" if table else "no table", how)


@case
def nothing_new_to_copy(w):
    """A drive was found emptied, or set up again, and the last backup before the PC was
    lost had no file to copy: the copy of the database it left says so all the same."""
    for w, how, what in each(w, KINDS):
        for again in (False, True):
            w.start("Ann", "Bob", "Cid", goal=3)
            w.write("Docs/only.txt", "only\n")
            w.visit("b", "Bob")
            os.remove(w.p("PC/Home/Docs/only.txt"))
            w.visit("c", "Cid")
            w.visit("a", "Ann")
            w.clear("b", how)
            w.only("b")
            w.cli("need", w.db)
            if again:
                w.cli("drive", w.db, w.p("mnt", "D"), "--wiped", "Bob", "--yes", code=0)
            w.visit("c", "Cid")
            w.lose("a")
            w.only("c")
            w.cli("need", w.db)
            out = w.cli("take-in", w.db, w.p("mnt", "D"))
            w.want("nothing to bring in" not in out, what + ": nothing to bring in")
            w.counted(what + (", set up again" if again else ""), 3, 2)
            w.want("no good copy" in w.cli("deleted", w.db) if again else w.stands("Bob") != "counts", what + ": Bob's copies count on")
            # Once more: now there is nothing.
            w.only("c")
            w.want("nothing to bring in" in w.cli("take-in", w.db, w.p("mnt", "D")), what + ": news again")
            w = Desk(w.t, w.kind, w.table)


@case
def old_name_unknown(w):
    """The PC is lost; the drive at hand is from before Bob. Bob's disk is set up under
    another name, and then a newer drive tells of Bob."""
    for w, how, what in each(w, KINDS):
        w.start("Ann", "Bob", "Cid", goal=3)
        w.visit("c", "Cid")
        w.lose("a")
        w.clear("b", how)
        w.add("b", "Dan")
        w.only("c")
        w.cli("need", w.db)
        w.cli("take-in", w.db, w.p("mnt", "D"))
        w.want(w.stands("Bob") != "counts" and w.stands("Dan") == "counts", what + ": Bob and Dan are one disk")
        w.counted(what, 3, 3)
        for n, label in (("a", "Ann"), ("b", "Dan"), ("c", "Cid"), ("b", "Dan")):
            w.visit(n, label)
        w.counted(what + ", all seen again", 3, 3)


@case
def surely_gone(w):
    """The same, where the new volume is as large as the disk: nothing can be left of Bob."""
    s = os.statvfs(w.t)
    size = s.f_blocks * s.f_frsize // 10**9 + 1
    w.start()
    w.stick("a", "b", "c", size=size)
    for n in ("Ann", "Bob", "Cid"):
        w.add(n[0].lower(), n)
    w.lose("a")
    w.clear("b", "format")
    w.add("b", "Dan")
    w.visit("c", "Cid")
    w.want(w.stands("Bob") == "wiped", "Bob is not known to be wiped")
    w.counted("surely", 2, 3)


@case
def set_up_by_the_other_pc(w):
    """The other PC, which never knew Bob, formatted that disk and set it up. This one
    meets it: by plugging it in alone, before anything is taken in."""
    for w, how, what in each(w, KINDS):
        w.start("Ann", "Cid", goal=3)
        w.use("two")
        w.only("a")
        w.cli("recover", w.p("mnt", "D"), w.db)
        w.cli("restore", w.db, w.p("PC/Home"))
        w.cli("scan", w.db)
        w.use("one")
        w.add("b", "Bob")
        w.use("two")
        w.clear("b", how)
        w.add("b", "Dan")
        w.use("one")
        w.now += 86400
        w.only("b")
        w.cli("need", w.db)
        w.only(None)
        w.want(w.stands("Bob") != "counts", what + ": Bob counts beside the disk that it was")
        w.visit("b", "Dan")
        w.visit("c", "Cid")
        w.counted(what, 3, 3)


@case
def beside_each_other(w):
    """Two drives in one dock, plugged in at once as the second was set up, on a PC that
    another one does not know of: two disks, and nothing is asked."""
    w = Desk(w.t, "dock")
    w.start("Ann", goal=3)
    w.use("two")
    w.only("a")
    w.cli("recover", w.p("mnt", "D"), w.db)
    w.cli("restore", w.db, w.p("PC/Home"))
    w.cli("scan", w.db)
    w.add("b", "Bob")
    w.stick("d")
    w.plug("d", "E")
    w.cli("drive", w.db, w.p("mnt", "E"), "Dan", "--new", code=0)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    w.visit("a", "Ann")
    w.use("one")
    w.visit("a", "Ann")
    w.only(None)
    w.want(w.stands("Bob") == w.stands("Dan") == "counts", "two drives that were there at once look like one")


@case
def set_up_again(w):
    """Formatted or partitioned anew, and set up again as itself: what it held before is
    gone, whatever the disk says of itself now."""
    for w, how, what in each(w, KINDS):
        for again, first in ((False, False), (True, False), (True, True)):
            w.start("Ann", "Bob", "Cid", goal=3)
            w.write("Docs/only.txt", "only\n")
            w.visit("b", "Bob")
            os.remove(w.p("PC/Home/Docs/only.txt"))
            w.visit("c", "Cid")
            w.visit("a", "Ann")
            w.clear("b", how)
            w.only("b")
            w.cli("drive", w.db, w.p("mnt", "D"), "--wiped", "Bob", "--yes", code=0)
            if again:
                w.cli("backup", w.db, "Bob", "--scan", code=0)
            w.edit()
            w.visit("c", "Cid")
            w.lose("a")
            if first:
                w.visit("b", "Bob")
                w.want(w.stands("Bob") == "counts", what + ": Bob, brought in from itself, is in doubt")
            w.visit("c", "Cid")
            w.want(w.stands("Bob") == "counts", what + ": Bob is in doubt")
            w.want("no good copy" in w.cli("deleted", w.db), what + ": a file that went with the format is said to be there")
            w.only(None)
            w.check(what)
            w.only("b")
            w.cli("need", w.db)
            w.want(w.stands("Bob") == "counts" and "different disk" not in w.out, what + ": Bob, plugged in, is in doubt")
            w = Desk(w.t, w.kind, w.table)


@case
def well_again(w):
    """Found emptied, marked lost or broken, as the older drive was backed up last; then
    set up again, or found. The newer drive knows that it is well."""
    for w, how, what in each(w, [k for k in KINDS if k[1]] + [("own", True, x) for x in ("lost", "broken")]):
        w.start("Ann", "Bob", "Cid")
        if how in ("lost", "broken"):
            w.cli("drive-lost", w.db, "Bob", how, "--yes", code=0)
        else:
            w.clear("b", how)
            w.only("b")
            w.cli("need", w.db)
        w.edit()
        w.visit("a", "Ann")
        w.write("Docs/only.txt", "only\n")
        w.now += 86400
        w.only("b")
        if how in ("lost", "broken"):
            w.cli("drive-found", w.db, "Bob", code=0)
        else:
            w.cli("drive", w.db, w.p("mnt", "D"), "--wiped", "Bob", "--yes", code=0)
        w.cli("backup", w.db, "Bob", "--scan", code=0)
        os.remove(w.p("PC/Home/Docs/only.txt"))
        w.edit()
        w.visit("c", "Cid")
        w.lose("a")
        w.want(w.stands("Bob") != "counts", what + ": Ann does not know it")
        w.visit("c", "Cid")
        w.want(w.stands("Bob") == "counts", what + ": Bob is well, and that is not known")
        w.want("Bob" in w.cli("deleted", w.db) and "wiped" not in w.out and "lost" not in w.out, what + ": the file on Bob is given up")
        w.only(None)
        w.check(what)


@case
def settled_here(w):
    """Two PCs, and news that was settled at one of them: it does not come back with each
    exchange. A look-alike disk, not for backups, met at two; and a mark of two's."""
    for w, how, what in each(w, [("dock", True, "film"), ("own", True, "broken"), ("own", True, "lost")]):
        w.start("Ann", "Bob")
        w.visit("a", "Ann")
        w.use("two")
        w.only("a")
        w.cli("recover", w.p("mnt", "D"), w.db)
        w.cli("restore", w.db, w.p("PC/Home"))
        w.cli("scan", w.db)
        if how == "film":
            w.stick("x")
            w.only("x")
            w.cli("drive", w.db, w.p("mnt", "D"), "--not-for-backups", code=0)
            w.cli("need", w.db)
        else:
            w.cli("drive-lost", w.db, "Bob", how, "--yes", code=0)
        for i in range(4):
            w.use("two")
            w.edit()
            w.visit("a", "Ann")
            w.want(how == "film" or i == 0 or w.stands("Bob") == "counts", what + ": two does not hear that Bob is found")
            w.use("one")
            w.edit()
            w.visit("a", "Ann")
            if i:
                w.want(w.stands("Bob") == "counts", what + ": settled, and back after exchange %d" % i)
                continue
            w.only("b")
            if w.drives()["Bob"]["lost"]:
                w.cli("drive-found", w.db, "Bob", code=0)
            w.cli("backup", w.db, "Bob", "--scan")
            w.cli("check", w.db, "Bob", code=0)
            w.want(w.stands("Bob") == "counts", what + ": Bob, plugged in and checked, does not count")
            w.edit()
            w.visit("a", "Ann")


@case
def list_stays_short(w):
    """A look-alike met at one PC, and many exchanges: known once for each drive."""
    w = Desk(w.t, "dock")
    w.start("Ann", "Bob")
    w.visit("a", "Ann")
    w.use("two")
    w.only("a")
    w.cli("recover", w.p("mnt", "D"), w.db)
    w.cli("restore", w.db, w.p("PC/Home"))
    w.cli("scan", w.db)
    w.add("x", "Xen")
    sizes = []
    for _ in range(23):
        w.edit()
        w.visit("a", "Ann")
        w.use("one" if w.pc_name == "two" else "two")
        sizes.append(len(open(w.db, "rb").read()))
    w.want(sizes[-1] < sizes[1] * 1.5, "the database grows with each exchange: %s" % sizes)


@case
def worse_found_there(w):
    """A check there found copies damaged, and no file was new: that is news too."""
    w.start("Ann", "Bob", "Cid", goal=3)
    w.visit("a", "Ann")
    for d, _, names in os.walk(w.top("b")):
        for n in names:
            if n.startswith("f0.txt"):
                p = os.path.join(d, n)
                t = os.stat(p)
                with open(p, "r+b") as f:
                    f.write(b"TEXT")
                os.utime(p, ns=(t.st_atime_ns, t.st_mtime_ns))
    w.now += 86400
    w.only("b")
    w.want("damaged" in w.cli("check", w.db, "Bob"), "the check finds nothing")
    w.visit("c", "Cid")
    w.lose("a")
    w.only("c")
    w.want("nothing to bring in" not in w.cli("take-in", w.db, w.p("mnt", "D")), "a damaged copy is no news")
    w.only(None)
    w.want({f["path"]: f["copies"] for f in w.js("at-risk", w.db, "--all")["files"]}.get("Docs/f0.txt") == 2, "the damaged copy counts")


def main():
    names = sys.argv[3:] or list(CASES)
    bad = 0
    for name in names:
        w = Desk(os.path.join(WORK, name))
        try:
            CASES[name](w)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (name, str(e)[:int(os.environ.get("SHOW", "1500"))]), flush=True)
    print("%d cases, %d wrong" % (len(names), bad))
    return bad != 0


sys.exit(main())
