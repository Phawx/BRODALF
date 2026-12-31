#!/usr/bin/env python3
"""Random stories of ordinary use with disks that look alike: with serial numbers of
their own, with one number of their dock, with none; written from one image, so that
their partition tables (and volumes) have the same ID, or not; set up as drives, taken
for films, formatted in Explorer, partitioned anew, emptied, and used for something
else. Asked whether a disk is a drive of theirs, wiped, the person answers right, wrong
or not at all: a new drive, that drive wiped, not for backups.

What the program says is held against the bytes on all disks, whatever was answered:

 - no file has more copies than there are disks that have it;
 - no drive whose copies are on its disk is called wiped, and nothing on a disk that is
   plugged in is said to be gone, or never backed up;
 - once every real drive was plugged in, nothing is in doubt any more, also with the
   disks for films plugged in again.

Run as  r17_g1_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]"""
import os
import random
import re
import shutil
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r16_f1_stories as f1  # noqa: E402
from r13_c1_world import Wrong  # noqa: E402

CLI, WORK, SEEDS = f1.CLI, f1.WORK, f1.SEEDS
UNSURE = ("maybe_wiped", "plug_in_once")
GONE = re.compile(r"no good copy left|never backed up|on no drive|no drive holds|nothing comes back|are gone|is gone|drive-lost", re.I)


class Story(f1.Story):
    def __init__(self, seed):
        super().__init__(seed)
        r = self.r = random.Random(seed * 7919 + 5)
        self.w.kind = "plain" if r.random() < 0.85 else "sealed"
        self.like = r.choice(["dock", "bare", "own", "own", "mixed"])
        # One image on every disk: the same partition table's ID, or the volume's too. In a
        # dock that is a formatted drive to the letter (cases.dock_and_image).
        self.image = "" if self.like == "dock" else r.choice(["", "table", "table", "all" if self.like == "own" else "table"])
        self.films = set()
        self.n["films"] = self.n["unsure"] = 0

    def ghost(self, content):
        """There are none: a copy counts only if it is there, whatever was answered."""

    def add_disk(self):
        r, i = self.r, len(self.w.disks)
        like = self.like if self.like != "mixed" else r.choice(["bare", "own", "dock"])
        kw = {"dock": {"serial": "0123456789AB", "model": "Dock"}, "bare": {"serial": "", "model": "Portable"},
              "own": {"serial": "4C5300%03d" % (100 + i), "model": "Portable"}}[like]
        d = self.w.disk("disk%d" % i, size=1000 if r.random() < 0.9 else 2000, **kw)
        if self.image and like != "dock":
            self.w.volumes[d.name] = ("VIMAGE" if self.image == "all" else "Vfirst%d" % i, "TIMAGE")
        return d.name

    def add_films(self):
        """A disk for films, plugged in beside or in the dock."""
        w = self.w
        name = self.add_disk()
        with open(os.path.join(w.top(name), "film%d.mkv" % len(self.films)), "w") as f:
            f.write("a film %s" % name)
        self.films.add(name)
        return name

    def empty_disk(self, name):
        return super().empty_disk(name) and name not in self.films

    def new_disk(self):
        if len(self.w.disks) >= 7:
            return
        if len(self.films) < 2 and self.r.random() < 0.45:
            self.only(self.add_films())
            self.settle()
        else:
            super().new_disk()

    def wipe(self):
        super().wipe()
        # Used for something else from now on, at times.
        for d in list(self.wiped):
            if d not in self.films and not self.w.disks[d].at and self.r.random() < 0.3:
                self.films.add(d)
                with open(os.path.join(self.w.top(d), "other.txt"), "w") as f:
                    f.write("something else")

    def settle(self):
        super().settle()
        for d in list(self.w.plugged()):
            if d.name in self.films and self.r.random() < 0.7:
                self.not_for_backups(d.name)

    def not_for_backups(self, disk):
        """Right for films; the odd wrong one says that it is a drive."""
        w, r = self.w, self.r
        self.n["films"] += 1
        away = [n for n, d in self.drive.items() if not d or not w.disks[d].at]
        if away and r.random() > max(self.right, 0.6):
            self.n["wrong"] += 1
            say = r.choice(away)
            root = self.at(disk)
            os.makedirs(root, exist_ok=True)
            w.cli("drive", w.db, root, "--wiped", say, "--yes")
            if w.code:
                return
            if self.drive[say]:
                self.older[self.drive[say]] = say
            self.drive[say] = disk
            self.films.discard(disk)
            self.wiped.pop(disk, None)
            w.look()
            self.backup()
            return
        w.cli("drive", w.db, w.top(disk), "--not-for-backups", code=0)
        w.cli("need", w.db)
        if "the disk at mnt/%s" % w.disks[disk].at in w.out:
            raise Wrong("%s is not for backups, and it is asked about again" % disk)

    # ---- what is said, against what is there

    def said_gone(self):
        """What is on a disk that is plugged in, or in the drawer as the program knows it."""
        w = self.w
        w.cli("deleted", w.db)
        text = w.out
        pc = w.pc()
        safe = {d for d in self.drive.values() if d and w.ids(d)}  # not where another disk was said to be that drive
        here = {t for d in w.plugged() if d.name in safe for t in w.contents(d.name)}
        for p, t in self.hist.items():
            if p in pc:
                continue
            m = re.search(r"\* (?:Home/)?%s .*" % re.escape(p), text)
            if m and GONE.search(m.group(0)) and any(t.decode() in w.contents(d) for d in safe) and t in getattr(self, "recorded", {}).get(p, ()):
                raise Wrong("deleted: %s is on a drive, and it says: %s" % (p, m.group(0)))
            if m and GONE.search(m.group(0)) and t.decode() in here:
                raise Wrong("deleted: %s is on a drive plugged in, and it says: %s" % (p, m.group(0)))

    def check(self):
        super().check()
        w = self.w
        text = " ".join(w.out.split())
        for name, d in w.drives().items():
            self.n["unsure"] += d["uncounted_why"] in UNSURE
            if d["uncounted_why"] in UNSURE and re.search(r"\"?%s\"? (looks wiped|was wiped)" % name, text):
                raise Wrong("%s is not sure to be wiped, and said to be" % name)
            if d["uncounted_why"] in UNSURE and "set up another drive" in text and "plug" not in text.split("set up another drive")[0].lower():
                raise Wrong("another drive is asked for before %s is to be plugged in" % name)
            if d["uncounted_why"] == "plug_in_once" and re.search(r"drive-lost \S+ %s" % name, text):
                raise Wrong("%s is to be marked lost" % name)
        self.said_gone()

    def settled(self, what):
        """Every real drive was plugged in: nothing of one whose copies are there is in doubt."""
        w = self.w
        for name, d in w.drives().items():
            disk = self.drive.get(name)
            if disk and disk not in self.older and w.ids(disk) and d["uncounted_why"] in UNSURE:
                raise Wrong("%s: %s is in doubt still (%s), and was there since" % (what, name, d["uncounted_why"]))

    def finish(self):
        """Each disk again, then once more, films and all."""
        w = self.w
        w.say("# ======== every disk again")
        pc = w.pc()
        for turn in (1, 2):
            for disk in sorted(w.disks):
                for d in list(w.plugged()):
                    w.unplug(d.name)
                w.plug(disk, "D")
                self.check()
                if w.ids(disk):
                    self.count_again()
                    self.check()
                    on = {t.encode() for t in w.contents(disk)}
                    got = self.restore()
                    gone = self.restore("--deleted")
                    for p, t in self.hist.items():
                        if t in on and (got if p in pc else gone).get(p) != t:
                            raise Wrong("%s has %s as it was last, and it does not come back" % (disk, p))
                elif turn == 1 and disk in self.films:
                    w.cli("drive", w.db, w.top(disk), "--not-for-backups", code=0)
                if turn == 2:
                    # A disk that was a drive and has nothing now may be it.
                    if not (disk in self.wiped or self.empty_disk(disk)):
                        self.settled("with %s" % disk)
            if turn == 1:
                for disk in sorted(w.disks):  # those with a disk met after they were there
                    if w.ids(disk):
                        for d in list(w.plugged()):
                            w.unplug(d.name)
                        w.plug(disk, "D")
                        w.cli("need", w.db)
                self.settled("each drive was there")

    def run(self):
        r, w = self.r, self.w
        self.start()
        self.check()
        acts, weights = zip((self.life, 6), (self.turn, 7), (self.new_disk, 6), (self.wipe, 4), (self.look_around, 3))
        for _ in range(r.randint(8, 14)):
            act = r.choices(acts, weights)[0]
            w.say("#", act.__name__)
            act()
            self.check()
        self.finish()
        w.say(self.n)


def main():
    bad, n = 0, {}
    for seed in SEEDS:
        s = Story(seed)
        wrong = 0
        try:
            s.run()
        except Wrong as e:
            wrong = 1
            s.w.say("WRONG:", e)
            s.w.say("drives:", s.drive, "older:", s.older, "wiped:", {k: v[0] for k, v in s.wiped.items()}, "films:", s.films)
            print("story %d (%s, %s, image %r): %s" % (seed, s.w.kind, s.like, s.image, str(e)[:700]), flush=True)
        except Exception:
            wrong = 1
            print("story %d: the test itself: %s" % (seed, traceback.format_exc()), flush=True)
        s.w.log.close()
        bad += wrong
        for k in s.n:
            n[k] = n.get(k, 0) + s.n[k]
        if "--keep" not in sys.argv and not wrong:
            shutil.rmtree(s.w.t, ignore_errors=True)
    print("%d stories, %d wrong; %s" % (len(SEEDS), bad, n))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
