#!/usr/bin/env python3
"""A drive's disk that is plugged in without its copies counts as no copy,
wherever it is; its BRODALF folder that was moved or renamed is found, and
said, before the drive is called wiped or no database is found.

Run as  r11_z1_drives.py <brodalf-cli-hw> <empty work folder> [name of a case]..."""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World, Wrong, files  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
CASES = {}


def case(f):
    CASES[f.__name__] = f
    return f


def want(cond, what, w):
    if not cond:
        raise Wrong("%s\n%s" % (what, w.out))


def setup(w, folder=None, two=True, serial=True):
    """Six photos, on Red and on Blue; Red is unplugged."""
    w.disk("red", "A", serial="RED-4711-0815")
    w.disk("blue", "B", serial="BLUE-1234-9876" if serial else "")
    for i in range(1, 7):
        w.write("Photos/2019/p%d.jpg" % i, "photo %d\n" % i)
    w.cli("new", w.db, w.p("PC/Home"))
    w.cli("scan", w.db, code=0)
    w.cli("drive", w.db, w.p("mnt/A"), "Red", code=0)
    at = w.p("mnt/B", folder or "")
    os.makedirs(at, exist_ok=True)
    w.cli("drive", w.db, at, "Blue", code=0)
    w.cli("backup", w.db, "--plugged", code=0)
    w.cli("need", w.db, code=0)


def not_counted(w, why, n=6):
    need = w.check(why)
    want(need["files_at_risk"] == n, "%s: %d files are at risk, not %d" % (why, need["files_at_risk"], n), w)
    w.cli("need", w.db, code=2)


@case
def letter(w):
    """Emptied, or formatted, and plugged in at another place."""
    setup(w)
    w.unplug("blue")
    w.empty("blue")
    w.plug("blue", "D")
    not_counted(w, "emptied, at another letter")
    want("Blue" in w.cli("drives", w.db) and "looks wiped" in w.out, "Blue is not said to look wiped", w)
    out = w.cli("backup", w.db, w.p("mnt/D"))
    want(w.code != 0 and "Blue" in out and "--wiped" in out, "the disk is not said to be Blue's", w)
    w.cli("drive", w.db, w.p("mnt/D"), "--wiped", "Blue", "--yes", code=0)
    w.cli("backup", w.db, "Blue", code=0)
    w.check("set up again")
    w.cli("need", w.db, code=0)


@case
def letter_likely(w):
    """A disk that says no serial number, formatted, at another place: may be
    wiped, so it does not count; with the drive itself back it does."""
    setup(w, serial=False)
    w.unplug("blue")
    other = w.disk("twin", None, model="MODEL blue")  # another disk of the same make
    w.plug("twin", "D")
    not_counted(w, "a disk that looks like Blue")
    d = w.drives()["Blue"]
    want(not d["wiped"] and d["uncounted_why"] == "maybe_wiped", "Blue is called wiped for sure", w)
    w.unplug("twin")
    w.plug("blue", "B")
    w.check("the drive itself back")
    w.cli("need", w.db, code=0)
    assert other


@case
def letter_taken(w):
    """May be wiped, and unplugged again: so it stays when another disk gets the
    letter that disk had, until the person says that it was another one."""
    setup(w, serial=False)
    w.unplug("blue")
    w.format("blue")
    w.plug("blue", "D")
    not_counted(w, "formatted, at another letter")
    w.unplug("blue")
    w.disk("stick", "D", serial="STICK-1-1", size=64)
    not_counted(w, "a stick at that letter")
    w.unplug("stick")
    w.plug("blue", "D")
    w.cli("drive", w.db, w.p("mnt/D"), "Third", "--new", code=0)
    want(not w.drives()["Blue"]["maybe_wiped"], "a new drive on that disk, and Blue may be wiped still", w)


@case
def folder(w):
    """Set up in a folder, and that is gone."""
    setup(w, folder="Backups")
    w.empty("blue")
    not_counted(w, "its folder deleted")
    want("looks wiped" in w.cli("drives", w.db), "Blue is not said to look wiped", w)
    w.unplug("blue")
    not_counted(w, "its folder deleted, unplugged")


@case
def overcopy(w):
    """Another drive's folder put over its own."""
    setup(w)
    w.write("Photos/thesis.txt", "years of work\n")
    w.cli("backup", w.db, "Blue", "--scan", code=0)
    w.disk("green", "C", serial="GREEN-333-444")
    w.cli("drive", w.db, w.p("mnt/C"), "Green", code=0)
    w.cli("backup", w.db, "Green", code=0)
    w.cli("need", w.db, code=0)
    w.empty("blue")
    shutil.copytree(w.p("mnt/A/BRODALF"), w.p("mnt/B/BRODALF"))
    w.unplug("red")
    w.unplug("green")
    w.check("Red's folder over Blue's")
    w.cli("need", w.db, code=2)
    w.cli("check", w.db, w.p("mnt/B"))
    w.check("checked")
    w.cli("need", w.db, code=2)


@case
def no_false_alarm(w):
    """Another disk where a drive was, a reader without a card, a drive at a new
    letter: nothing is called wiped."""
    setup(w)
    w.unplug("blue")
    w.disk("stick", "B", serial="STICK-1-1", size=64)
    w.check("a stick at Blue's letter")
    w.cli("need", w.db, code=0)
    w.unplug("stick")
    w.plug("blue", "E")
    w.check("Blue at a new letter")
    w.cli("need", w.db, code=0)
    w.unplug("blue")
    w.disk("same", "F", model="MODEL blue", serial="BLUE-9999-9999")
    w.check("a disk of the same make with another serial number")
    w.cli("need", w.db, code=0)
    d = w.drives()["Blue"]
    want(not d["wiped"] and not d["maybe_wiped"], "Blue is called wiped", w)


@case
def folder_elsewhere(w):
    """Set up in a folder, at another letter: there, whatever the disk says."""
    setup(w, folder="Backups", serial=False)
    w.unplug("blue")
    w.plug("blue", "E")
    w.check("in its folder at another letter")
    w.cli("need", w.db, code=0)
    d = w.drives()["Blue"]
    want(not d["wiped"] and not d["maybe_wiped"], "Blue may be wiped, they say", w)


@case
def two_alike(w):
    """Two disks of one make without serial numbers, plugged in at once: the one
    is never the other, wiped."""
    setup(w, serial=False)
    w.disk("twin", "D", model="MODEL blue")
    w.cli("backup", w.db, "--plugged", code=0)
    w.unplug("blue")
    w.check("its twin alone")
    w.cli("need", w.db, code=0)


def only_blue(w):
    """A deleted photo and an older version that only Blue has."""
    w.disk("blue", "B", serial="BLUE-1234-9876")
    for i in range(1, 7):
        w.write("Photos/2019/p%d.jpg" % i, "photo %d\n" % i)
        w.write("Photos/2020/q%d.jpg" % i, "picture %d\n" % i)
    w.cli("new", w.db, w.p("PC/Home"))
    w.cli("scan", w.db, code=0)
    w.cli("drive", w.db, w.p("mnt/B"), "Blue", code=0)
    w.cli("backup", w.db, "--plugged")
    os.remove(w.p("PC/Home/Photos/2019/p1.jpg"))
    w.write("Photos/2019/p2.jpg", "edited\n")
    w.cli("backup", w.db, "--plugged", "--scan", "--accept-changes")


def gives_back(w, older=True):
    got = w.restored("--deleted")
    want(got.get("Photos/2019/p1.jpg", b"") == b"photo 1\n", "the deleted photo does not come back: %s" % sorted(got), w)
    want(not older or "v1" in w.cli("versions", w.db, "Home", "Photos/2019/p2.jpg") and "no copy" not in w.out, "the older version is not listed", w)


@case
def moved(w):
    """Moved into a folder, or renamed, one or two levels down."""
    only_blue(w)
    for to in ("Backups/BRODALF", "BRODALF photos", "Old/Backups/BRODALF"):
        w.move("blue", "BRODALF", to)
        out = w.cli("status", w.db, "Blue")
        want(to in out and "mnt/B/BRODALF" in out and "looks wiped" not in out, "it is not said where %s is, and where it belongs" % to, w)
        w.check(to)
        out = w.cli("drive", w.db, w.p("mnt/B"), "--wiped", "Blue", "--yes")
        want(w.code != 0 and to in out, "it is set up again as wiped", w)
        out = w.cli("backup", w.db, w.p("mnt/B"))
        want(w.code != 0 and to in out, "a backup does not say where the folder is", w)
        out = w.cli("deleted", w.db)
        want("moved" in out and "wiped" not in out, "deleted does not say it", w)
        w.move("blue", to, "BRODALF")
        w.cli("backup", w.db, "Blue", code=0)
        gives_back(w)
        want("wiped" not in w.cli("status", w.db, "Blue"), "Blue still looks wiped", w)


@case
def moved_used_there(w):
    """--drive on the folder it is in now brings its copies."""
    only_blue(w)
    w.move("blue", "BRODALF", "Backups/BRODALF")
    got = w.restored("--deleted", "--drive", w.p("mnt/B/Backups"))
    want(got.get("Photos/2019/p1.jpg") == b"photo 1\n", "the deleted photo does not come back", w)


def wrongly(w):
    """Too deep to be found, set up again as wiped, then found by its owner."""
    only_blue(w)
    w.move("blue", "BRODALF", "a/b/c/d/e/BRODALF")
    w.cli("drive", w.db, w.p("mnt/B"), "--wiped", "Blue", "--yes", code=0)
    w.cli("backup", w.db, "Blue", code=0)
    w.write("Photos/2020/later.jpg", "since then\n")
    w.cli("backup", w.db, "Blue", "--scan", code=0)
    return w.p("mnt/B/a/b/c/d/e")


@case
def wrong_put_back(w):
    old = wrongly(w)
    w.move("blue", "BRODALF", "the newer one")
    w.move("blue", os.path.relpath(old, w.p("mnt/B")) + "/BRODALF", "BRODALF")
    w.cli("status", w.db)
    w.check("the old folder put back")
    gives_back(w)
    w.cli("check", w.db, "Blue", code=0)


@case
def wrong_merged(w):
    old = wrongly(w)
    for d, _, names in os.walk(old + "/BRODALF"):  # put together, the newer kept
        to = w.p("mnt/B/BRODALF", os.path.relpath(d, old + "/BRODALF"))
        os.makedirs(to, exist_ok=True)
        for n in names:
            if not os.path.exists(os.path.join(to, n)):
                shutil.copy2(os.path.join(d, n), os.path.join(to, n))
    w.cli("status", w.db)
    w.check("the two folders put together")
    gives_back(w, older=False)  # the newer p2.jpg was kept in its place


@case
def wrong_named(w):
    old = wrongly(w)
    got = w.restored("--deleted", "--drive", old)
    want(got.get("Photos/2019/p1.jpg") == b"photo 1\n", "--drive on the old folder does not bring the photo", w)
    w.check("--drive on it")
    gives_back(w)


@case
def lost_pc(w):
    """The PC lost, and only that drive, with its folder moved or renamed."""
    only_blue(w)
    pc = w.pc()
    shutil.rmtree(w.p("PC"))
    shutil.rmtree(w.p("db"))
    os.makedirs(w.p("db"))
    for i, to in enumerate(("Backups/BRODALF", "BRODALF old")):
        w.move("blue", "BRODALF", to)
        w.db = w.p("db", "new%d.brodalf" % i)
        out = w.cli("recover", w.p("mnt/B"), w.db)
        want(w.code == 0 and to in out, "the copy of the database in %s is not found" % to, w)
        got = w.restored()
        if i == 0:
            want(got == pc, "the restore does not use the folder where it is: %s" % sorted(got), w)
        else:
            want("mnt/B/BRODALF old" in w.out and "mnt/B/BRODALF\n" in w.out, "the restore does not say how to put it back", w)
        w.move("blue", to, "BRODALF")
        want(w.restored() == pc, "put back, the restore does not bring everything", w)


@case
def renamed_inside(w):
    """Photos/2019 is 2019 Italy on the drive."""
    only_blue(w)
    base = "BRODALF/" + [d for d in os.listdir(w.p("mnt/B/BRODALF")) if "-" in d][0] + "/Home/Photos/"
    w.move("blue", base + "2019", base + "2019 Italy")
    out = w.cli("status", w.db, "Blue")
    want("2019 Italy" in out and "only copy" not in out, "the new name of the folder is not said", w)
    want("2019 Italy" in w.cli("deleted", w.db), "deleted does not say it", w)
    w.check("renamed inside")
    w.move("blue", base + "2019 Italy", base + "2019")
    w.cli("status", w.db, "Blue")
    w.check("named as before")
    gives_back(w)


@case
def read_me(w):
    setup(w)
    texts = [v.decode("utf-8") for k, v in files(w.p("mnt/A")).items() if "READ ME" in k]
    want(texts and "Leave this folder where it is" in texts[0], "the READ ME does not say to leave the folder there", w)


bad = 0
for name, f in CASES.items():
    if len(sys.argv) > 3 and name not in sys.argv[3:]:
        continue
    w = World(CLI, os.path.join(WORK, name))
    try:
        f(w)
        print("ok  ", name)
    except Wrong as e:
        bad += 1
        print("BAD ", name + ":", str(e)[:1500])
    w.log.close()
sys.exit(1 if bad else 0)
