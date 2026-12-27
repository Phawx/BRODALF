#!/usr/bin/env python3
"""Whether the disk at a backup root's path is the root's own.

Run as  r8_w2_roots.py <brodalf-cli-hw> <empty work folder> [name ...]
(POSIX only). brodalf-cli-hw is the command line with tests/hw_hook.c, where
the folders of mnt/ stand for volumes ("drive letters") on disks that say
what HW has them say.
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(sys.argv[3:])
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
failures = []

#        model, serial, bytes, volume serial, disk now, table
REAL = ("Lexar", "S-REAL", 64000000000, "5C5C-0001", "/dev/sdr", "gpt:real")
OLD = ("Maxtor", "S-OLD", 500000000000, "0A0A-0002", "/dev/sdo", "gpt:old")
BLUE = ("WD Blue", "S-BLUE", 2000000000000, "D1D1-0003", "/dev/sdb", "gpt:blue")


class Case:
    def __init__(self, name, disk=REAL):
        self.name, self.base = name, os.path.join(WORK, name)
        self.hw, self.env = {}, {}
        os.makedirs(self.at("mnt"))
        os.makedirs(self.at("home/me"))
        self.db = self.at("a.brodalf")
        self.put("X", disk)
        self.put("Blue", BLUE)
        self.root = self.at("mnt/X/Photos")
        for i in range(60):
            self.write("mnt/X/Photos/2023/p%d.jpg" % i, 1000 + i)

    def bad(self, what, out=""):
        failures.append(self.name)
        print("FAIL %s: %s\n%s" % (self.name, what, out))

    def at(self, p):
        return os.path.join(self.base, p)

    def put(self, name, disk):
        os.makedirs(self.at("mnt/" + name), exist_ok=True)
        self.hw[self.at("mnt/" + name)] = disk

    def unplug(self, name):
        os.rename(self.at("mnt/" + name), self.at("away-" + name))
        return self.hw.pop(self.at("mnt/" + name))

    def plug(self, name, at, disk):
        os.rename(self.at("away-" + name), self.at("mnt/" + at))
        self.hw[self.at("mnt/" + at)] = disk

    def write(self, rel, size, data=None):
        p = self.at(rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data if data is not None else os.urandom(size))
        os.utime(p, (1700000000 + size, 1700000000 + size))

    def run(self, *a, ok=0, env=None):
        e = dict(os.environ, HOME=self.at("home/me"), BRODALF_STATE=self.base, XDG_STATE_HOME=self.base, BRODALF_LOG=self.at("log"),
                 BRODALF_TEST_MOUNTS=self.at("mnt"),
                 BRODALF_TEST_VOLUMES=";".join(self.hw),
                 BRODALF_TEST_HW=";".join("%s=%s" % (k, "|".join(map(str, v)) + ("/%d" % v[2] if v[5] else "")) for k, v in self.hw.items()))
        e.update(self.env)
        e.update(env or {})
        p = subprocess.run([CLI, *a], cwd=self.base, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
        if ok is not None and p.returncode != ok:
            self.bad("%s ended with %d, not %d" % (" ".join(a), p.returncode, ok), p.stdout + p.stderr)
        self.out = p.stdout
        return p.stdout + p.stderr

    def scan(self, what, ok=0, *more, **want):
        o = self.run("scan", self.db, "--json", *more, ok=ok)
        d = json.loads(self.out)
        for k, v in want.items():
            if d.get(k) != v:
                self.bad("%s: %s is %r, not %r" % (what, k, d.get(k), v), o)
        return d

    def start(self, *roots):
        self.run("new", self.db, *(roots or [self.root]))
        self.scan("first scan", files_new=60)
        self.run("drive", self.db, self.at("mnt/Blue"), "Blue")
        self.run("target", self.db, "1")
        self.run("backup", self.db, "Blue")
        return self

    def where(self):
        self.run("roots", self.db, "--json")
        return json.loads(self.out)[0]["path"]

    def restored(self, what, folder):
        """What a restore gives is what is in folder."""
        out = self.at("out")
        shutil.rmtree(out, ignore_errors=True)
        self.run("restore", self.db, out, "--drive", self.at("mnt/Blue"))
        if tree(out) != tree(folder):
            self.bad("%s: the restore does not give what %s holds" % (what, folder))

    def old_copy(self, name="old", newer=True):
        """A copy of the root as it was some time ago, then the root went on."""
        shutil.copytree(self.at("mnt/X"), self.at("away-" + name))
        if newer:
            for i in range(60, 66):
                self.write("mnt/X/Photos/2024/p%d.jpg" % i, 1000 + i)
            self.write("mnt/X/Photos/2023/p1.jpg", 5000)


def tree(d):
    r = {}
    for top, _, names in os.walk(d):
        for n in names:
            with open(os.path.join(top, n), "rb") as f:
                r[os.path.relpath(os.path.join(top, n), d)] = f.read()
    return r


HELD = dict(roots_on_other_disk=1, roots_missing=1, files_seen=0, files_changed=0, files_deleted=0)


# ---- Another disk got the drive letter ------------------------------------------------------------
def letter_taken(c):
    c.old_copy()
    c.start_after()
    c.unplug("X")
    c.plug("old", "X", OLD)
    o = c.run("backup", c.db, "Blue", ok=2)  # no scan first: held all the same
    if "another disk is there now" not in o:
        c.bad("a backup without a scan does not say it", o)
    c.scan("the old disk has the letter", 2, **HELD)
    o = c.run("backup", c.db, "Blue", "--scan", ok=2)
    if "another disk is there now than the one it was on" not in o or "root-move" not in o:
        c.bad("the backup does not say what to do", o)
    for view in ("need", "at-risk"):
        o = c.run(view, c.db, ok=2)
        if "another disk is there now" not in o:
            c.bad(view + " does not say it", o)
    o = c.run("roots", c.db)
    if "another disk is there now" not in o:
        c.bad("roots does not say it", o)
    c.restored("held", c.at("away-X/Photos"))
    # Set to wait for its disk: no problem, and no word but that it waits.
    c.run("wait", c.db, "Photos", "on")
    c.scan("waits", 0, roots_waiting=1, roots_on_other_disk=0, files_deleted=0)
    if "waits for its disk" not in c.run("roots", c.db):
        c.bad("roots does not say that it waits")
    # Its own disk comes back as another letter, waiting or not.
    c.plug("X", "Z", REAL)
    c.write("mnt/Z/Photos/2025/new.jpg", 777)
    c.scan("the real disk is back at Z", 0, roots_found=1, roots_missing=0, files_new=1, files_changed=0, files_deleted=0, files_older_here=0)
    if c.where() != c.at("mnt/Z/Photos"):
        c.bad("the root did not go with its disk: " + c.where())
    c.run("backup", c.db, "Blue", "--scan")
    c.restored("back at Z", c.at("mnt/Z/Photos"))


def start_after(c):
    c.run("new", c.db, c.root)
    c.run("scan", c.db)
    c.run("drive", c.db, c.at("mnt/Blue"), "Blue")
    c.run("target", c.db, "1")
    c.run("backup", c.db, "Blue")


Case.start_after = start_after


def whole_copy(c):
    """A copy that lacks nothing is another disk all the same: what is done on
    the real one later would not be seen."""
    c.old_copy(newer=False)
    c.start()
    c.unplug("X")
    c.plug("old", "X", OLD)
    c.scan("a whole copy has the letter", 2, **HELD)


def it_is_there_now(c):
    """The person says that the files are on this disk now: once, for good."""
    c.start()
    c.old_copy()
    c.run("backup", c.db, "Blue", "--scan")
    c.unplug("X")
    c.plug("old", "X", OLD)
    c.scan("taken", 2, **HELD)
    c.run("root-move", c.db, "Photos", c.root)
    # What is older there, or not there, is not taken for changed or deleted.
    c.scan("theirs now", None, roots_missing=0, files_seen=60, files_changed=0, files_deleted=0, files_older_here=1, files_missing_here=6)
    c.run("catch-up", c.db)
    c.scan("brought up to date", 0, roots_missing=0, files_seen=66, files_changed=0, files_deleted=0)
    c.restored("theirs", c.root)
    # The disk it was on before turns up: asked once, and nothing moves by itself.
    c.plug("X", "Z", REAL)
    c.scan("the first disk is plugged in", 2, roots_missing=0, roots_back=1, files_seen=66)
    if c.where() != c.root:
        c.bad("the root went back by itself: " + c.where())
    c.run("root-move", c.db, "Photos", c.root)
    c.scan("answered: it stays", 0, roots_missing=0, roots_back=0)


def new_disk_restored(c):
    """The disk is dead: a new one, where BRODALF puts the files back."""
    c.start()
    c.unplug("X")
    c.put("X", ("New", "S-NEW", 1000000000000, "7777-0007", "/dev/sdn", "gpt:new"))
    c.run("restore", c.db, c.root, "--root", "Photos", "--drive", c.at("mnt/Blue"))
    c.scan("restored to a new disk", 0, roots_missing=0, files_seen=60, files_changed=0, files_new=0)


# ---- What a disk says changes by itself --------------------------------------------------------------
def another_case(c):
    """The same disk in another USB case: it says another serial number."""
    c.start()
    c.write("mnt/X/Photos/2023/p9.jpg", 4321)
    os.remove(c.at("mnt/X/Photos/2023/p0.jpg"))
    c.hw[c.at("mnt/X")] = ("Dock", "DD5641988389", 64000000000, REAL[3], "/dev/sdx", REAL[5])
    c.scan("in a dock", 0, roots_missing=0, files_changed=1, files_deleted=1)
    c.hw[c.at("mnt/X")] = ("Dock", "DD5641988389", 63999000000, REAL[3], "/dev/sdx", "")
    c.write("mnt/X/Photos/2023/p10.jpg", 4322)
    c.scan("a dock that says no table", 0, roots_missing=0, files_changed=1)
    c.hw[c.at("mnt/X")] = ("", "", 64000000000, REAL[3], "/dev/sdx", "")
    c.write("mnt/X/Photos/2023/p11.jpg", 4323)
    c.scan("a case that says next to nothing", 0, roots_missing=0, files_changed=1)
    c.hw[c.at("mnt/X")] = REAL
    c.scan("as at first", 0, roots_missing=0, roots_back=0, files_changed=0)


def cloned(c):
    """The disk is copied whole to a new one, with its volume's number."""
    ssd = ("Fast", "S-SSD", 128000000000, REAL[3], "/dev/sds", "gpt:real")
    c.start()
    shutil.copytree(c.at("mnt/X"), c.at("away-clone"))
    c.unplug("X")
    c.plug("clone", "X", ssd)
    c.write("mnt/X/Photos/2023/p9.jpg", 4321)
    c.scan("the new disk has its place", 0, roots_missing=0, files_changed=1, files_deleted=0)
    c.scan("again", 0, roots_missing=0, roots_back=0, files_changed=0)
    # The old one turns up: one of the two is the root.
    c.plug("X", "Z", REAL)
    o = c.run("scan", c.db, ok=2)
    if c.at("mnt/Z/Photos") not in o or "only one of the two is backed" not in o:
        c.bad("the disk it was on is back, and nothing is said", o)
    c.run("root-move", c.db, "Photos", c.root)
    c.scan("answered", 0, roots_back=0, roots_missing=0)


def old_clone(c):
    """A copy of the whole disk from some time ago has its number too."""
    c.old_copy("clone")
    c.start_after()
    c.unplug("X")
    c.plug("clone", "X", ("Fast", "S-SSD", 128000000000, REAL[3], "/dev/sds", "gpt:real"))
    c.scan("an old copy of the disk", 2, **HELD)


def formatted(c):
    """The same disk, formatted, and the files put back."""
    c.start()
    c.hw[c.at("mnt/X")] = REAL[:3] + ("9999-0009",) + REAL[4:]
    c.scan("all put back", 0, roots_missing=0, files_changed=0, files_deleted=0)
    c.hw[c.at("mnt/X")] = REAL[:3] + ("8888-0008",) + REAL[4:]
    for i in range(30):
        os.remove(c.at("mnt/X/Photos/2023/p%d.jpg" % i))
    c.scan("half put back", 2, **HELD)


def untold(c):
    """A disk that says nothing (a share, a case, a container): its files tell,
    as before."""
    c.start()
    for i in range(3):
        os.remove(c.at("mnt/X/Photos/2023/p%d.jpg" % i))
    c.hw[c.at("mnt/X")] = ("", "", 0, "", "", "")
    c.scan("says nothing now", 0, roots_missing=0, files_deleted=3)
    c.hw[c.at("mnt/X")] = REAL
    c.scan("says it again", 0, roots_missing=0, files_deleted=0)


def never_told(c):
    c.hw[c.at("mnt/X")] = ("", "", 0, "", "", "")
    c.start()
    c.hw[c.at("mnt/X")] = OLD
    c.scan("it says who it is now", 0, roots_missing=0, files_deleted=0)


def two_volumes(c):
    """Another volume of the same disk has the letter now."""
    c.old_copy()
    c.start_after()
    c.unplug("X")
    second = REAL[:3] + ("5C5C-0099",) + REAL[4:]
    c.plug("old", "X", second)
    c.scan("the other volume", 2, **HELD)
    c.plug("X", "Z", REAL)
    c.scan("its own volume is at Z", 0, roots_found=1, roots_missing=0, files_changed=0, files_deleted=0)


def drive_on_that_disk(c):
    """The disk that took the letter is a backup drive too: what the drive
    says of itself does not make it the root's."""
    c.old_copy()
    c.start_after()
    c.unplug("X")
    c.plug("old", "X", OLD)
    os.makedirs(c.at("mnt/X/Backup"))
    c.run("drive", c.db, c.at("mnt/X/Backup"), "Second", ok=None)
    c.run("drives", c.db, ok=None)
    c.scan("still another disk", 2, **HELD)


# ---- The root's disk is away, and a copy is on another -------------------------------------------------
def homes(c):
    """The same folder under another user's home, which is where a missing
    root is looked for on Linux: on another disk."""
    shutil.rmtree(c.at("mnt/X/Photos"))
    for i in range(60):
        c.write("home/bob/Photos/2024/p%d.jpg" % i, 1000 + i)
    c.root = c.at("home/bob/Photos")
    c.hw[c.at("home/bob")] = REAL
    c.hw[c.at("home/me")] = OLD


def copy_elsewhere(c):
    homes(c)
    c.start()
    shutil.copytree(c.root, c.at("home/me/Photos"))
    os.rename(c.at("home/bob"), c.at("away"))
    d = c.hw.pop(c.at("home/bob"))
    c.scan("its disk is away", 2, roots_found=0, roots_missing=1, files_seen=0)
    if c.where() != c.root:
        c.bad("the root was pointed at a copy on another disk: " + c.where())
    o = c.run("scan", c.db, ok=2)
    if c.at("home/me/Photos") not in o or "on another disk, so it may be a copy" not in o:
        c.bad("the copy is not offered", o)
    if c.at("home/me/Photos") not in c.run("roots", c.db):
        c.bad("roots does not name the copy")
    # Back, its folders sorted another way, and at another letter.
    os.rename(c.at("away"), c.at("home/bob"))
    c.hw[c.at("home/bob")] = d
    os.rename(c.at("home/bob/Photos/2024"), c.at("home/bob/Photos/Summer"))
    c.write("home/bob/Photos/Summer/new.jpg", 99)
    c.scan("back", 0, roots_missing=0, files_new=1, files_moved=60, files_deleted=0)


def copy_said(c):
    """The person says that the copy is the root now."""
    homes(c)
    c.start()
    shutil.copytree(c.root, c.at("home/me/Photos"))
    os.rename(c.at("home/bob"), c.at("away"))
    c.hw.pop(c.at("home/bob"))
    c.run("root-move", c.db, "Photos", c.at("home/me/Photos"))
    c.scan("theirs", 0, roots_missing=0, files_seen=60, files_changed=0)
    # The disk it was on turns up at another letter, its folders sorted another way.
    os.rename(c.at("away"), c.at("mnt/Z"))
    c.hw[c.at("mnt/Z")] = REAL
    os.rename(c.at("mnt/Z/Photos/2024"), c.at("mnt/Z/Photos/Summer"))
    o = c.run("scan", c.db, ok=2)
    if c.at("mnt/Z/Photos") not in o or "only one of the two is backed" not in o:
        c.bad("the disk it was on is back, and nothing is said", o)
    # Moved to another disk with both there: that is a choice, not a makeshift.
    c.run("root-move", c.db, "Photos", c.at("mnt/Z/Photos"))
    c.scan("the first one is it", 0, roots_back=0, roots_missing=0)
    c.run("root-move", c.db, "Photos", c.at("home/me/Photos"))
    c.scan("moved with both there", None, roots_back=0, roots_missing=0)


def moved_on_one_disk(c):
    """A root found by its files on the disk it was on, as before; the folder
    it was in is back with its folders renamed: asked all the same."""
    homes(c)
    c.hw[c.at("home/me")] = REAL
    c.start()
    shutil.copytree(c.root, c.at("home/me/Photos"))
    os.rename(c.at("home/bob"), c.at("away"))
    c.scan("found by its files", 0, roots_found=1, roots_missing=0)
    c.scan("nothing to ask yet", 0, roots_back=0)
    os.rename(c.at("away"), c.at("home/bob"))
    os.rename(c.at("home/bob/Photos/2024"), c.at("home/bob/Photos/Summer"))
    c.write("home/bob/Photos/Summer/new.jpg", 99)
    c.scan("the first folder is back", 2, roots_back=1)
    c.run("root-move", c.db, "Photos", c.root)
    c.scan("answered", 0, roots_back=0, files_new=1, files_moved=60)
    # An empty or another folder there asks nothing.
    c.run("root-move", c.db, "Photos", c.at("home/me/Photos"))


# ---- Another PC ---------------------------------------------------------------------------------------
def new_pc(c):
    """Recovered on a new PC, with files of an older backup there: what is
    older is said to be, not held and not taken for changed."""
    c.start()
    c.old_copy()
    c.run("backup", c.db, "Blue", "--scan")
    shutil.rmtree(c.at("mnt/X"))
    c.plug("old", "X", OLD)
    os.remove(c.db)
    c.run("recover", c.at("mnt/Blue"), c.db, ok=None)
    c.scan("after the recovery", None, roots_on_other_disk=0, files_changed=0, files_deleted=0, files_older_here=1, files_missing_here=6)


for f in (letter_taken, whole_copy, it_is_there_now, new_disk_restored, another_case, cloned, old_clone, formatted, untold, never_told,
          two_volumes, drive_on_that_disk, copy_elsewhere, copy_said, moved_on_one_disk, new_pc):
    if ONLY and f.__name__ not in ONLY:
        continue
    f(Case(f.__name__))
print("%d failure(s)%s" % (len(failures), ": " + ", ".join(sorted(set(failures))) if failures else ""))
sys.exit(1 if failures else 0)
