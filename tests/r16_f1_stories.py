#!/usr/bin/env python3
"""Random stories of a person whose disks look alike: bare disks used one after the
other in one dock, which gives each its own serial number, and disks that say none; a
few with a number of their own. New ones are set up, old ones formatted; asked whether
a disk is a drive of theirs, wiped, the person mostly answers right, at times wrong,
at times not at all. What need says is done, sooner or later.

After every step the program's word is held against the bytes on all disks:

 - no file has more copies than there are disks that have it, as far as the program
   could see, or the person has told it;
 - no drive whose copies are all there is called wiped, only that it may be;
 - a drive's folder that is plugged in and counts for nothing is said, with the way
   to have it count;
 - no file that a disk has is said to be never backed up.

At the end every disk comes back from the drawer, one by one: what need says is done,
and all that is on it is restored.

Run as  r16_f1_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]"""
import os
import random
import re
import shutil
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r13_c1_world import CloneWorld, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
SEEDS = range(NUMS[0], NUMS[1]) if len(NUMS) > 1 else range(16)
NAMES = ["Red", "Blue", "Green", "Black", "White", "Amber"]


class Desk(CloneWorld):
    """The drives may be set up in a folder of their disks."""
    folder = inside = ""

    def top(self, name):
        return os.path.join(super().top(name), self.inside) if self.inside else super().top(name)

    def in_folder(self, f, name):
        self.inside = self.folder
        try:
            return f(name)
        finally:
            self.inside = ""

    def ids(self, name):
        return self.in_folder(super().ids, name)

    def contents(self, name):
        return self.in_folder(super().contents, name)

    def look(self):
        super().look()
        for d in self.plugged():
            self.truth[d.name] = {t.encode() for t in self.contents(d.name)}


class Story:
    def __init__(self, seed):
        self.r = random.Random(seed)
        r = self.r
        self.w = Desk(CLI, os.path.join(WORK, "s%d" % seed), r.choice(["plain"] * 6 + ["sealed", "hidden"]))
        self.like = r.choice(["dock"] * 3 + ["bare"] * 2)
        self.folder = self.w.folder = r.choice(["", "", "Backups"])
        self.right = r.choice([0.9, 0.7, 0.4])  # how often the person answers right
        self.drive = {}    # a drive's name: the disk it is on
        self.older = {}    # a disk with the folder of a drive that another one was taken for: that drive
        self.same = {}     # hidden names: a disk that is one of several of a drive: that drive
        self.wiped = {}    # a disk that was a drive and has nothing now: its name and what it had
        self.ghosts = 0
        self.hist = {}     # path: its content as scanned last
        self.n = {"asked": 0, "wrong": 0, "back": 0}

    # ---- the disks

    def add_disk(self):
        r, i = self.r, len(self.w.disks)
        own = r.random() < 0.15
        kw = {"serial": "OWN-%04d" % (1000 + 7 * i), "model": "Model %d" % i} if own else {"serial": "0123456789AB", "model": "Dock"} if self.like == "dock" else {"serial": "", "model": "Portable"}
        return self.w.disk("disk%d" % i, size=1000 if r.random() < 0.8 else 2000, **kw).name

    def letter(self, up=()):
        """Mostly the dock; else a second case beside it."""
        if self.folder:
            return "D"  # drives and need look for a folder where it was
        used = [d.at for d in self.w.plugged()]
        if self.r.random() < 0.8 and "D" not in used:
            return "D"
        return self.r.choice([x for x in "DEFG" if x not in used])

    def only(self, name):
        """In the dock, in place of what is there."""
        for d in list(self.w.plugged()):
            if self.folder or self.r.random() < 0.85 or d.at == "D":
                self.w.unplug(d.name)
        self.w.plug(name, self.letter())

    def at(self, name):
        top = self.w.top(name)
        return os.path.join(top, self.folder) if self.folder else top

    def flags(self):
        return {"plain": [], "sealed": ["--encrypt"], "hidden": ["--encrypt", "--hide-names"]}[self.w.kind]

    def empty_disk(self, name):
        return name not in self.drive.values() and name not in self.older and name not in self.same

    # ---- what is said, against what is there

    def check(self):
        w = self.w
        w.check("after this")
        drives = w.drives()
        for name, disk in self.drive.items():
            d = drives.get(name)
            if not d:
                raise Wrong("%s is not among the drives" % name)
            has = disk is not None and w.ids(disk) is not None
            if has and d["uncounted_why"] == "wiped":
                raise Wrong("%s is called wiped, and all is on %s" % (name, disk))
            if has and w.disks[disk].at and not d["connected"]:
                raise Wrong("%s is plugged in, on %s, and is said not to be" % (name, disk))
        w.cli("need", w.db)
        text = " ".join(w.out.split())
        for disk, name in self.older.items():
            if w.disks[disk].at and "from before it was set up again" not in text:
                raise Wrong("need: %s has the copies of %s that count for nothing, and it is not said" % (disk, name))
        if not self.older and not self.same and "from before it was set up again" in text:
            raise Wrong("need speaks of an older folder, and there is none")

    # ---- what happens

    def scanned(self):
        for p, t in self.w.pc().items():
            self.hist[p] = t

    def life(self):
        r, w = self.r, self.w
        for _ in range(r.randint(1, 3)):
            pc = sorted(w.pc())
            k = r.random()
            if k < 0.5 or len(pc) < 4:
                w.write("d%d/f%d.txt" % (r.randint(0, 2), w.n + 1), w.text())
            elif k < 0.8:
                w.write(r.choice(pc), w.text())
            else:
                os.remove(w.p("PC/Home", r.choice(pc)))
        w.cli("scan", w.db, code=0)
        self.scanned()
        if r.random() < 0.6:
            self.backup()

    def backup(self):
        self.w.cli("backup", self.w.db, "--plugged", "--scan")
        self.scanned()

    def turn(self):
        """Another disk in the dock."""
        w, r = self.w, self.r
        away = [d for d in w.disks if not w.disks[d].at]
        if away:
            self.only(r.choice(away))
            self.settle()
            if r.random() < 0.7:
                self.backup()

    def new_disk(self):
        if len(self.w.disks) < 5:
            self.only(self.add_disk())
            self.settle()

    def wipe(self):
        """A drive is emptied somewhere else, one way or the other."""
        w, r = self.w, self.r
        have = [n for n, d in self.drive.items() if d and not w.disks[d].at and len(self.drive) > 1]
        if not have:
            return
        name = r.choice(have)
        disk = self.drive[name]
        self.wiped[disk] = (name, set(w.truth.get(disk, ())))
        self.drive[name] = None
        if r.random() < 0.6:
            w.format(disk)
        elif r.random() < 0.6:
            t = w.numbers(disk)[1]
            w.format(disk)
            w.volumes[disk] = (w.numbers(disk)[0], t)  # as Windows formats it: the table stays
        else:
            w.empty(disk)

    def settle(self):
        """What is in the dock is asked about, or its copies are to count again."""
        w, r = self.w, self.r
        self.check()
        for d in list(w.plugged()):
            if d.name in self.older and r.random() < 0.7:
                self.count_again()
            elif self.empty_disk(d.name) and r.random() < 0.8:
                self.answer(d.name)

    def ghost(self, content):
        """Told that it is another disk, the program goes by that."""
        self.ghosts += 1
        self.w.truth["ghost%d" % self.ghosts] = set(content)

    def answer(self, disk):
        """An empty disk: a new drive, or the one it was, set up again."""
        w, r = self.w, self.r
        self.n["asked"] += 1
        root = self.at(disk)
        os.makedirs(root, exist_ok=True)
        free = [n for n in NAMES if n not in self.drive]
        was, had = self.wiped.get(disk, (None, ()))
        away = [n for n, d in self.drive.items() if not d or not w.disks[d].at]
        if was and self.drive.get(was):
            was = None  # that name is on another disk by now
        true = was or "new"
        say = true if r.random() < self.right else r.choice([n for n in away + ["new"] if n != true] or [true])
        if say != true:
            self.n["wrong"] += 1
        if say == "new":
            if not free:
                return
            w.cli("drive", w.db, root, free[0], "--new", *self.flags())
            if w.code:
                return
            self.drive[free[0]] = disk
        else:
            w.cli("drive", w.db, root, "--wiped", say, "--yes")
            if w.code:  # it says that it is another disk
                return
            if self.drive[say]:
                self.older[self.drive[say]] = say
            for d in [d for d, n in self.same.items() if n == say]:
                self.older[d] = self.same.pop(d)
            self.drive[say] = disk
        # What the person said of the others is taken for true.
        if self.wiped.get(disk):
            name, had = self.wiped.pop(disk)
            if name != say:
                self.ghost(had)
        w.look()
        self.backup()

    def count_again(self):
        """As need says it."""
        w = self.w
        for _ in range(3):
            m = re.search(r"brodalf-cli drive \S+ (\"[^\"]+\"|\S+) (\"[^\"]+\"|\S+) --new", w.cli("need", w.db).split("from before it was set up again")[-1])
            if "from before it was set up again" not in w.out or not m:
                return
            root, name = m.group(1).strip('"'), m.group(2).strip('"')
            disk = w.at(root.split("/")[1])
            if disk not in self.older and disk not in self.same:
                raise Wrong("need says that %s has an older folder" % disk)
            w.cli("drive", w.db, w.p(root), name, "--new", code=0)
            self.back(disk, name)

    def back(self, disk, name):
        was = self.older.pop(disk, None) or self.same[disk]
        self.n["back"] += 1
        if self.w.kind == "hidden":
            # That drive again; the other disks are more of it, and count once checked.
            for d in [disk, self.drive[was]] + [d for d, n in self.older.items() if n == was]:
                if d:
                    self.older.pop(d, None)
                    self.same[d] = was
            self.drive[was] = None
            if self.r.random() < 0.6:
                self.checked()
        else:
            self.drive[name] = disk

    def checked(self):
        """Every copy is read, where need says that they do not count until then."""
        w = self.w
        w.cli("need", w.db)
        if "do not count until a check reads every copy" in " ".join(w.out.split()):
            for d in w.plugged():
                w.cli("check", w.db, self.at(d.name))

    def restore(self, *args):
        """No file that a disk has is said to be never backed up."""
        w = self.w
        got = w.restored(*args)
        out = w.out
        for m in re.finditer(r"out\d+/(?:Home/)?(\S+) was never backed up", out):
            t = self.hist.get(m.group(1))
            on = [d for d in w.disks if t and t.decode() in w.contents(d)]
            if on:
                raise Wrong("restore: %s was never backed up, it says, and is on %s" % (m.group(1), on))
        for m in re.finditer(r"holds the BRODALF folder of|is \"[^\"]+\" again, as it was before", out):
            # The restore had an older folder count again by itself.
            for disk in [d for d in self.older if w.disks[d].at]:
                names = [n for n in w.drives() if n not in self.drive]
                self.back(disk, names[0] if names else self.older[disk])
            break
        shutil.rmtree(w.p("out%d" % w.n_out), ignore_errors=True)
        return got

    def look_around(self):
        r, w = self.r, self.w
        k = r.random()
        if k < 0.35:
            self.restore(*r.choice([(), ("--deleted",)]))
        elif k < 0.6 and w.plugged():
            w.cli("check", w.db, w.top(r.choice(w.plugged()).name))
        else:
            for c in ("status", "drives", "deleted"):
                w.cli(c, w.db)

    def start(self):
        w, r = self.w, self.r
        for _ in range(r.randint(4, 7)):
            w.write("d%d/f%d.txt" % (r.randint(0, 2), w.n + 1), w.text())
        w.cli("new", w.db, w.p("PC/Home"), code=0)
        if w.kind != "plain":
            w.cli("passphrase", w.db, code=0)
        w.cli("scan", w.db, code=0)
        self.scanned()
        self.only(self.add_disk())
        disk = w.plugged()[0].name
        os.makedirs(self.at(disk), exist_ok=True)
        w.cli("drive", w.db, self.at(disk), "Red", *self.flags(), code=0)
        self.drive["Red"] = disk
        self.backup()

    def run(self):
        r, w = self.r, self.w
        self.start()
        self.check()
        acts, weights = zip((self.life, 6), (self.turn, 7), (self.new_disk, 5), (self.wipe, 4), (self.look_around, 3))
        for _ in range(r.randint(9, 16)):
            act = r.choices(acts, weights)[0]
            w.say("#", act.__name__)
            act()
            self.check()
        # The drawer, disk by disk.
        w.say("# ======== every disk again")
        pc = w.pc()
        for disk in sorted(w.disks):
            for d in list(w.plugged()):
                w.unplug(d.name)
            if not w.ids(disk):
                continue
            w.plug(disk, "D" if self.folder else r.choice("DE"))
            self.check()
            self.count_again()
            self.checked()
            self.check()
            on = {t.encode() for t in w.contents(disk)}
            got = self.restore()
            gone = self.restore("--deleted")
            for p, t in self.hist.items():
                if t in on and (got if p in pc else gone).get(p) != t:
                    raise Wrong("%s has %s as it was last, and it does not come back" % (disk, p))
        self.w.say(self.n)


def main():
    bad, n = 0, {"asked": 0, "wrong": 0, "back": 0}
    for seed in SEEDS:
        s = Story(seed)
        wrong = 0
        try:
            s.run()
        except Wrong as e:
            wrong = 1
            s.w.say("WRONG:", e)
            s.w.say("drives:", s.drive, "older:", s.older, "wiped:", {k: v[0] for k, v in s.wiped.items()})
            print("story %d (%s, %s): %s" % (seed, s.w.kind, s.like, str(e)[:700]), flush=True)
        except Exception:
            wrong = 1
            print("story %d: the test itself: %s" % (seed, traceback.format_exc()), flush=True)
        s.w.log.close()
        bad += wrong
        for k in n:
            n[k] += s.n[k]
        if "--keep" not in sys.argv and not wrong:
            shutil.rmtree(s.w.t, ignore_errors=True)
    print("%d stories, %d wrong; asked %d times, answered wrong %d, an older folder counted again %d" % (len(SEEDS), bad, n["asked"], n["wrong"], n["back"]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
