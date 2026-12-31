#!/usr/bin/env python3
"""What a person acts on by giving a disk away, or a file up, is said only when it is
certain: that all that was on a drive's other disk is on the drives too, that no
good copy of a file is left. Two PCs that use a drive and its copy in turn, a PC
lost and recovered from an old disk or a spare copy, one drive's files copied onto
another by hand.

Run as  r14_d1_certain.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r13_c1_world import CloneWorld, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}
CLEAR = "on your drives too"
GONE = ("no good copy left", "good copy of it is left", "cannot bring it back", "deleted-forget", "never backed up")


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


def flat(w):
    return " ".join(w.out.split())


def says(w, *words):
    for x in words:
        want(x in flat(w), "it does not say \"%s\"" % x, w)


def never(w, *words):
    for x in words:
        want(x not in flat(w), "it says \"%s\"" % x, w)


def drive_args(w):
    return {"plain": [], "sealed": ["--encrypt"], "hidden": ["--encrypt", "--hide-names"]}[w.kind]


def begin(w, extra=()):
    """Five files on Red, which is on the disk wd; sg is a bigger one, empty."""
    for i in range(5):
        w.write("docs/d%d.txt" % i, w.text())
    for name, text in extra:
        w.write(name, text)
    w.disk("wd", "E", serial="WD-OLD-1111", model="WD", size=1000)
    w.disk("sg", serial="SG-NEW-3333", model="SG", size=4000)
    w.cli("new", w.db, w.p("PC/Home"), code=0)
    if w.kind != "plain":
        w.cli("passphrase", w.db, code=0)
    w.cli("scan", w.db, code=0)
    w.cli("drive", w.db, w.p("mnt/E"), "Red", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/E"), code=0)


def rm(w, rel):
    os.remove(w.p("PC/Home", rel))


def pc_lost(w):
    for d in list(w.plugged()):
        w.unplug(d.name)
    w.say("# the PC is lost")
    shutil.rmtree(w.p("PC/Home"))
    os.makedirs(w.p("PC/Home"))
    os.remove(w.db)


def other(w):
    return w.drives()["Red"]["other_disks"]


def merge(w, src, dst, skip=True):
    top = w.top(src)
    w.say("# all of", src, "copied onto", dst, "skip" if skip else "replace")
    for d, _, names in os.walk(top):
        for n in names:
            rel = os.path.relpath(os.path.join(d, n), top)
            to = os.path.join(w.top(dst), rel)
            if not (skip and os.path.exists(to)):
                os.makedirs(os.path.dirname(to), exist_ok=True)
                shutil.copy2(os.path.join(d, n), to)


@case
def at_its_letter(w):
    """The copy of the drive's disk is where the drive was, and the drive's own disk at
    another letter: that is no other disk of itself, which could go."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("sg", "E")
    w.plug("wd", "F")
    w.cli("need", w.db)
    says(w, "plugged in at two places at once")
    d = w.drives()["Red"]
    want(d["disk"]["serial"] == "WD-OLD-1111", "the drive is not on its own disk", w)
    want([o["serial"] for o in d["other_disks"]] == [w.disks["sg"].ident().split("|")[1]], "its other disks: %s" % d["other_disks"], w)
    w.cli("drives", w.db)
    never(w, CLEAR)


@case
def two_pcs(w):
    """A copy of the drive goes to another PC and is used there: its record is not
    put in place of that of the disk that stayed here."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    desk, lap = w.db, w.p("db", "laptop.brodalf")
    os.rename(w.p("PC"), w.p("desk"))
    os.makedirs(w.p("PC/Home"))
    w.plug("sg", "G")
    w.cli("recover", w.p("mnt/G"), lap, code=0)
    w.cli("restore", lap, w.p("PC/Home"), code=0)
    w.cli("check", lap, w.p("mnt/G"), code=0)
    w.write("docs/laptop.txt", w.text("laptop"))
    w.cli("backup", lap, w.p("mnt/G"), "--scan", code=0)
    w.unplug("sg")
    os.rename(w.p("PC"), w.p("lap"))
    os.rename(w.p("desk"), w.p("PC"))
    w.plug("wd", "E")
    precious = w.text("precious")
    w.write("docs/precious.txt", precious)
    w.cli("backup", desk, w.p("mnt/E"), "--scan", code=0)
    rm(w, "docs/precious.txt")
    w.cli("scan", desk, code=0)
    w.unplug("wd")
    w.plug("sg", "G")
    w.cli("need", desk)
    says(w, "on a different disk than before", "Do not erase the other disk", "take-in")
    w.cli("take-in", desk, w.p("mnt/G"), code=0)
    want(w.drives()["Red"]["uncounted_why"] == "id_on_another_disk", "taken in, its copies count with no check", w)
    w.cli("catch-up", desk)
    w.cli("check", desk, w.p("mnt/G"))
    never(w, "--accept-old", *GONE)
    o = other(w)
    want(len(o) == 1 and o[0]["serial"] == "WD-OLD-1111" and o[0]["versions_only_there"] == 1, "the disk that has the file alone is not named: %s" % o, w)
    w.cli("drives", desk)
    never(w, CLEAR)
    w.cli("deleted", desk)
    never(w, *GONE)
    says(w, "Red (other disk)", "WD-OLD-1111")
    w.unplug("sg")
    w.plug("wd", "E")
    want(w.restored("--deleted").get("docs/precious.txt") == precious.encode(), "the file does not come back from the disk that has it", w)


@case
def old_disk_at_hand(w):
    """Moved to a bigger disk and backed up there; the PC is lost, and it goes on
    from the old disk. What was written since is on that one, not on the other."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("sg", "G")
    w.cli("check", w.db, w.p("mnt/G"), code=0)
    w.write("docs/after.txt", w.text("after the move"))
    w.cli("backup", w.db, w.p("mnt/G"), "--scan", code=0)
    pc_lost(w)
    w.plug("wd", "E")
    w.cli("recover", w.p("mnt/E"), w.db, code=0)
    w.cli("restore", w.db, w.p("PC/Home"), code=0)
    precious = w.text("precious")
    w.write("docs/precious.txt", precious)
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=0)
    rm(w, "docs/precious.txt")
    w.cli("scan", w.db, code=0)
    w.unplug("wd")
    w.plug("sg", "G")
    for step in (["drives"], ["take-in", w.p("mnt/G")], ["check", w.p("mnt/G")], ["catch-up"], ["backup", w.p("mnt/G"), "--scan"]):
        w.cli(step[0], w.db, *step[1:])
        o = other(w)
        want([x["serial"] for x in o] == ["WD-OLD-1111"] and o[0]["versions_only_there"] >= 1, "after %s: %s" % (step[0], o), w)
        w.cli("deleted", w.db)
        never(w, *GONE)
    for cmd in ("drives", "status"):
        w.cli(cmd, w.db)
        never(w, CLEAR)


@case
def never_checked(w):
    """A copy of the drive with a file that is all zeros, never checked, comes to a
    database that was recovered from the old disk: it does not count until it is."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("sg", "G")
    w.write("docs/after.txt", w.text("after"))
    w.cli("backup", w.db, w.p("mnt/G"), "--scan")
    bad = os.path.join(w.top("sg"), "BRODALF", sorted(w.contents("sg").values())[0])
    size = os.path.getsize(bad)
    with open(bad, "wb") as f:
        f.write(b"\0" * size)
    pc_lost(w)
    w.plug("wd", "E")
    w.cli("recover", w.p("mnt/E"), w.db, code=0)
    w.cli("restore", w.db, w.p("PC/Home"), code=0)
    w.cli("scan", w.db, code=0)
    w.unplug("wd")
    w.plug("sg", "G")
    w.cli("take-in", w.db, w.p("mnt/G"), code=0)
    want(w.drives()["Red"]["uncounted_why"] == "id_on_another_disk", "its copies count with no check", w)
    w.cli("check", w.db, w.p("mnt/G"))
    says(w, "1 damaged")


@case
def spare(w):
    """Recovered from a spare copy: the disk that was used on is named, and what is on
    it is not said to be on the drives, before and after the check."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("wd", "E")
    thesis = w.text("months of work")
    w.write("docs/thesis.txt", thesis)
    w.cli("backup", w.db, w.p("mnt/E"), "--scan", code=0)
    pc_lost(w)
    w.plug("sg", "G")
    w.cli("recover", w.p("mnt/G"), w.db, code=0)
    says(w, "Not looked at, as it is not plugged in", "WD-OLD-1111", "it holds a newer copy of the database")
    w.cli("restore", w.db, w.p("PC/Home"), code=0)
    w.cli("scan", w.db, code=0)
    w.cli("check", w.db, w.p("mnt/G"), code=0)
    for cmd in ("drives", "status"):
        w.cli(cmd, w.db)
        never(w, CLEAR, "at mnt/G keep")
        says(w, "keep it: it may have been backed up to since", "at mnt/E")
    # As told: plugged in, and looked at again.
    w.plug("wd", "F")
    w.cli("need", w.db)
    says(w, "take-in")
    want(not other(w)[0]["nothing_lost_with_it"], "all that is on it is said to be on the drives", w)
    w.cli("take-in", w.db, w.p("mnt/F"), code=0)
    w.cli("catch-up", w.db)
    o = other(w)[0]
    want(o["all_known"] and o["versions_only_there"] == 1, "the file that only it has: %s" % o, w)
    want(w.restored().get("docs/thesis.txt") == thesis.encode(), "what is on it does not come back", w)


@case
def can_go(w):
    """One PC, the old disk with nothing of its own: that is said, as of when it was
    seen; and no longer once another PC's copy of the database was met."""
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("sg", "G")
    w.cli("drives", w.db)
    never(w, CLEAR)  # not checked
    want(other(w)[0]["versions_on_no_drive_that_counts"] == 5 and not other(w)[0]["nothing_lost_with_it"], "a copy not checked is taken for one", w)
    w.cli("check", w.db, w.p("mnt/G"), code=0)
    w.cli("drives", w.db)
    says(w, "what BRODALF had put on it then", CLEAR)
    want(other(w)[0]["nothing_lost_with_it"], "it can go, and that is not said", w)
    # Another PC has a copy of the database, and uses the new disk.
    w.unplug("sg")
    lap = w.p("db", "laptop.brodalf")
    os.rename(w.p("PC"), w.p("desk"))
    os.makedirs(w.p("PC/Home"))
    w.plug("sg", "G")
    w.cli("recover", w.p("mnt/G"), lap, code=0)
    w.cli("restore", lap, w.p("PC/Home"), code=0)
    w.write("docs/laptop.txt", w.text("laptop"))
    w.cli("backup", lap, w.p("mnt/G"), "--scan")
    shutil.rmtree(w.p("PC"))
    os.rename(w.p("desk"), w.p("PC"))
    w.cli("drives", w.db)
    never(w, CLEAR)
    says(w, "keep it: it may have been backed up to since")


@case
def put_together(w, skip=True):
    """An old drive's files copied by hand onto the one in use: found by its check, and
    before anything is said to be gone."""
    letter = w.text("the letter")
    begin(w, [("docs/letter.txt", letter)])
    rm(w, "docs/letter.txt")
    w.cli("scan", w.db, code=0)
    w.unplug("wd")
    w.plug("sg", "G")
    w.cli("drive", w.db, w.p("mnt/G"), "Big", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/G"), code=0)
    w.unplug("sg")
    merge(w, "wd", "sg", skip)
    w.plug("sg", "G")
    w.cli("check", w.db, w.p("mnt/G"), code=0)
    says(w, "1 whole file on \"Big\" was not in this database's list")
    want(w.js("deleted", w.db)[0]["drives"][:1] and "Big" in str(w.js("deleted", w.db)[0]["drives"]), "it is not listed on Big", w)
    w.format("wd")
    w.cli("deleted", w.db, code=0)
    never(w, *GONE[:3])
    want(w.restored("--deleted").get("docs/letter.txt") == letter.encode(), "it does not come back", w)


@case
def put_together_no_check(w):
    """The same with no check, the old drive wiped and set up again as told."""
    letter = w.text("the letter")
    begin(w, [("docs/letter.txt", letter)])
    rm(w, "docs/letter.txt")
    w.cli("scan", w.db, code=0)
    w.plug("sg", "G")
    w.cli("drive", w.db, w.p("mnt/G"), "Big", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/G"), code=0)
    merge(w, "wd", "sg")
    w.unplug("sg")
    w.format("wd")
    w.cli("drive", w.db, w.p("mnt/E"), "Red", "--wiped", "Red", "--yes", code=0)
    # Big is away, and nobody looked for it there.
    for cmd in ("deleted", "need", "status"):
        w.cli(cmd, w.db)
        never(w, *GONE)
    w.cli("deleted", w.db)
    says(w, "\"Big\" not looked through for it yet: plug it in")
    f = w.js("deleted", w.db)[0]
    want(not f["no_good_copy_left"] and "Big" in f["no_good_copy_known_but_not_looked_for_on"], "deleted --json: %s" % f, w)
    w.restored("--deleted")
    says(w, "Big")
    never(w, "no good copy left")
    w.plug("sg", "G")
    w.cli("deleted", w.db)
    never(w, *GONE[:3])
    want(w.restored("--deleted").get("docs/letter.txt") == letter.encode(), "it does not come back", w)


@case
def really_gone(w):
    """Every drive was looked through, and none has it: that is said, and stays so."""
    begin(w, [("docs/letter.txt", w.text("the letter"))])
    rm(w, "docs/letter.txt")
    w.cli("scan", w.db, code=0)
    w.plug("sg", "G")
    w.cli("drive", w.db, w.p("mnt/G"), "Big", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/G"), code=0)
    w.format("wd")
    w.cli("drive", w.db, w.p("mnt/E"), "Red", "--wiped", "Red", "--yes", code=0)
    w.cli("deleted", w.db)
    says(w, "no good copy left", "deleted-forget")
    w.unplug("sg")
    w.unplug("wd")
    w.cli("deleted", w.db)
    says(w, "no good copy left", "deleted-forget")
    # Another old version is lost: the drives are looked through for that.
    w.cli("deleted-forget", w.db, "--all", "--yes", code=0)
    never(w, "never backed up")


@case
def onto_the_newer(w):
    """An older version copied over the newer one by hand (Replace the files)."""
    first, second = w.text("first"), w.text("second")
    begin(w, [("docs/plan.txt", first)])
    w.write("docs/plan.txt", second)
    w.cli("scan", w.db, code=0)
    w.plug("sg", "G")
    w.cli("drive", w.db, w.p("mnt/G"), "Big", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/G"), code=0)
    # Of the old drive the files alone: its copies of the database would tell.
    rel = [k for t, k in w.contents("wd").items() if t == first][0]
    to = [k for t, k in w.contents("sg").items() if t == second][0]
    shutil.copy2(os.path.join(w.top("wd"), "BRODALF", rel), os.path.join(w.top("sg"), "BRODALF", to))
    w.format("wd")
    w.unplug("wd")
    w.cli("check", w.db, w.p("mnt/G"))
    out = w.p("v1")
    w.cli("restore-version", w.db, "Home", "docs/plan.txt", "1", out)
    want(os.path.exists(out + "/plan.txt") and open(out + "/plan.txt").read() == first, "the older version is on the drive, and does not come back", w)


@case
def dropped_in(w):
    """Files put in the drive's folder while it is plugged in: seen by the next look, with
    no check."""
    letter = w.text("the letter")
    begin(w, [("docs/letter.txt", letter)])
    rm(w, "docs/letter.txt")
    w.cli("scan", w.db, code=0)
    w.plug("sg", "G")
    w.cli("drive", w.db, w.p("mnt/G"), "Big", *drive_args(w), code=0)
    w.cli("backup", w.db, w.p("mnt/G"), code=0)
    merge(w, "wd", "sg")
    w.unplug("wd")
    w.cli("deleted", w.db, code=0)
    says(w, "Big")


def old_disk_new_drive(w, table):
    begin(w)
    w.unplug("wd")
    w.copy_disk("wd", "sg")
    w.plug("sg", "G")
    w.cli("check", w.db, w.p("mnt/G"), code=0)
    was = w.numbers("wd")[1]
    w.format("wd")
    if table:
        w.volumes["wd"] = (w.numbers("wd")[0], was)
    w.plug("wd", "E")
    w.cli("drive", w.db, w.p("mnt/E"), "Green", *drive_args(w), code=0)
    never(w, '""')
    w.cli("backup", w.db, "--plugged", code=0)
    w.cli("drives", w.db)


@case
def used_again(w):
    """The old disk, given up on BRODALF's word, formatted, and set up as another drive."""
    old_disk_new_drive(w, True)
    says(w, "it was wiped since")


@case
def partitioned_again(w):
    """The same, partitioned anew: with only its serial number the same it may be another
    disk in one dock, so it is not said that the old one is gone, nor that it can go."""
    old_disk_new_drive(w, False)
    never(w, "it was wiped since", CLEAR)
    says(w, "keep it")


@case
def drive_on_it(w):
    """The other disk has another drive of yours in a folder: it cannot go."""
    begin(w)
    os.makedirs(w.p("mnt/E/second"))
    w.cli("drive", w.db, w.p("mnt/E/second"), "Blue", *drive_args(w))
    w.unplug("wd")
    shutil.copytree(w.p("away/wd/BRODALF"), w.p("away/sg/BRODALF"))
    w.plug("sg", "G")
    w.cli("check", w.db, w.p("mnt/G"))
    w.cli("drives", w.db)
    never(w, CLEAR)
    says(w, "keep it: your drive \"Blue\" is on the same disk")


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
bad += sum(run(n, k) for n in names for k in ("sealed", "hidden") if n in ("two_pcs", "spare", "put_together", "put_together_no_check"))
print("%d cases, %d wrong" % (len(names), bad))
sys.exit(1 if bad else 0)
