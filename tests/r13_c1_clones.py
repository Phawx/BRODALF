#!/usr/bin/env python3
"""A drive copied whole to a new disk, both kept, and the new one used alone:
what only the old disk has is never called gone. It is said to be on that disk,
a restore reads it wherever it is plugged in, and nothing says to forget it or
to give that disk away.

Run as  r13_c1_clones.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r13_c1_world import CloneWorld, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}
LOST = ("no good copy", "was found damaged, missing", "deleted-forget", "--accept-old", "the only copy of")


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


def never(w, *words):
    for x in words:
        want(x not in w.out, "it says \"%s\"" % x, w)


def begin(w, new="spare", serial=("W1-0001", "S2-0002")):
    """Twelve files on Red, which is then copied to a bigger disk; since then a
    letter written, backed up and deleted, and d1 changed twice."""
    w.docs = {}
    for i in range(1, 7):
        for k in ("docs/d%d.txt", "photos/p%d.jpg"):
            w.docs[k % i] = w.text()
            w.write(k % i, w.docs[k % i])
    w.disk("red", "E", serial=serial[0], size=1000)
    w.disk(new, serial=serial[1], size=4000)
    w.cli("new", w.db, w.p("PC/Home"), code=0)
    if w.kind != "plain":
        w.cli("passphrase", w.db, code=0)
    w.cli("scan", w.db, code=0)
    w.cli("drive", w.db, w.p("mnt/E"), "Red", *{"plain": [], "sealed": ["--encrypt"], "hidden": ["--encrypt", "--hide-names"]}[w.kind], code=0)
    w.cli("backup", w.db, w.p("mnt/E"), code=0)


def since(w):
    """What Red alone gets after it was copied."""
    w.letter, w.v2 = w.text("the letter"), w.text("d1, second")
    w.write("docs/letter.txt", w.letter)
    w.write("docs/d1.txt", w.v2)
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=0)
    os.remove(w.p("PC/Home/docs/letter.txt"))
    w.v3 = w.text("d1, third")
    w.write("docs/d1.txt", w.v3)
    w.docs["docs/d1.txt"] = w.v3
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=0)


def careful(w, image=False, **kw):
    """The advice followed to the letter: the new one alone, checked, then backed up to."""
    begin(w, **kw)
    w.copy_disk("red", "spare", image)
    since(w)
    w.unplug("red")
    w.plug("spare", "E")
    w.cli("check", w.db, w.p("mnt/E"), code=2)
    never(w, *LOST)
    want("Red (other disk)" in w.out and "W1-0001" in w.out and "do not erase it" in w.out, "the check does not say what the other disk has", w)
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=0)
    w.cli("need", w.db)
    d = w.drives()["Red"]
    want(not d["uncounted"] and d["other_disks"] and d["other_disks"][0]["versions_only_there"] == 2, "drives does not say that two versions are on the other disk alone", w)


def both_back(w):
    """The letter and the second d1 come back, from whichever disk."""
    want(w.restored("--deleted").get("docs/letter.txt") == w.letter.encode(), "the letter does not come back", w)
    never(w, *LOST)
    out = w.p("v2")
    w.cli("restore-version", w.db, "Home", "docs/d1.txt", "2", out, code=0)
    with open(os.path.join(out, "d1.txt")) as f:
        want(f.read() == w.v2, "not the second version of d1", w)
    shutil.rmtree(out)


def words(w):
    """What the lists say of the two, with the old disk away or there."""
    for cmd in (["deleted", w.db], ["versions", w.db, "Home", "docs/letter.txt"], ["versions", w.db, "Home", "docs/d1.txt"], ["search", w.db, "letter"], ["status", w.db],
                ["drives", w.db]):
        w.cli(*cmd, code=0)
        never(w, *LOST)
        want("Red (other disk)" in w.out and "W1-0001" in w.out and "erase it or give it away" in w.out, "%s does not name the other disk" % cmd[0], w)
    one = [d for d in w.js("deleted", w.db) if d["path"] == "docs/letter.txt"][0]
    want(one["restorable"] and one["only_on_another_disk_of_a_drive"] and not one["no_good_copy_left"], "deleted --json", w)
    # Where a drive has it, the other disk is not named beside it.
    w.cli("search", w.db, "d3.txt", code=0)
    want(not any("d3.txt" in x and "other disk)" in x for x in w.out.splitlines()), "search names the other disk for a file that is on the drive", w)
    out = w.p("list.csv")
    w.cli("export", w.db, out, "--replace", code=0)
    with open(out, encoding="utf-8-sig") as f:
        lines = f.read().splitlines()
    os.remove(out)
    of = lambda name: [x for x in lines if name in x][0]  # noqa: E731
    want("Red (other disk)" in of("letter.txt") and "other disk)" not in of("d3.txt"), "export: %s / %s" % (of("letter.txt"), of("d3.txt")), w)


@case
def drawer(w):
    """The old disk in a drawer: said, and what a restore cannot do it says."""
    careful(w)
    words(w)
    w.cli("status", w.db, code=0)
    never(w, "missing or damaged")  # this disk never had them
    got = w.restored("--deleted")
    want(not got and "Red (other disk)" in w.out and "plug it in" in w.out, "the restore does not say what to plug in", w)
    never(w, *LOST)


@case
def beside(w):
    """Both plugged in: the restore reads both, and --drive reads that folder."""
    careful(w)
    w.plug("red", "F")
    words(w)
    both_back(w)
    want(w.restored("--deleted", "--drive", w.p("mnt/F")).get("docs/letter.txt") == w.letter.encode(), "--drive with the old disk's folder does not read it", w)
    want(w.restored("--deleted", "--drive", w.p("mnt/E")).get("docs/letter.txt") == w.letter.encode(), "--drive with the new disk's folder", w)


@case
def swapped(w):
    careful(w)
    w.unplug("spare")
    w.plug("red", "E")
    w.plug("spare", "F")
    both_back(w)
    words(w)


@case
def alone(w):
    """The old one alone, then the new one alone again: each time the drive is the
    disk that is there, and what is recorded of each is its own."""
    careful(w)
    for a, b in (("spare", "red"), ("red", "spare"), ("spare", "red")):
        w.unplug(a)
        w.plug(b, "E")
        d = w.drives()["Red"]
        want(d["uncounted"] == 3 and len(d["other_disks"]) == 1, "a disk turned up again", w)
        if b == "red":
            both_back(w)
        w.cli("check", w.db, w.p("mnt/E"))
        never(w, *LOST)
        want(not w.drives()["Red"]["uncounted"], "it counts after the check", w)
        # The new one lacks the letter and the second d1; the old one has all.
        want(w.code == (0 if b == "red" else 2) or b == "spare", "the old one has all it was checked for", w)


@case
def its_own(w):
    """The advice: the old disk made a drive of its own, alone or beside the new
    one. Both count then, and nothing is on another disk any more."""
    for how in ("alone", "beside"):
        x = CloneWorld(CLI, w.t + "-" + how, w.kind)
        careful(x)
        if how == "alone":
            x.unplug("spare")
        x.plug("red", "F")
        x.cli("drive", x.db, x.p("mnt/F"), "Old Red", "--new", code=0)
        x.cli("check", x.db, x.p("mnt/F"), code=0)
        if how == "alone":
            x.plug("spare", "E")
        x.cli("check", x.db, x.p("mnt/E"))
        d = x.drives()
        want(sorted(d) == ["Old Red", "Red"] and not any(v["uncounted"] or v["other_disks"] for v in d.values()), "two drives that count", x)
        x.cli("backup", x.db, "--plugged", "--scan", code=0)
        x.cli("need", x.db, code=0)
        both_back(x)
        x.unplug("spare")
        both_back(x)
        x.unplug("red")
        x.plug("spare", "E")
        x.cli("deleted", x.db, code=0)
        want("Old Red" in x.out and "Red (other disk)" not in x.out, "the letter is on a drive of its own name", x)
        x.log.close()


@case
def not_checked(w):
    """The new one alone, backed up to at once, as a scheduled backup does: what is
    not there is copied, and it does not end as if all was well."""
    begin(w)
    w.copy_disk("red", "spare")
    since(w)
    w.unplug("red")
    w.plug("spare", "E")
    w.cli("backup", w.db, "--plugged", "--scan", code=2)
    never(w, "a copy of every file is on record there")
    want("do not count" in w.out and w.v3 in w.contents("spare"), "the newest d1 is not copied", w)
    words(w)
    # Again, with nothing to copy.
    w.cli("backup", w.db, "--plugged", "--scan", code=2)
    never(w, "a copy of every file is on record there")
    w.plug("red", "F")
    both_back(w)


@case
def older(w):
    """An image of the drive's own disk from before, put on a disk that says the
    same of itself: h1-4 of round 8."""
    begin(w, serial=("", ""))
    keep = w.p("image")
    numbers = w.copy_disk("red", None, True, to=keep)
    since(w)
    w.disks["spare"].size, w.disks["spare"].model = w.disks["red"].size, w.disks["red"].model
    w.image_back(keep, numbers, "spare")
    w.unplug("red")
    w.plug("spare", "E")
    w.cli("backup", w.db, "--plugged", "--scan", code=2)
    want("older copy of the drive" in w.out, "it is an older copy", w)
    never(w, "a copy of every file is on record there")
    w.cli("deleted", w.db, code=0)
    never(w, *LOST)
    want("Red (other disk)" in w.out, "the letter is on the disk from before", w)
    w.plug("red", "F")
    both_back(w)
    w.unplug("spare")
    both_back(w)


@case
def pc_lost(w):
    """The PC lost: from either disk, or both in either order, all that they hold."""
    for backed, order in ((0, "EF"), (0, "FE"), (1, "EF"), (1, "FE")):
        x = CloneWorld(CLI, "%s-%d%s" % (w.t, backed, order), w.kind)
        begin(x)
        x.copy_disk("red", "spare")
        since(x)
        x.unplug("red")
        x.plug("spare", "E")
        if backed:
            x.cli("backup", x.db, "--plugged", "--scan", code=2)
        else:
            x.cli("status", x.db)
        x.unplug("spare")
        shutil.rmtree(x.p("PC/Home"))
        os.makedirs(x.p("PC/Home"))
        if backed:
            # The new disk alone: its copy of the database knows of the other one.
            x.plug("spare", "E")
            x.db = x.p("db/alone.brodalf")
            x.cli("recover", x.p("mnt/E"), x.db)
            want({k: v.encode() for k, v in x.docs.items()} == x.restored(), "the new disk alone does not give back all files", x)
            x.restored("--deleted")
            never(x, *LOST)
            want("Red (other disk)" in x.out and "W1-0001" in x.out, "it does not name the other disk", x)
            x.unplug("spare")
        x.plug("spare", order[0])
        x.plug("red", order[1])
        x.db = x.p("db/new.brodalf")
        x.cli("recover", x.p("mnt/E"), x.p("mnt/F"), x.db)
        want({k: v.encode() for k, v in x.docs.items()} == x.restored(), "both disks do not give back all files", x)
        want(x.code == 0, "the restore says that something is left", x)
        both_back(x)
        x.log.close()


@case
def pc_lost_alone(w):
    """The PC and its database whole, its folders lost: the newest files are on the
    old disk alone, the new one was only looked at, or checked."""
    for how in ("status", "check"):
        x = CloneWorld(CLI, w.t + "-" + how, w.kind)
        begin(x)
        x.copy_disk("red", "spare")
        since(x)
        x.unplug("red")
        x.plug("spare", "E")
        x.cli(how, x.db, *([x.p("mnt/E")] if how == "check" else []))
        shutil.rmtree(x.p("PC/Home/docs"))
        x.restored()
        never(x, *LOST)
        want("Red (other disk)" in x.out, "it does not say where the newest d1 is", x)
        x.plug("red", "F")
        want({k: v.encode() for k, v in x.docs.items()} == x.restored(), "both disks do not give back all files", x)
        x.log.close()


@case
def wiped(w):
    """The old disk formatted after all: then it is told as it is."""
    careful(w)
    w.volumes["red"] = ("VNEW", w.numbers("red")[1])  # a quick format: the disk itself says who it is
    w.empty("red")
    w.plug("red", "F")
    w.cli("status", w.db)
    w.cli("deleted", w.db, code=0)
    want("only on Red (other disk), which looks wiped" in w.out, "the letter was on the disk that is wiped now", w)
    w.cli("drives", w.db, code=0)
    want("it was wiped since" in w.out, "drives does not say that the other disk was wiped", w)


@case
def lost(w):
    """The old disk lost, as the person says; and found again."""
    careful(w)
    w.cli("drive-lost", w.db, "Red (other disk)", "lost", "--yes", code=0)
    w.cli("deleted", w.db, code=0)
    want("marked lost" in w.out, "the letter is only on a lost disk", w)
    want(not w.drives()["Red"]["uncounted"], "Red itself goes on counting", w)
    w.cli("drive-found", w.db, "Red (other disk)", code=0)
    words(w)
    w.plug("red", "F")
    both_back(w)
    # Marked lost by mistake, it is found by being plugged in.
    w.unplug("red")
    w.cli("drive-lost", w.db, "Red (other disk)", "lost", "--yes", code=0)
    w.plug("red", "F")
    both_back(w)
    w.cli("drives", w.db, code=0)
    want("marked lost" not in w.out, "the other disk is plugged in, and not lost", w)


@case
def fresh(w):
    """A copy that was never the drive, plugged in beside it: what is gone from the
    drive is looked for there as well."""
    begin(w)
    since(w)
    w.copy_disk("red", "spare")
    for k in w.contents("red").values():
        if "letter" in k or ".versions" in k:
            os.remove(os.path.join(w.top("red"), "BRODALF", k))
    w.cli("deleted", w.db, code=0)
    want("no good copy left" in w.out, "the letter is gone from Red", w)
    w.plug("spare", "F")
    w.cli("deleted", w.db, code=0)
    want("Red (other disk)" in w.out, "the letter is on the disk beside", w)
    never(w, "no good copy")
    both_back(w)


@case
def damaged_beside(w):
    """A copy that is there on both, and damaged on the drive: from the other one."""
    begin(w)
    since(w)
    w.copy_disk("red", "spare")
    k = [v for v in w.contents("red").values() if v.endswith("docs/d3.txt")][0]
    p = os.path.join(w.top("red"), "BRODALF", k)
    t = os.stat(p)
    with open(p, "r+b") as f:
        f.seek(20)
        f.write(b"XXXX")
    os.utime(p, ns=(t.st_atime_ns, t.st_mtime_ns))
    os.remove(w.p("PC/Home/docs/d3.txt"))
    w.plug("spare", "F")
    want({k: v.encode() for k, v in w.docs.items()} == w.restored(), "a file damaged on one of the two does not come from the other", w)


@case
def named(w):
    """The folder a command names is the disk it uses, whichever of the two the
    drive was on last."""
    careful(w)
    w.plug("red", "F")
    w.write("docs/new.txt", w.text())
    before = {d: len(w.contents(d)) for d in ("red", "spare")}
    w.cli("backup", w.db, w.p("mnt/F"), "--scan", code=2)
    want(len(w.contents("red")) > before["red"] and len(w.contents("spare")) == before["spare"], "the backup to mnt/F went to another disk", w)
    w.cli("check", w.db, w.p("mnt/E"))
    want("13 read back ok" in w.out, "not the disk at mnt/E was checked", w)
    both_back(w)


@case
def copy_of_the_other(w):
    """A third disk with all that the second had, not seen before, alone: what the
    second got after the drive was on it is looked for there."""
    careful(w)
    w.unplug("spare")
    w.disk("third", serial="S3-0003", size=2000)
    w.copy_disk("red", "third")  # red has the letter
    w.plug("spare", "E")
    w.cli("status", w.db, code=0)
    w.unplug("spare")
    w.plug("third", "E")
    both_back(w)


@case
def not_a_copy(w):
    """Two disks with one ID are not two copies, whatever is read from them; and
    nothing is backed up to the other one."""
    careful(w)
    w.plug("red", "F")
    n = w.js("need", w.db)
    want(n["files_at_risk"] == 12, "need", w)
    before = len(w.contents("red"))
    w.write("docs/new.txt", w.text())
    w.cli("backup", w.db, "--plugged", "--scan", code=2)
    want(len(w.contents("red")) == before, "something was written to the other disk", w)
    w.cli("compress", w.db, "Red (other disk)", "on")
    want(w.code != 0, "the other disk is taken for a drive", w)


@case
def its_own_later(w):
    """A copy made a drive of its own and not checked yet: a file deleted from the PC
    after that, and one changed, are not gone, and count for nothing."""
    begin(w)
    w.copy_disk("red", "spare")
    w.plug("spare", "F")
    w.cli("drive", w.db, w.p("mnt/F"), "Second", "--new", code=0)
    for d in ("red", "spare"):
        w.unplug(d)
    os.remove(w.p("PC/Home/docs/d2.txt"))
    w.cli("scan", w.db, code=0)
    n = w.js("need", w.db)
    want(n["files_at_risk"] == 11, "need", w)
    w.cli("drive-lost", w.db, "Red", "lost", "--yes", code=0)
    w.cli("deleted", w.db, code=0)
    never(w, *LOST[:2])
    want("Second" in w.out, "d2.txt is on Second", w)
    n = w.js("need", w.db)
    want(n["files_at_risk"] == 11, "need", w)
    w.plug("spare", "F")
    want(w.restored("--deleted").get("docs/d2.txt") == w.docs["docs/d2.txt"].encode(), "d2.txt does not come back", w)


@case
def its_own_beside(w):
    """The other disk was only plugged in beside the drive once, and is away when the
    one in use is made a drive of its own: the other goes on as the drive."""
    begin(w)
    w.copy_disk("red", "spare")
    since(w)
    w.plug("spare", "F")
    w.cli("status", w.db, code=0)
    w.unplug("spare")
    w.cli("drive", w.db, w.p("mnt/E"), "Second", "--new", code=0)
    w.cli("deleted", w.db, code=0)
    never(w, *LOST[:2])
    d = w.drives()
    want(not d["Red"]["maybe_wiped"] and d["Red"]["uncounted_why"] == "id_on_another_disk", "Red is %s" % d["Red"]["uncounted_why"], w)
    n = w.js("need", w.db)
    want(n["files_at_risk"] == 12, "need", w)
    w.cli("check", w.db, "Second", code=0)
    w.plug("spare", "F")
    w.cli("check", w.db, "Red", code=2)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    n = w.js("need", w.db)
    want(n["files_at_risk"] == 0, "two drives have each file", w)
    both_back(w)


@case
def in_turn(w):
    """Two alike disks that say no serial number, used in turn: what the one got
    since is not taken to be gone when the other is plugged in again."""
    older(w)
    w.unplug("red")
    w.plug("spare", "E")
    w.write("docs/more.txt", w.text())
    w.cli("backup", w.db, "--plugged", "--scan")
    w.unplug("spare")
    w.plug("red", "E")
    w.cli("status", w.db, code=0)
    new = w.docs["docs/new.txt"] = w.text("only on red")
    w.write("docs/new.txt", new)
    w.cli("backup", w.db, "--plugged", "--scan")
    want(new in w.contents("red"), "new.txt is not on red", w)
    os.remove(w.p("PC/Home/docs/new.txt"))
    w.cli("scan", w.db, code=0)
    w.unplug("red")
    w.plug("spare", "E")
    for _ in range(2):
        w.cli("deleted", w.db, code=0)
        never(w, *LOST)
        w.cli("search", w.db, "new.txt", code=0)
        want("Red (other disk)" in w.out, "new.txt is on the other disk", w)
    w.plug("red", "F")
    want(w.restored("--deleted").get("docs/new.txt") == new.encode(), "new.txt does not come back", w)


@case
def lost_on_one(w):
    """An image, both disks with a serial number of their own. While the one in use
    is in doubt, a file goes from it: the other one has it still, and that one is
    named, not a disk that never was."""
    begin(w)
    w.copy_disk("red", "spare", True)
    w.disks["spare"].size = w.disks["red"].size
    w.unplug("red")
    w.plug("spare", "E")
    w.cli("status", w.db, code=0)
    w.unplug("spare")
    w.plug("red", "E")
    w.cli("status", w.db, code=0)
    w.plug("spare", "F")
    w.cli("status", w.db, code=0)
    w.unplug("spare")
    w.write("docs/new.txt", w.text())
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=2)
    k = [v for v in w.contents("red").values() if v.endswith("docs/d5.txt")][0]
    os.remove(os.path.join(w.top("red"), "BRODALF", k))
    os.remove(w.p("PC/Home/docs/d5.txt"))
    w.cli("scan", w.db, code=0)
    w.cli("check", w.db, "Red")
    w.cli("deleted", w.db, code=0)
    never(w, *LOST)
    want("S2-0002" in w.out and "W1-0001" not in w.out, "not the spare is named", w)
    w.plug("spare", "F")
    want(w.restored("--deleted").get("docs/d5.txt") == w.docs["docs/d5.txt"].encode(), "d5.txt does not come back", w)


@case
def image_from_before(w):
    """Two files were found gone from the drive; an image of its disk from before that
    is used alone: they are there."""
    begin(w)
    w.copy_disk("red", "spare", True)
    w.disks["spare"].size = w.disks["red"].size
    for k in [v for v in w.contents("red").values() if v.endswith(("docs/d4.txt", "docs/d5.txt"))]:
        os.remove(os.path.join(w.top("red"), "BRODALF", k))
    os.remove(w.p("PC/Home/docs/d5.txt"))
    w.cli("scan", w.db, code=0)
    w.cli("check", w.db, "Red", code=2)
    w.unplug("red")
    w.plug("spare", "E")
    w.cli("deleted", w.db, code=0)
    never(w, "no good copy")
    want(w.drives()["Red"]["uncounted"], "it counts before a check", w)
    got = w.restored("--deleted")
    want(got.get("docs/d5.txt") == w.docs["docs/d5.txt"].encode(), "d5.txt does not come back", w)
    w.cli("check", w.db, "Red", code=0)
    want(not w.drives()["Red"]["uncounted"], "it does not count after a check", w)


@case
def third_alike(w):
    """Three disks that say no serial number, the third an image of the second: it
    has what only the second is on record for, and is not taken for the first."""
    begin(w, serial=("", ""))
    for d in ("spare", "third"):
        if d == "third":
            w.disk("third", serial="", size=1000)
        w.disks[d].size, w.disks[d].model = w.disks["red"].size, w.disks["red"].model
        w.copy_disk("red", d, True)
    w.cli("status", w.db, code=0)
    w.disks["spare"].size = 4000  # this one is told apart
    w.unplug("red")
    w.plug("spare", "E")
    new = w.text("only there")
    w.write("docs/new.txt", new)
    w.cli("backup", w.db, "--plugged", "--scan", code=2)
    os.remove(w.p("PC/Home/docs/new.txt"))
    w.cli("scan", w.db, code=0)
    w.copy_disk("spare", "third", True)
    w.unplug("spare")
    w.plug("red", "E")
    w.cli("status", w.db, code=0)
    w.unplug("red")
    w.plug("third", "E")
    want(w.restored("--deleted").get("docs/new.txt") == new.encode(), "new.txt does not come back from the third", w)


@case
def over_another(w):
    """The BRODALF folder of a drive copied over that of another one: what only that
    one had is there still, and is found."""
    begin(w)
    w.disk("blue", "G", serial="B3-0003", size=2000)
    w.cli("drive", w.db, w.p("mnt/G"), "Blue", code=0)
    w.unplug("red")
    letter = w.text("only on Blue")
    w.write("docs/blue.txt", letter)
    w.cli("backup", w.db, "--plugged", "--scan", code=0)
    os.remove(w.p("PC/Home/docs/blue.txt"))
    w.cli("scan", w.db, code=0)
    w.unplug("blue")
    shutil.copytree(os.path.join(w.top("red"), "BRODALF"), os.path.join(w.top("blue"), "BRODALF"), dirs_exist_ok=True)
    w.plug("blue", "G")
    w.cli("deleted", w.db, code=0)
    never(w, "no good copy", "looks wiped")
    want(w.restored("--deleted").get("docs/blue.txt") == letter.encode(), "what Blue had does not come back", w)


def run(name, kind):
    w = CloneWorld(CLI, os.path.join(WORK, name + "-" + kind), kind)
    try:
        CASES[name](w)
        return 0
    except Wrong as e:
        print("%s (%s): %s\n" % (name, kind, str(e)[:3000]))
        return 1
    finally:
        w.log.close()


names = sys.argv[3:] or list(CASES)
bad = sum(run(n, "plain") for n in names)
bad += sum(run(n, k) for n in names for k in ("sealed", "hidden") if n in ("drawer", "beside", "alone", "not_checked", "pc_lost"))
print("%d cases, %d wrong" % (len(names), bad))
sys.exit(1 if bad else 0)
