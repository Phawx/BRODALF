#!/usr/bin/env python3
"""A backup drive tidied by hand: what is deleted, moved or cut short there is
found by the next backup to it, never by chance.

The drives hold 3,000 files in 600 folders, so that a sample of some dozen
copies would find one folder of five about once in fifteen times. Each story
says how the drive was changed by hand, and what the next backup to it does:

 - it says how many copies are gone, from which folder, and copies them again;
   an only copy of what is not on the PC any more is named;
 - until then, a drive that BRODALF had no time to look through counts as of
   when it was last looked through, and that is said;
 - nothing of it is taken for ransomware, a wiped drive or an older copy of the
   drive, also when files there got other names; and each of those three is
   still told from it;
 - a folder that cannot be listed is not one whose copies are gone, and a drive
   pulled out during the look has nothing marked.

Run as  r9_x2_tidied.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import glob
import json
import os
import random
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
SECRET = {"BRODALF_PASSPHRASE": "correct-horse-9", "BRODALF_NEW_PASSPHRASE": "correct-horse-9"}
ALARMS = ("ransomware", "looks wiped", "older copy of the drive")


class Wrong(Exception):
    pass


class PC:
    def __init__(self, name, files=3000, folders=600, how=(), copies=1):
        self.t = os.path.join(WORK, name)
        self.user = {}
        shutil.rmtree(self.t, ignore_errors=True)
        for d in ("pc/docs", "home", "tmp", "Red", "Blue", "away"):
            os.makedirs(self.p(d))
        self.docs, self.db, self.red, self.blue = self.p("pc/docs"), self.p("x.brodalf"), self.p("Red"), self.p("Blue")
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        hw = ["%s=WD|S%s|1000000000000|V%s|s%s|i%s" % (self.p(d), d, d, d, d) for d in ("Red", "Blue", "pc")]
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_LOG=self.p("log"), BRODALF_TEST_MOUNTS=self.p("none"),
                        BRODALF_TEST_VOLUMES=self.red + ";" + self.blue, BRODALF_TEST_HW=";".join(hw))
        if "--encrypt" in how:
            self.env.update(SECRET)
        for i in range(files):
            self.write("y%d/d%d/f%d.txt" % (i % folders % 10, i % folders, i), "file %d\n" % i)
        self.run("new", self.db, self.docs)
        self.run("target", self.db, str(copies))
        self.run("option", self.db, "reserve_mb", "0")
        self.run("drive", self.db, self.red, "Red", "--yes", *how)
        self.run("drive", self.db, self.blue, "Blue", "--yes")
        self.run("backup", self.db, "Red", "Blue", "--scan")

    def p(self, *a):
        return os.path.join(self.t, *a)

    def write(self, rel, text):
        f = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(f), exist_ok=True)
        with open(f, "w") as o:
            o.write(text)

    def run(self, *a, want=(0,), env=None):
        r = subprocess.run([CLI, *a], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(self.env, **(env or {})), timeout=300, **self.user)
        out = r.stdout.decode("utf8", "replace")
        if want is not None and r.returncode not in want:
            raise Wrong("%s: exit %d\n%s" % (" ".join(a), r.returncode, out))
        return out

    def on(self, drive, *a):
        """a place under the database's folder on the drive"""
        return os.path.join(glob.glob(os.path.join(drive, "BRODALF", "*-*"))[0], *a)

    def away(self, label):
        """The drive in a drawer, and back."""
        a, b = self.p(label), self.p("away", label)
        os.rename(a, b) if os.path.isdir(a) else os.rename(b, a)

    def drives(self):
        r = subprocess.run([CLI, "drives", self.db, "--json"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=self.env, timeout=300)
        return {d["label"]: d for d in json.loads(r.stdout)}


def has(out, *words):
    for w in words:
        if w not in out:
            raise Wrong("lacks %r:\n%s" % (w, out))


def lacks(out, *words):
    for w in words:
        if w in out:
            raise Wrong("has %r:\n%s" % (w, out))


def whole(pc, drive):
    """Each file of the PC is on the drive as it is now."""
    held = set()
    for d, _, names in os.walk(pc.on(drive)):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                held.add(f.read())
    for d, _, names in os.walk(pc.docs):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                if f.read() not in held:
                    raise Wrong("%s is not on %s" % (os.path.join(d, n), drive))


# ---- the stories --------------------------------------------------------------


def a_folder():
    """One folder of 600 deleted from both drives, plugged in all the while."""
    pc = PC("a_folder")
    for d in (pc.red, pc.blue):
        shutil.rmtree(pc.on(d, "docs/y3/d123"))
    pc.write("y1/d1/new.txt", "new")
    out = pc.run("backup", pc.db, "Red", "--scan")
    has(out, '5 copies on "Red" are gone', "this backup copies", 'gone from "Red": the folder "docs/y3/d123" (5 copies)', "6 copied")
    lacks(out, *ALARMS, "no backup can copy")
    whole(pc, pc.red)
    out = pc.run("backup", pc.db, "Blue")
    has(out, '5 copies on "Blue" are gone', "6 copied")
    whole(pc, pc.blue)
    lacks(pc.run("backup", pc.db, "Red", "Blue"), "gone")


def plugged_in():
    """Deleted in a drawer: found as the drive is plugged in, as its folders are
    listed in no time; and kept, though that command only looked."""
    pc = PC("plugged_in")
    pc.away("Red")
    shutil.rmtree(pc.on(pc.p("away", "Red"), "docs/y7/d77"))
    pc.run("need", pc.db)
    pc.away("Red")
    out = pc.run("need", pc.db)
    has(out, '5 copies on "Red" are gone', "the next backup to it", 'the folder "docs/y7/d77" (5 copies)')
    pc.away("Red")
    pc.run("status", pc.db)
    pc.away("Red")
    has(pc.run("backup", pc.db, "Red"), "5 copied")


def one_by_one():
    """Single files deleted, one cut short, one longer, all said by folder."""
    pc = PC("one_by_one")
    for i in (4, 604, 1204):
        os.remove(pc.on(pc.red, "docs/y4/d4/f%d.txt" % i))
    os.remove(pc.on(pc.red, "docs/y5/d5/f5.txt"))
    with open(pc.on(pc.red, "docs/y6/d6/f6.txt"), "w") as f:
        f.write("f")
    out = pc.run("backup", pc.db, "Red")
    has(out, '4 copies on "Red" are gone', 'files in the folder "docs/y4/d4" (3 copies)', 'files in the folder "docs/y5/d5" (1 copy)',
        '1 copy on "Red" has another size', 'of another size on "Red": files in the folder "docs/y6/d6" (1 copy)', "5 copied")
    lacks(out, *ALARMS)
    whole(pc, pc.red)


def only_copy():
    """What the PC does not have any more is named when that was its only copy,
    and counted when another drive has it."""
    pc = PC("only_copy", files=300, folders=30)
    pc.write("y1/d1/plan.txt", "the first plan")
    pc.write("y1/d1/old.txt", "an old file")
    pc.run("backup", pc.db, "Red", "--scan")
    pc.write("y1/d1/plan.txt", "a second, longer plan")
    os.remove(os.path.join(pc.docs, "y1/d1/old.txt"))
    os.remove(os.path.join(pc.docs, "y1/d1/f1.txt"))
    pc.run("backup", pc.db, "Red", "--scan")
    shutil.rmtree(pc.on(pc.red, "docs/y1/d1"))
    out = pc.run("backup", pc.db, "Red")
    has(out, 'the only copy known of "docs/y1/d1/old.txt" was among them, and it is not on this PC any more',
        'the only copy known of an older version of "docs/y1/d1/plan.txt" (version 1) was among them',
        "1 of them is an older version, or of a file not on this PC any more", "9 copied")
    lacks(out, "f1.txt")
    whole(pc, pc.red)


def slow_drive():
    """A drive whose folders take long to list is sampled as it is plugged in, and
    looked through by the backup. In between, as of when it counts is said."""
    pc = PC("slow_drive")
    counted = ("copies are counted as each drive was when last looked through", '"Red" 20')
    for n in range(4):
        # Slow whatever this computer is: a wait before the first folder, and at each hundredth.
        slow = {"BRODALF_TEST_CLOCK": str((3 + 3 * n) * 86400), "BRODALF_TEST_LOOK_MS": "1", "BRODALF_TEST_LOOK_WAIT": "5"}
        # Nothing is wrong there, so no sample finds a reason to look at every copy.
        has(pc.run("need", pc.db, env=slow), *counted)
        has(pc.run("status", pc.db, env=slow, want=(0, 2)), "every copy looked for by name and size 20")
        shutil.rmtree(pc.on(pc.red, "docs/y%d/d%d" % (n, 100 + n)))
        need = pc.run("need", pc.db, env=slow, want=(0, 2))
        # The sample is of other copies each time, and now and then of one of these.
        if "are gone" in need:
            has(need, '5 copies on "Red" are gone', 'the folder "docs/y%d/d%d" (5 copies)' % (n, 100 + n))
        else:
            has(need, *counted)
        has(pc.run("backup", pc.db, "Red", env=slow), "5 copied")
        whole(pc, pc.red)
    # Also when the last look was a moment ago: it may have been elsewhere since.
    has(pc.run("need", pc.db, env=slow, want=(0, 2)), *counted)
    lacks(pc.run("need", pc.db, env={"BRODALF_TEST_CLOCK": slow["BRODALF_TEST_CLOCK"], "BRODALF_TEST_LOOK_MS": "60000"}, want=(0, 2)), '"Red" 20')


def renamed():
    """Files on the drive given other names, and a folder moved into another one:
    neither is ransomware. Files that other contents replaced are."""
    pc = PC("renamed")
    for f in range(20, 30):
        d = pc.on(pc.red, "docs/y%d/d%d" % (f % 10, f))
        for n in os.listdir(d):
            os.rename(os.path.join(d, n), os.path.join(d, "holiday " + n))
    os.rename(pc.on(pc.red, "docs/y1/d11"), pc.on(pc.red, "docs/y2/d11"))
    out = pc.run("backup", pc.db, "Red")
    has(out, '55 copies on "Red" are gone', "and in 3 more folders there", '55 copies marked missing are on "Red" under other names')
    lacks(out, "old name back", *ALARMS)
    whole(pc, pc.red)
    for f in range(30, 40):
        d = pc.on(pc.red, "docs/y%d/d%d" % (f % 10, f))
        for n in os.listdir(d):
            with open(os.path.join(d, n + ".locked"), "wb") as o:
                o.write(random.Random(n).randbytes(40))
            os.remove(os.path.join(d, n))
    has(pc.run("need", pc.db, want=(0, 2)), "looks hit by ransomware")


def same_size_and_date():
    """Ransomware that keeps size and date, and gives other names: read, a few of
    them tell it."""
    pc = PC("same_size_and_date")
    for f in range(20, 30):
        d = pc.on(pc.red, "docs/y%d/d%d" % (f % 10, f))
        for n in os.listdir(d):
            p = os.path.join(d, n)
            st = os.stat(p)
            with open(p + ".locked", "wb") as o:
                o.write(random.Random(n).randbytes(st.st_size))
            os.utime(p + ".locked", ns=(st.st_atime_ns, st.st_mtime_ns))
            os.remove(p)
    has(pc.run("backup", pc.db, "Red", want=(2,)), "looks hit by ransomware")


def last_file():
    """The only file the last backup copied is deleted from the drive, whose copy
    of the database seems older than that backup, as FAT and time zones make it."""
    pc = PC("last_file", files=60, folders=6)
    time.sleep(0.01)
    pc.write("last.txt", "the last one")
    pc.run("backup", pc.db, "Red", "--scan")
    for f in glob.glob(pc.on(pc.red, "catalog-r*")):
        st = os.stat(f)
        os.utime(f, (st.st_atime - 7200, st.st_mtime - 7200))
    os.remove(pc.on(pc.red, "docs/last.txt"))
    out = pc.run("need", pc.db, want=(2,))
    has(out, '1 copy on "Red" is gone')
    lacks(out, *ALARMS)
    has(pc.run("backup", pc.db, "Red"), "1 copied")


def older_and_wiped():
    """An older image of the drive, and a drive emptied, are told as before."""
    pc = PC("older_and_wiped", files=600, folders=60)
    shutil.copytree(pc.red, pc.p("image"), copy_function=shutil.copy2)
    pc.write("y1/d1/later.txt", "later")
    pc.run("backup", pc.db, "Red", "--scan")
    shutil.rmtree(pc.red)
    os.rename(pc.p("image"), pc.red)
    has(pc.run("need", pc.db, want=(0, 2)), "older copy of the drive")
    pc = PC("older_and_wiped", files=600, folders=60)
    shutil.rmtree(pc.on(pc.red, "docs"))
    has(pc.run("backup", pc.db, "Red"), 'gone from "Red": the folder "docs" (600 copies)', "600 copied")
    shutil.rmtree(pc.p("Red", "BRODALF"))
    has(pc.run("need", pc.db, want=(0, 2)), "looks wiped")


def closed_folder():
    """A folder that cannot be listed, and one that is gone: only the copies of the
    second are missing."""
    if os.name == "nt":
        return "needs a folder's permissions"
    pc = PC("closed_folder")
    if os.geteuid() == 0: # who may read anything
        for d, _, names in os.walk(pc.t):
            for n in [d] + [os.path.join(d, n) for n in names]:
                os.chown(n, 65534, 65534)
        pc.user = {"user": 65534, "group": 65534, "extra_groups": []}
        try:
            pc.run("status", pc.db)
        except (OSError, Wrong):
            return "needs a user who is not root, or a work folder open to others"
    d = pc.on(pc.red, "docs/y9/d9")
    os.chmod(d, 0)
    shutil.rmtree(pc.on(pc.red, "docs/y3/d3"))
    try:
        out = pc.run("backup", pc.db, "Red")
        has(out, '5 copies on "Red" are gone', '5 copies on "Red" could not be looked for: the folder "docs/y9/d9" there cannot be listed', "5 copied")
    finally:
        os.chmod(d, 0o755)
    lacks(pc.run("backup", pc.db, "Red"), "gone", "could not be looked for")


def hidden_names():
    """An encrypted drive with hidden names: the folder is named as the PC has it."""
    pc = PC("hidden_names", files=600, folders=60, how=("--encrypt", "--hide-names"))
    top = [os.path.join(d, n) for d, _, names in os.walk(pc.on(pc.red)) for n in names if d != pc.on(pc.red)]
    for f in random.Random(1).sample(top, 7):
        os.remove(f)
    out = pc.run("backup", pc.db, "Red")
    has(out, '7 copies on "Red" are gone', 'gone from "Red": files in the folder "docs/y', "7 copied")
    lacks(out, *ALARMS)
    for f in random.Random(2).sample(top, 1):
        with open(f, "r+b") as o:
            o.truncate(20)
    out = pc.run("backup", pc.db, "Red")
    has(out, "1 copy on", "has another size", "1 copied")


def temp_names():
    """Files with temp names, and strangers, are none of its business."""
    pc = PC("temp_names", files=600, folders=60)
    for n in ("a.brodalf-tmp", "notes of mine.txt"):
        with open(pc.on(pc.red, "docs/y1/d1", n), "w") as f:
            f.write("x")
    out = pc.run("backup", pc.db, "Red")
    lacks(out, "gone", *ALARMS)
    if not os.path.exists(pc.on(pc.red, "docs/y1/d1/notes of mine.txt")):
        raise Wrong("a file of somebody else's is gone")


def pulled_out():
    """The drive goes away during the look: nothing on it is marked."""
    pc = PC("pulled_out")
    for wait in (0.0, 0.01, 0.02, 0.03, 0.05, 0.08):
        p = subprocess.Popen([CLI, "backup", pc.db, "Red"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=pc.env)
        time.sleep(wait)
        pc.away("Red")
        out = p.communicate(timeout=300)[0].decode("utf8", "replace")
        pc.away("Red")
        lacks(out, "are gone", *ALARMS)
        if pc.drives()["Red"]["copies"] != 3000:
            raise Wrong("copies were marked after %.2f s:\n%s" % (wait, out))
    lacks(pc.run("backup", pc.db, "Red"), "gone")


def cut_short():
    """Stopped during the look: nothing is marked, nothing copied, and the next
    backup finds it."""
    if os.name == "nt":
        return "needs signals"
    pc = PC("cut_short")
    shutil.rmtree(pc.on(pc.red, "docs/y3/d123"))
    seen = 0
    for wait in (0.3, 0.5, 0.7, 0.9, 1.1, 1.3):
        p = subprocess.Popen([CLI, "backup", pc.db, "Red"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=dict(pc.env, BRODALF_TEST_LOOK_WAIT="300"))
        time.sleep(wait)
        p.send_signal(signal.SIGINT)
        out = p.communicate(timeout=300)[0].decode("utf8", "replace")
        shutil.rmtree(pc.on(pc.red, "docs/y3/d123"), ignore_errors=True) # it was done before the signal came
        if "stopped" in out and "are gone" not in out:
            seen += 1
            if pc.drives()["Red"]["copies"] < 2995:
                raise Wrong("copies were marked:\n" + out)
    if not seen:
        raise Wrong("no backup was stopped during the look")
    has(pc.run("backup", pc.db, "Red"), "5 copied")


STORIES = [a_folder, plugged_in, one_by_one, only_copy, slow_drive, renamed, same_size_and_date, last_file, older_and_wiped, closed_folder, hidden_names, temp_names, pulled_out, cut_short]


def main():
    bad = 0
    for s in STORIES:
        if ONLY and not any(o in s.__name__ for o in ONLY):
            continue
        try:
            why = s()
            print("%s: %s" % (s.__name__, why and "left out: " + why or "ok"))
            if not KEEP:
                shutil.rmtree(os.path.join(WORK, s.__name__), ignore_errors=True)
        except Wrong as e:
            bad += 1
            print("%s: WRONG: %s" % (s.__name__, e))
    return bad != 0


sys.exit(main())
