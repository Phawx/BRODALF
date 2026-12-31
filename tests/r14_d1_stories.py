#!/usr/bin/env python3
"""Random stories of a person who gives disks away on BRODALF's word: two PCs that
use one set of drives in turn, a PC lost and recovered from any disk, old or new,
drives copied whole to other disks and used on from there, an old drive's files
copied onto one in use (skipping what is there, or replacing it), spare copies in
a drawer. The program's advice is followed (need), and a disk is erased exactly when
it says that nothing is lost with it.

After every step two things it may say are held against the bytes on all disks:

 - "what is on it is on your drives too" (nothing_lost_with_it): all that is on the
   disk is on a disk that is one of the drives;
 - "no good copy left" (no_good_copy_left): no disk that is known has it.

A disk that something was done to where this PC could not see it, with nothing to
tell of it, is taken as it was when it was plugged in here last. A database that
was recovered, or that took in what another PC did, is told: then the bytes count.
And what is on a disk that is plugged in comes back.

Run as  r14_d1_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]"""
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
SEEDS = range(NUMS[0], NUMS[1]) if len(NUMS) > 1 else range(12)


class Two(CloneWorld):
    """The PC that is on now has its files in PC/Home and its database in db; those of
    the other one are away."""
    def __init__(self, *a):
        self.who, self.snap = "desk", {"desk": {}, "lap": {}}
        super().__init__(*a)

    def look(self):
        super().look()
        for d in self.plugged():
            self.snap[self.who][d.name] = self.contents(d.name)

    def switch(self):
        for d in list(self.plugged()):
            self.unplug(d.name)
        other = "lap" if self.who == "desk" else "desk"
        self.say("# ======== the other PC:", other)
        os.rename(self.p("PC"), self.p(self.who))
        if os.path.isdir(self.p(other)):
            os.rename(self.p(other), self.p("PC"))
        else:
            os.makedirs(self.p("PC/Home"))
        self.who, self.db = other, self.p("db", other + ".brodalf")

    def forget_seen(self):
        """This PC knows now that others used the disks, or knows nothing of them."""
        up = [d.name for d in self.plugged()]
        self.snap[self.who] = {k: v for k, v in self.snap[self.who].items() if k in up}

    def has(self, disk, truth=False):
        """What is on a disk, as far as this PC can be expected to know."""
        now = self.contents(disk)
        return set(now) if truth or disk not in self.snap[self.who] else set(self.snap[self.who][disk])


class Story:
    def __init__(self, seed):
        self.seed, self.r = seed, random.Random(seed)
        self.w = Two(CLI, os.path.join(WORK, "s%d" % seed), self.r.choice(["plain"] * 4 + ["sealed", "hidden"]))
        self.erased = 0
        self.said = {"clear": 0, "gone": 0}

    # ---- the PC and the disks

    def add_disk(self, letter=None):
        i = len(self.w.disks)
        return self.w.disk("disk%d" % i, letter, serial="S-%d-%04d" % (i, 1000 + 7 * i), model="Model %d" % i, size=1000 * (i + 1)).name

    def new_file(self):
        self.w.write("d%d/f%d.txt" % (self.r.randint(0, 2), self.w.n + 1), self.w.text())

    def free(self):
        return [x for x in "ABCDEFGH" if not any(d.at == x for d in self.w.plugged())]

    def kind(self):
        return {"plain": [], "sealed": ["--encrypt"], "hidden": ["--encrypt", "--hide-names"]}[self.w.kind]

    def used(self):
        return [d for d in self.w.disks if self.w.ids(d)]

    def start(self):
        w, r = self.w, self.r
        for _ in range(r.randint(3, 6)):
            self.new_file()
        w.db = w.p("db", "desk.brodalf")
        w.cli("new", w.db, w.p("PC/Home"), code=0)
        if w.kind != "plain":
            w.cli("passphrase", w.db, code=0)
        w.cli("scan", w.db, code=0)
        w.cli("drive", w.db, w.top(self.add_disk("A")), "Red", *self.kind(), code=0)
        if r.random() < 0.5:
            w.cli("drive", w.db, w.top(self.add_disk("B")), "Blue", *self.kind(), code=0)
        w.cli("backup", w.db, "--plugged", code=0)

    # ---- what is said, against what is there

    def disk_of(self, d):
        """The disk whose numbers these are."""
        for x in self.w.disks.values():
            f = x.ident().split("|")
            if [d["model"], d["serial"]] == f[:2]:
                return x.name
        return None

    def known(self):
        """The drives as the database has them: disk: its entry; and the other disks."""
        drives, others = {}, {}
        for d in self.w.js("drives", self.w.db):
            n = self.disk_of(d["disk"])
            if n:
                drives[n] = d
            for o in d["other_disks"]:
                n = self.disk_of(o)
                if n:
                    others[n] = o
        return drives, others

    def check(self):
        w = self.w
        if not os.path.exists(w.db):
            return
        drives, others = self.known()
        mine = {n: w.has(n) for n in w.disks}
        for n, o in others.items():
            if not o["nothing_lost_with_it"]:
                continue
            self.said["clear"] += 1
            if n in drives and not drives[n]["lost"] and drives[n]["uncounted_why"] != "wiped":
                raise Wrong("drives: %s is the drive, and another disk of it that can go" % n)
            on = set().union(*[mine[d] for d in drives if not drives[d]["lost"] and d != n])
            if mine[n] - on:
                raise Wrong("ALL CLEAR of %s, and %s is on no drive" % (n, sorted(t[:12] for t in mine[n] - on)))
        for f in w.js("deleted", w.db):
            t = w.by_len.get(f["bytes"])
            if not t or not f["no_good_copy_left"]:
                continue
            self.said["gone"] += 1
            on = [n for n in mine if t in mine[n] and (n in drives or n in others)]
            if on:
                raise Wrong("GONE: %s (%s) is said to have no good copy, and is on %s" % (f["path"], t[:12], on))
        risk = {f["path"]: f["copies"] for f in w.js("at-risk", w.db, "--all")["files"]}
        for p, t in w.pc().items():
            t = t.decode()
            n = sum(x not in w.snap[w.who] or t in w.has(x) for x in drives)
            if p in risk and risk[p] > n:
                raise Wrong("at-risk: %s (%s) has %d copies, and is on %d drives" % (p, t[:12], risk[p], n))

    def words(self):
        """The same in the texts."""
        w = self.w
        any_on = {t for n in w.disks for t in w.has(n)}
        gone = [f for f in w.js("deleted", w.db) if w.by_len.get(f["bytes"]) not in any_on]
        for cmd in ("deleted", "status", "need"):
            w.cli(cmd, w.db)
            text = " ".join(w.out.split())
            if not gone and re.search("cannot be brought back|cannot bring|no good copy left|good copy of (it|them) is left", text):
                raise Wrong("%s says that something is gone, and nothing is" % cmd)

    def comes_back(self):
        """What the disks that are plugged in have of the files that are listed."""
        w = self.w
        got = {k: v.decode() for k, v in w.restored("--deleted").items()}
        # (A folder of a drive from before it was set up again is met by the restore.)
        m = re.search(r"brodalf-cli take-in \S+ (\"[^\"]+\")", w.out)
        if m:
            w.cli("take-in", w.db, m.group(1).strip('"'))
            w.forget_seen()
            got.update((k, v.decode()) for k, v in w.restored("--deleted").items())
        # (With hidden names, a folder from before its drive was set up again is no drive.)
        drives, others = self.known()
        up = {t for d in w.plugged() if d.name in drives or d.name in others for t in w.contents(d.name)}
        for f in w.js("deleted", w.db):
            t = w.by_len.get(f["bytes"])
            if t in up and got.get(f["path"]) != t:
                raise Wrong("restore --deleted: %s (%s) is on a disk that is plugged in, and does not come back" % (f["path"], t[:12]))
        for n in range(w.n_out + 1):
            shutil.rmtree(w.p("out%d" % n), ignore_errors=True)

    # ---- what happens

    def life(self):
        r, w = self.r, self.w
        for _ in range(r.randint(1, 3)):
            pc = sorted(w.pc())
            k = r.random()
            if k < 0.4 or len(pc) < 3:
                self.new_file()
            elif k < 0.7:
                w.write(r.choice(pc), w.text())
            else:
                os.remove(w.p("PC/Home", r.choice(pc)))
        w.cli("scan", w.db)
        if r.random() < 0.7:
            w.cli("backup", w.db, "--plugged", "--scan")

    def plug(self):
        w, r = self.w, self.r
        away = [d for d in w.disks.values() if not d.at]
        if w.plugged() and (r.random() < 0.6 or not away):
            w.unplug(r.choice(w.plugged()).name)
        if away and len(w.plugged()) < 3:
            w.plug(r.choice(away).name, r.choice(self.free()[:3]))
        w.cli(r.choice(["need", "drives", "status", "deleted"]), w.db)

    def clone(self):
        """A drive copied whole to another disk: a bigger one, or a spare for the drawer."""
        w, r = self.w, self.r
        if not self.used() or len(w.disks) > 5:
            return
        src, dst = r.choice(self.used()), self.add_disk()
        w.copy_disk(src, dst)
        if r.random() < 0.5 and w.disks[src].at:
            at = w.disks[src].at
            w.unplug(src)
            w.plug(dst, at)

    def merge(self):
        """The files of one disk copied onto another in the file manager."""
        w, r = self.w, self.r
        pairs = [(a, b) for a in self.used() for b in self.used() if a != b]
        if not pairs:
            return
        (a, b), skip = r.choice(pairs), r.random() < 0.6
        if not w.disks[a].at and len(w.plugged()) < 4 and r.random() < 0.5:
            w.plug(a, self.free()[0])
        w.say("# all of", a, "copied onto", b, "skipping" if skip else "replacing", "what is there")
        top = w.top(a)
        for d, _, names in os.walk(top):
            for n in names:
                rel = os.path.relpath(os.path.join(d, n), top)
                to = os.path.join(w.top(b), rel)
                if skip and os.path.exists(to):
                    continue
                os.makedirs(os.path.dirname(to), exist_ok=True)
                shutil.copy2(os.path.join(d, n), to)
        if w.disks[b].at:
            w.cli("need", w.db)

    def told(self):
        """What need says to do."""
        w = self.w
        for _ in range(3):
            w.cli("need", w.db)
            out = w.out
            flat = " ".join(out.split())
            m = re.search(r"brodalf-cli take-in \S+ (\"[^\"]+\"|\S+)", out)
            if m:
                at = m.group(1).strip('"')
                w.cli("take-in", w.db, w.p(at) if at.startswith("mnt") else at)
                w.forget_seen()
                continue
            m = re.search(r"brodalf-cli check \S+ (mnt/\w)", out)
            if m and "do not count until" in flat:
                self.check()
                w.cli("check", w.db, w.p(m.group(1)))
                continue
            m = re.search(r"drive \S+ (mnt/\w) (?:\S+ )?--wiped (\w+)", out)
            if m:
                w.cli("drive", w.db, w.p(m.group(1)), "--wiped", m.group(2), "--yes")
                w.cli("backup", w.db, "--plugged")
                continue
            if "catch-up" in out:
                w.cli("catch-up", w.db)
                w.cli("scan", w.db)
            return

    def check_drive(self):
        w = self.w
        up = [d for d in w.plugged() if w.ids(d.name)]
        if up:
            w.cli("check", w.db, w.top(self.r.choice(up).name))

    def pc_lost(self):
        """The database and the files of this PC are gone; it goes on from one disk."""
        w, r = self.w, self.r
        have = [d for d in self.used() if w.contents(d)]
        if not have:
            return
        for d in list(w.plugged()):
            w.unplug(d.name)
        w.say("# ======== the PC is lost")
        shutil.rmtree(w.p("PC"))
        os.makedirs(w.p("PC/Home"))
        if os.path.exists(w.db):
            os.remove(w.db)
        self.recover(r.choice(have))

    def recover(self, disk):
        w = self.w
        w.plug(disk, "D")
        w.snap[w.who] = {}
        for x in os.listdir(w.p("db")):
            if x.startswith(w.who):
                os.remove(w.p("db", x))
        w.cli("recover", w.p("mnt/D"), w.db)
        if not os.path.exists(w.db):
            raise Wrong("recover: exit %d: %s" % (w.code, w.out))
        w.cli("restore", w.db, w.p("PC/Home"))
        w.cli("scan", w.db)

    def other_pc(self):
        w = self.w
        have = [d for d in self.used() if w.contents(d)]
        w.switch()
        if not os.path.exists(w.db):
            if not have:
                w.switch()
                return
            self.recover(self.r.choice(have))
        elif w.disks:
            for d in self.r.sample(sorted(w.disks), min(2, len(w.disks))):
                if self.r.random() < 0.8:
                    w.plug(d, self.free()[0])
        self.told()

    def erase(self):
        """A disk is given away: it is plugged in once more, as the program says, and
        erased only if that says that nothing is lost with it."""
        w, r = self.w, self.r
        drives, others = self.known()
        others = [n for n in others if n not in drives]  # that disk is a drive, or was
        if not others:
            return
        n = r.choice(others)
        # As it says: plugged in here once more, what it knows brought in, and then the
        # drive checked with that disk unplugged.
        if r.random() < 0.7:
            if not w.disks[n].at:
                w.plug(n, self.free()[0])
            self.told()
        if w.disks[n].at:
            w.unplug(n)
        up = [d.name for d in w.plugged() if w.ids(d.name) == w.ids(n)]
        for d in up:
            w.cli("check", w.db, w.top(d))
        drives, others = self.known()
        o = others.get(n)
        if not o or not o["nothing_lost_with_it"]:
            return
        on = set().union(*[w.contents(d) for d in drives if not drives[d]["lost"] and d != n])
        rest = (set(w.contents(n)) if n not in w.snap[w.who] else w.has(n)) - on
        if rest:
            raise Wrong("LOST: %s is erased as told, with %s" % (n, sorted(t[:12] for t in rest)))
        self.erased += 1
        self.unseen(n)
        w.format(n)

    def unseen(self, n):
        """What is formatted next, where a PC cannot see it, is for that PC as it was."""
        for snap in self.w.snap.values():
            snap.setdefault(n, self.w.contents(n))

    def accident(self):
        """A disk fails, or is formatted by mistake: what only it had is gone."""
        w, r = self.w, self.r
        if len(self.used()) > 1:
            n = r.choice(self.used())
            self.unseen(n)
            w.format(n)
            self.told()

    def give_up(self):
        """A drive marked lost, and found."""
        w, r = self.w, self.r
        d = r.choice(list(w.drives().values()) or [None])
        if d and not d["lost"] and not d["connected"]:
            w.cli("drive-lost", w.db, d["label"], "lost")
            w.cli("deleted", w.db)
            w.cli("drive-found", w.db, d["label"])

    def second(self):
        """A disk with nothing on it becomes a drive."""
        w, r = self.w, self.r
        names = {d["label"] for d in w.js("drives", w.db)}
        if len(names) > 3 or len(self.free()) < 6:
            return
        empty = [d for d in w.disks if not self.used().count(d)]
        n = r.choice(empty) if empty and r.random() < 0.7 else self.add_disk() if len(w.disks) < 6 else None
        if not n:
            return
        if not w.disks[n].at:
            w.plug(n, self.free()[0])
        name = [x for x in ("Blue", "Green", "Black", "White") if x not in names][0]
        w.cli("drive", w.db, w.top(n), name, "--new", *self.kind())
        w.cli("backup", w.db, "--plugged")

    def run(self):
        r, w = self.r, self.w
        self.start()
        self.check()
        steps = [(self.life, 6), (self.plug, 6), (self.clone, 3), (self.merge, 1.5), (self.told, 5), (self.check_drive, 2), (self.pc_lost, 1), (self.other_pc, 2), (self.erase, 3),
                 (self.give_up, 0.3), (self.accident, 0.7), (self.second, 0.7)]
        acts, weights = zip(*steps)
        for _ in range(r.randint(10, 20)):
            act = r.choices(acts, weights)[0]
            w.say("#", act.__name__)
            act()
            self.check()
            if r.random() < 0.3:
                self.words()
        for d in sorted(self.used()):
            for x in list(w.plugged()):
                w.unplug(x.name)
            w.plug(d, "E")
            self.told()
            self.check()
            self.comes_back()


def main():
    bad = clear = gone = erased = 0
    for seed in SEEDS:
        s = Story(seed)
        wrong = 0
        try:
            s.run()
        except Wrong as e:
            wrong = 1
            s.w.say("WRONG:", e)
            for d in s.w.js("drives", s.w.db) if os.path.exists(s.w.db) else ():
                s.w.say(d["label"], "at", d["last_seen_at"], d["connected"], d["uncounted_why"], "on", d["disk"], d["other_disks"])
            s.w.say({n: sorted(t[:12] for t in s.w.contents(n)) for n in s.w.disks})
            print("story %d (%s): %s" % (seed, s.w.kind, str(e)[:700]), flush=True)
        except Exception:
            wrong = 1
            print("story %d: the test itself: %s" % (seed, traceback.format_exc()), flush=True)
        s.w.log.close()
        bad += wrong
        clear, gone, erased = clear + s.said["clear"], gone + s.said["gone"], erased + s.erased
        if "--keep" not in sys.argv and not wrong:
            shutil.rmtree(s.w.t, ignore_errors=True)
    print("%d stories, %d wrong; all clear said %d times, gone %d, disks erased %d" % (len(SEEDS), bad, clear, gone, erased))
    return 1 if bad else 0


sys.exit(main())
