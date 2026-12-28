#!/usr/bin/env python3
"""Nothing a drive holds is dropped from a restore without a word.

lost     a folder is left out by a skip rule after it was backed up, the PC is
         lost: a restore of everything, of the root, of the folder and to a
         date brings it, says how many files that are and since when, and
         --without-left-out leaves them out and says that; a file left out
         before it was ever backed up is none of them
there    a left-out file that changed since is there when all is restored into
         its own folder: left alone, and no conflict
gone     left-out files that are deleted later are deleted files from the next
         scan on, no alarm of many files at once comes of it, and a restore
         says that they are not in it; restored, they are left out again
cut      a restore into the root that has not brought the left-out files back
         yet does not make the next scan call them deleted
waves    ransomware that renames, a few files first and backed up, then the
         rest, accepted: the date the program gives is from before both; with
         too few files first to count, a restore to the date says so
wiped    the same where the files are deleted and nothing is in their place
tidy     a folder cleared up, one copied and the old one deleted later, and one
         moved, in the week before such a change, are none of its beginning

Run as  r8_w3_kept.py <brodalf-cli-hw> <empty work folder>
"""
import json
import os
import random
import re
import shutil
import subprocess
import sys

CLI, WORK = (os.path.abspath(a) for a in sys.argv[1:3])
DAY = 86400
failures = []
shutil.rmtree(WORK, ignore_errors=True)
BASE = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
for d in ("state", "tmp", "home"):
    os.makedirs(os.path.join(WORK, d))
BASE.update(BRODALF_LOG=os.path.join(WORK, "state", "brodalf.log"), BRODALF_STATE=os.path.join(WORK, "state"),
            TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            path = os.path.join(d, n)
            with open(path, "rb") as f:
                out[os.path.relpath(path, top)] = f.read()
    return out


class Case:
    def __init__(self, name, files=60):
        self.name, self.clock = name, 0
        self.docs = self.p("pc", "Docs")
        for d in ("pc/Docs", "Red", "Blue"):
            os.makedirs(self.p(d))
        for i in range(files):
            self.write("d%d/f%d.txt" % (i % 5, i), "file %d " % i * 40)
        self.db = self.p("pc", "my.brodalf")
        self.run("new", self.db, self.docs)
        for d in ("Red", "Blue"):
            self.run("drive", self.db, self.p(d), d)

    def p(self, *a):
        return os.path.join(WORK, self.name, *a)

    def write(self, rel, text):
        path = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(text if isinstance(text, bytes) else text.encode())

    def bad(self, what):
        failures.append(self.name)
        print("FAIL: %s: %s" % (self.name, what))

    def run(self, *args, code=0, has=(), hasnt=()):
        env = dict(BASE, BRODALF_TEST_HW=";".join("%s=Disk|S%d|%d|%d|%d" % (self.p(d), i, 10 ** 12, i, i) for i, d in enumerate(("pc", "Red", "Blue"))),
                   BRODALF_TEST_VOLUMES=self.p("Red") + ";" + self.p("Blue"))
        if self.clock:
            env["BRODALF_TEST_CLOCK"] = str(self.clock)
        r = subprocess.run([CLI, *args], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = " ".join(r.stdout.decode("utf-8", "replace").split())
        told = " ".join(args[:1] + args[2:])
        if code is not None and r.returncode != code:
            self.bad("%s ended with %d, not %d: %s" % (told, r.returncode, code, out[-700:]))
        for h in has:
            if h not in out:
                self.bad("%s does not say %r: %s" % (told, h, out[-900:]))
        for h in hasnt:
            if h in out:
                self.bad("%s says %r: %s" % (told, h, out[-900:]))
        return out

    def json(self, *args):
        out = self.run(*args, "--json", code=None)
        return json.loads(out[out.index("{"):])

    def restore(self, want, *args, code=0, has=(), hasnt=(), what=""):
        """A restore into a new folder gives just want."""
        to = self.p("out")
        shutil.rmtree(to, ignore_errors=True)
        out = self.run("restore", self.db, to, *args, code=code, has=has, hasnt=hasnt)
        self.same(tree(to), want, "restore " + " ".join(args) + what)
        shutil.rmtree(to, ignore_errors=True)
        return out

    def same(self, got, want, what):
        if got != want:
            self.bad("%s: %d of %d files are not as they should be (%s), %d too many (%s)"
                     % (what, sum(got.get(k) != v for k, v in want.items()), len(want), [k for k, v in want.items() if got.get(k) != v][:4],
                        len(set(got) - set(want)), sorted(set(got) - set(want))[:4]))

    def backup(self, *drives, days=1, code=0, has=(), hasnt=()):
        self.clock += days * DAY
        return self.run("backup", self.db, *(drives or ("Red", "Blue")), "--scan", code=code, has=has, hasnt=hasnt)


def in_folder(files, folder):
    return {k[len(folder) + 1:]: v for k, v in files.items() if k.startswith(folder + os.sep)}


def lost():
    c = Case("lost")
    for i in range(12):
        c.write("Videos/wedding%d.mov" % i, "irreplaceable %d " % i * 90)
    c.write("never.tmpx", "never backed up")
    c.run("skip", c.db, "--root", "Docs", "--add", "*.tmpx")
    c.backup()
    all_of = tree(c.docs)
    del all_of["never.tmpx"]
    c.run("skip", c.db, "--root", "Docs", "--add", "/Videos/")
    c.backup(has=["12 files now left out by a skip rule"])
    work = {k: v for k, v in all_of.items() if not k.startswith("Videos")}
    shutil.rmtree(c.docs)
    os.remove(c.db)
    c.clock += DAY
    c.run("recover", c.p("Red"), c.p("Blue"), c.db)
    said = ["12 files (", "that a skip rule leaves out of backups since "]
    c.run("restore-plan", c.db, has=["72 files to restore, 0 with no copy anywhere", "among them 12 files"] + said[1:])
    c.run("restore-plan", c.db, "--without-left-out", has=["60 files to restore", "not in it: 12 files"] + said[1:])
    c.restore(all_of, has=said, hasnt=["deleted"])
    c.restore(all_of, "--root", "Docs", has=said)
    c.restore(all_of, "--before", "2099-01-01", has=said)
    # with Videos under the restored folder's own path
    c.restore({k: v for k, v in all_of.items() if k.startswith("Videos")}, "--path", "Docs/Videos", has=said)
    c.restore(work, "--without-left-out", has=["not in it: 12 files"])
    c.restore(work, "--without-left-out", "--before", "2099-01-01", has=["not in it: 12 files"])
    j = c.json("restore-plan", c.db)
    if j["files"] != 72 or j.get("files_left_out") != 12:
        c.bad("the plan as JSON: %r" % j)
    for view in (("deleted",), ("search", "wedding"), ("tree",), ("at-risk",), ("status",), ("status", "Red"), ("need",), ("versions", "Docs", "Videos/wedding0.mov")):
        c.run(view[0], c.db, *view[1:], code=None, hasnt=["still in its folder", "still in their folder", "were deleted"])
    c.run("restore", c.db, c.docs, has=["72 restored"])
    c.same(tree(c.docs), all_of, "restored to its own place")
    c.run("scan", c.db, has=["scanned 60 files", " 0 deleted,"], hasnt=["left out by"])
    c.run("restore", c.db, c.docs, has=["72 already there"])


def there():
    c = Case("there", 6)
    c.write("big.img", "as it was " * 50)
    c.write("same.img", "the same " * 50)
    c.backup()
    before = tree(c.docs)
    for f in ("/big.img", "/same.img"):
        c.run("skip", c.db, "--root", "Docs", "--add", f)
    c.backup()
    c.write("big.img", "worked on since")
    os.remove(os.path.join(c.docs, "d0", "f0.txt"))
    c.run("restore-plan", c.db, "--dest", c.docs, has=["1 of them is left alone: a skip rule leaves it out"])
    c.run("restore", c.db, c.docs, has=["1 restored", "6 already there", "1 file there was left alone: a skip rule leaves it out"], hasnt=["something else"])
    now = dict(before)
    now["big.img"] = b"worked on since"
    c.same(tree(c.docs), now, "restored over it")
    c.run("restore", c.db, c.docs, "--keep-both", has=["1 file was restored beside"])


def gone():
    c = Case("gone", 20)
    for i in range(80):
        c.write("Videos/v%d.mov" % i, "video %d " % i * 30)
    c.backup("Red")
    all_of = tree(c.docs)
    c.run("skip", c.db, "--root", "Docs", "--add", "/Videos/")
    c.run("scan", c.db, has=["80 files now left out"])
    shutil.rmtree(os.path.join(c.docs, "Videos"))
    c.clock += DAY
    c.run("scan", c.db, has=[" 80 deleted,", "of those, a skip rule had left 80 files out"], hasnt=["ransomware"])
    c.run("scan", c.db, has=[" 0 deleted,"], hasnt=["skip rule had"])
    c.backup("Red", hasnt=["ransomware"])
    c.run("deleted", c.db, has=["last seen"], hasnt=["left out", "still in"])
    c.run("at-risk", c.db, code=None, has=["80 deleted files are kept on drives"], hasnt=["left out", "still in"])
    c.restore({k: v for k, v in all_of.items() if not k.startswith("Videos")}, has=["not in it: 80 files deleted from their folders"])
    c.run("restore", c.db, c.docs, "--deleted", has=["80 restored"])
    c.same(tree(c.docs), all_of, "restored with --deleted")
    c.run("scan", c.db, has=[" 0 deleted,"])
    c.run("deleted", c.db, has=["left out by a skip rule"], hasnt=["last seen"])
    c.restore(all_of, has=["among them 80 files"])


def cut():
    c = Case("cut", 20)
    c.write("Videos/v.mov", "video " * 30)
    c.write("d0/only blue.txt", "b" * 99)
    c.backup("Blue")
    all_of = tree(c.docs)
    c.run("skip", c.db, "--root", "Docs", "--add", "/Videos/")
    os.rename(c.p("Blue"), c.p("away"))
    os.remove(os.path.join(c.docs, "d0", "only blue.txt"))
    os.rename(os.path.join(c.docs, "d0"), c.p("d0"))
    c.backup("Red")  # d1 to d4 on Red too
    os.rename(c.p("d0"), os.path.join(c.docs, "d0"))
    c.run("scan", c.db)
    shutil.rmtree(os.path.join(c.docs, "Videos"))
    c.run("restore", c.db, c.docs, code=2, has=["1 on drives that are not connected"])
    c.run("scan", c.db, hasnt=["skip rule had"], has=[" 0 deleted,"])
    c.run("deleted", c.db, has=["v.mov", "left out by a skip rule"])
    os.rename(c.p("away"), c.p("Blue"))
    c.run("restore", c.db, c.docs, has=["1 restored"])
    del all_of["d0/only blue.txt"]
    c.same(tree(c.docs), all_of, "gone on with")


def locked(c, files, ext=".locked"):
    for f in files:
        os.remove(os.path.join(c.docs, f))
        if ext:
            c.write(f + ext, os.urandom(300))


def dates(out):
    return re.findall(r'--before "([^"]+)"', out)


def hit(name, first, ext, between=None):
    """first files, then 175 of the 200; the dates the program gives, the files as they were."""
    c = Case(name, 200)
    c.backup()
    good = tree(c.docs)
    order = sorted(good)
    random.Random(3).shuffle(order)
    if between:
        between(c)
        good = tree(c.docs)
        order = [f for f in order if f in good]
    locked(c, order[:first], ext)
    c.backup("Red", days=2)
    locked(c, order[first:first + 150], ext)
    c.backup("Red", code=5)
    out = c.run("backup", c.db, "Red", "--accept-changes")
    c.clock += DAY
    return c, good, list(dict.fromkeys(dates(out)))


def waves():
    for name, ext in (("waves", ".locked"), ("wiped", "")):
        c, good, when = hit(name, 25, ext)
        # Which files were encrypted is known one by one, so that one way back does
        # for all; those that were only deleted first may have been the person's.
        if len(when) != (1 if ext else 2):
            c.bad("dates: %r" % when)
            continue
        c.restore(good, "--before", when[0], hasnt=["not in it"])
        # Said to be right, and nothing in it encrypted: undone only by its date.
        c.restore(good, "--before-change", *([] if ext else ["--before", when[0]]), hasnt=["not in it"])
        out = c.run("restore", c.db, c.p("now"), has=["which found 25 files changed or gone", *when])
        if list(dict.fromkeys(dates(out))) != when:
            c.bad("restore gives other dates: %r, not %r" % (dates(out), when))
        if ext:
            continue
        out = c.run("restore", c.db, c.p("later"), "--before", when[1], has=["not in it: 25 files that were there in the week before"])
        c.restore(good, "--before", dates(out)[0], hasnt=["not in it"])
        j = c.json("restore-plan", c.db, "--before", when[1])
        if j.get("files_gone_in_the_week_before") != 25:
            c.bad("the plan as JSON: %r" % j)
    c, good, when = hit("few", 6, ".locked")
    if len(when) != 1:
        c.bad("dates: %r" % when)
    # However few it began with: they are of it, and the date is from before them.
    c.restore(good, "--before", when[0], hasnt=["not in it"])
    c.restore(good, "--before-change", hasnt=["not in it"])


def tidy():
    def between(c):
        os.rename(os.path.join(c.docs, "d1"), os.path.join(c.docs, "moved"))
        shutil.copytree(os.path.join(c.docs, "d2"), os.path.join(c.docs, "copied"))
        c.backup("Red")
        shutil.rmtree(os.path.join(c.docs, "d2"))
        c.backup("Red")
        for i in range(60, 200, 5):  # 28 files of a folder that keeps others, and one new there
            os.remove(os.path.join(c.docs, "d0", "f%d.txt" % i))
        c.write("d0/new.txt", "new")
        c.backup("Red")

    c, good, when = hit("tidy", 0, ".locked", between)
    if len(when) != 1:
        c.bad("dates: %r" % when)
    c.restore(good, "--before", when[0], has=["not in it: 28 files that were there in the week before"])
    # Far from such a change, nothing of it is said.
    c = Case("plain", 40)
    c.backup()
    os.remove(os.path.join(c.docs, "d0", "f0.txt"))
    c.backup()
    c.clock += DAY
    c.restore(tree(c.docs), "--before", "2099-01-01", hasnt=["not in it"])
    c.restore(tree(c.docs), has=["not in it: 1 file deleted from its folder before"])


for one in (lost, there, gone, cut, waves, tidy):
    one()
print("%d failures" % len(failures))
if not failures:
    shutil.rmtree(WORK, ignore_errors=True)
sys.exit(1 if failures else 0)
