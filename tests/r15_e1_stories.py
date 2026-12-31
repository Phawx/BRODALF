#!/usr/bin/env python3
"""Random months of a person who backs up by hand now and then, with 2 or 3 drives.

Half of the stories (life) hold no attack at all: letters edited, photos added, sorted and thrown away, a drive in the
drawer for weeks, big jobs of their own that they answer for or take back, deleted files kept in mind or forgotten,
restores to look at. In them each warning, each question and each exit code other than 0 is counted (--count), and there
is no word of an attack but for the big jobs themselves.

In the other half (attack) made-up files are written over with random bytes once or twice, in place or under new names,
in one go or in waves of which backups took some, and put right: by a restore, by hand, in steps, with work in
between, with the junk cleared away or left, on a new PC. Then:
 - while a file is still as the attack left it, no scan says that the change is undone;
 - --before-change brings every file that a drive holds, or names it and ends with 2;
 - once all is put right, nothing speaks of an attack any more, and backups and restores go on as in the other half.
In both, a restore gives each file as it is, and one to a date what was there then, or says how many were forgotten since.

Run as  r15_e1_stories.py <brodalf-cli-hw> <empty work folder> [life|attack] [seed or from-to]... [--count] [--keep] [-v]
"""
import os
import re
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r9_x3_world import DAY, PC, Wrong, contents, tree  # noqa: E402

ARGS = [a for a in sys.argv[1:] if not a.startswith("-")]
KEEP, LOUD, COUNT = "--keep" in sys.argv, "-v" in sys.argv, "--count" in sys.argv
CLI, WORK = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
KINDS = ("txt", "jpg", "docx", "pdf", "mp3", "png", "csv", "xlsx")
CRY = re.compile(r"WARNING|ransomware|change of many files|many files changed|smaller burst|look encrypted|looks encrypted")
OVER = re.compile(r"^The change of many files at once is undone.*|^ *\S.*in the days of the change of many files, which is undone.*", re.M)
JUNK = re.compile(r"^\d+ files? that came with a change of many files.*\n?(?:lost with them)?", re.M)


class Person:
    def __init__(self, seed, attacked):
        self.pc = pc = PC(CLI, WORK, "%s%d" % ("a" if attacked else "l", seed), seed=seed)
        self.r, self.attacked = pc.r, attacked
        self.drives = ["Red", "Blue"]
        pc.clock = -500 * DAY
        self.n = self.r.choice((24, 60, 60, 110))
        for i in range(self.n):
            self.new()
        pc.begin()
        if self.r.random() < .4:
            self.third()
        self.shots, self.forgot = [], []    # what was there at each scan; files forgotten, with the days they were there
        self.first = {}
        self.warned = self.codes = self.asked = 0
        self.known = None                   # what all drives plugged in at the last backup had
        self.taken = {}                     # path -> contents that some drive had last
        self.attacks = 0

    def third(self):
        pc = self.pc
        os.makedirs(pc.p("Green"))
        pc.at["Green"] = pc.p("Green")
        pc.env["BRODALF_TEST_VOLUMES"] = ";".join(pc.at.values())
        pc.env["BRODALF_TEST_HW"] += ";%s=WD|Green|1000000000000|VGreen|sGreen|iGreen" % pc.p("Green")
        pc.run("drive", pc.db, pc.at["Green"], "Green", "--new")
        self.drives.append("Green")

    # ---- what a person does ----------------------------------------------------------
    def names(self):
        return sorted(p for p in tree(self.pc.docs) if not p.endswith(self.junk_ends()))

    def junk_ends(self):
        return (".zqx",)

    def new(self):
        r = self.r
        top = r.choice(("Letters", "Photos/2024", "Photos/2025", "Work/Tax", "Work", "Music"))
        ext = {"L": "docx", "P": "jpg", "M": "mp3"}.get(top[0]) or r.choice(KINDS)
        if r.random() < .3:
            ext = r.choice(KINDS)
        name = "%s/%s %d.%s" % (top, r.choice(("letter", "IMG", "bill", "notes", "plan")), r.randrange(10 ** 5), ext)
        self.pc.write(name, contents(r, ext))
        return name

    def edit(self, n, among=None):
        names = among or self.names()
        for p in self.r.sample(names, min(n, len(names))):
            self.pc.write(p, contents(self.r, p.rsplit(".", 1)[1]))

    def work(self):
        """A week or a month of it."""
        r, pc = self.r, self.pc
        self.edit(r.randint(0, 4))
        for _ in range(r.randint(0, 4)):
            self.new()
        names = self.names()
        if r.random() < .3:
            for p in r.sample(names, r.randint(1, 3)):
                os.remove(os.path.join(pc.docs, p))
        if r.random() < .2:
            p = r.choice(self.names())
            to = os.path.join(os.path.dirname(p), "moved %d" % r.randrange(1000), os.path.basename(p))
            os.makedirs(os.path.dirname(os.path.join(pc.docs, to)))
            os.rename(os.path.join(pc.docs, p), os.path.join(pc.docs, to))
        if r.random() < .15:  # a stick in the drawer comes back, another goes there
            off = [d for d in self.drives if not os.path.isdir(pc.at[d])]
            if off:
                pc.back(off[0])
            elif len(self.drives) > 1:
                pc.away(r.choice(self.drives))

    def big_job(self):
        """All photos tagged anew, a folder cleared out, everything saved in a new version: theirs."""
        r, pc = self.r, self.pc
        self.backup()  # else what they did in the days before is mixed with it: as many files as the job itself, in a small collection
        was, names = tree(pc.docs), self.names()
        how = r.choice(("tags", "clear", "convert"))
        some = [p for p in names if p.startswith(("Photos", "Letters"))] or names
        for p in some:
            if how == "clear":
                os.remove(os.path.join(pc.docs, p))
            elif how == "tags":
                pc.write(p, contents(r, p.rsplit(".", 1)[1]))
            else:
                pc.write(p.rsplit(".", 1)[0] + ".pdf", contents(r, "pdf"))
                if not p.endswith(".pdf"):
                    os.remove(os.path.join(pc.docs, p))
        said = self.scan(big=True)
        if r.random() < .4:  # it was a mistake: all back as it was
            for p in set(tree(pc.docs)) - set(was):
                os.remove(os.path.join(pc.docs, p))
            for p, b in was.items():
                if tree(pc.docs).get(p) != b:
                    pc.write(p, b)
            pc.days(1)
            self.scan()
            self.backup()
        else:
            self.backup(mine=True)
        return said

    # ---- what they see ----------------------------------------------------------------
    def see(self, *a, ok=(0,), quiet=True, back=()):
        """A command as the person types it: what is not as on an ordinary day is counted."""
        full = said = self.pc.run(*a, ok=None)
        said = JUNK.sub("", said)
        said = OVER.sub("", said).replace("nothing in it looks encrypted", "")
        cries = [x for x in CRY.findall(said) if x]
        if self.pc.code or cries:
            self.codes += self.pc.code != 0
            self.warned += bool(cries)
            if LOUD:
                print("   ", self.pc.log[-1][:1500])
        if quiet and not COUNT:
            if cries:
                raise Wrong("no word of an attack is due from %s: %s" % (a[0], cries[:3]))
            if self.pc.code not in ok:
                raise Wrong("exit %d of %s" % (self.pc.code, " ".join(map(str, a))))
        return full

    def shoot(self):
        self.shots.append((time.time() + self.pc.clock + 30, tree(self.pc.docs)))

    def scan(self, big=False, quiet=True):
        said = self.see("scan", self.pc.db, quiet=quiet and not big)
        self.shoot()
        if re.search(r"keep (?:it|them) \(deleted-ack\)", said):
            self.asked += 1
            how = self.r.random()
            if how < .3:
                self.pc.run("deleted-ack", self.pc.db, "--all")
            elif how < .5 and not self.attacked:
                last = self.shots[-1]
                now = set(last[1])
                n = self.pc.run("deleted-forget", self.pc.db, "--all", "--yes", ok=None)
                self.forgot.append((time.time() + self.pc.clock, now))
                assert n
        return said

    def plugged(self):
        return [d for d in self.drives if os.path.isdir(self.pc.at[d])]

    def backup(self, mine=False, quiet=True):
        said = self.see("backup", self.pc.db, "--plugged", "--scan", quiet=quiet and not mine)
        self.shoot()
        if self.pc.code == 5 or (mine and self.pc.code):
            self.asked += 1
            said = self.see("backup", self.pc.db, "--plugged", "--accept-changes", quiet=False)
            if self.pc.code:
                raise Wrong("the backup is refused after their word")
        if not self.pc.code:
            self.taken.update(tree(self.pc.docs))
        return said

    def look(self):
        """A restore into another folder, and one to an earlier day."""
        self.pc.n_out += 1
        to = self.pc.p("out%d" % self.pc.n_out)
        said = self.see("restore", self.pc.db, to)
        got = tree(to)
        shutil.rmtree(to, ignore_errors=True)
        now = tree(self.pc.docs)
        bad = [p for p in set(now) | set(got) if now.get(p) != got.get(p)]
        if bad and not COUNT and len(self.plugged()) == len(self.drives):
            raise Wrong("a restore of everything: %d files are not as they are here: %s" % (len(bad), bad[:4]))
        if self.attacked or len(self.shots) < 4 or len(self.plugged()) < len(self.drives):
            return said
        at, then = self.r.choice(self.shots[:-1])
        later = [a for a, _ in self.shots if a > at]
        if later and later[0] - at < 3600:
            return said
        lost = {p for when, there in self.forgot if when > at for p in then if p not in there}
        to += "b"
        said = self.pc.run("restore", self.pc.db, to, "--before", time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(at)), ok=None)
        got = tree(to)
        shutil.rmtree(to, ignore_errors=True)
        less = [p for p in then if p not in got]
        if less and not COUNT:
            n = re.search(r"not in it: (\d+) files? w\w+ there then", said)
            never = re.search(r"(\d+) never backed up as", said)
            total = (int(n.group(1)) if n else 0) + int(never.group(1) if never else 0)
            if self.pc.code != 2 or total < len(less):
                raise Wrong("a restore to an earlier day lacks %d files of %d, and speaks of %d (exit %d): %s" % (len(less), len(then), total, self.pc.code, less[:3]))
        if not less and "forgotten since" in said and not lost and not COUNT:
            raise Wrong("files said to be forgotten, and none is missing")
        return said

    # ---- the attack --------------------------------------------------------------------
    def attack(self):
        r, pc = self.r, self.pc
        good = tree(pc.docs)
        self.attacks += 1
        names = sorted(good)
        r.shuffle(names)
        hit = names[:max(4, int(len(names) * r.choice((.3, .5, .9, 1))))]
        way = r.choice(("inplace", "name", "name", "random"))
        waves = r.choice((1, 1, 1, 3))
        for w in range(waves):
            for p in hit[w::waves]:
                data = pc.r.randbytes(len(good[p]) + 40)
                if way == "inplace":
                    pc.write(p, data)
                else:
                    os.remove(os.path.join(pc.docs, p))
                    pc.write((p if way == "name" else os.path.join(os.path.dirname(p), pc.r.randbytes(8).hex())) + ".zqx", data)
            if w < waves - 1:
                self.see("backup", pc.db, "--plugged", "--scan", quiet=False)
                pc.days(1)
        said = self.see("scan", pc.db, quiet=False)
        waits = "WARNING" in said
        self.see("backup", pc.db, "--plugged", quiet=False)
        taken_in = pc.code == 0
        if pc.code == 5 and r.random() < .15:  # the wrong button
            self.see("backup", pc.db, "--plugged", "--accept-changes", quiet=False)
            taken_in, waits = True, False
        off = [d for d in self.drives if d not in self.plugged()]
        for d in off:
            pc.back(d)
        got, said = pc.restored("--before-change", ok=(0, 2))
        bad = [p for p in good if got.get(p) != good[p]]
        for p in bad:
            if not any(shot.get(p) == good[p] for _, shot in self.shots):
                continue  # their work of the last days, which no scan has seen: nobody knows of it
            if os.path.basename(p) not in said and not (pc.code == 2 and self.taken.get(p) != good[p]):
                raise Wrong("--before-change: %s is not as before, and is not named (exit %d)" % (p, pc.code))
        if bad and pc.code != 2 and any(self.taken.get(p) == good[p] for p in bad):
            raise Wrong("--before-change ends with %d, and lacks %s" % (pc.code, bad[:3]))
        extra = [p for p in got if p.endswith(".zqx")]
        if extra and pc.code != 2:
            raise Wrong("--before-change brings what the attack left: %s" % extra[:3])
        self.put_right(good, hit, waits, off)
        return taken_in

    def put_right(self, good, hit, waits, off):
        r, pc = self.r, self.pc
        steps = r.choice((1, 1, 2, 3))
        for s in range(steps):
            for p in hit[s::steps]:
                pc.write(p, good[p])
            if s < steps - 1:
                if r.random() < .5:
                    self.edit(2, [p for p in good if p not in hit] or None)
                pc.days(1)
                said = self.see("scan", pc.db, quiet=False)
                if OVER.search(said):
                    raise Wrong("%d of %d files put right, and the change is said to be undone" % (len(hit) * (s + 1) // steps, len(hit)))
        # Left lying, they are files like others: then they were seen to come as others went, and never before under those names.
        clear = r.random() < .8 or self.attacks > 1 or not waits
        for p in tree(pc.docs):
            if clear and p.endswith(".zqx"):
                os.remove(os.path.join(pc.docs, p))
        if r.random() < .4:
            self.edit(3)
        pc.days(1)
        said = self.see("scan", pc.db, quiet=clear)
        if waits and not OVER.search(said):
            raise Wrong("all is put right, and the alarm goes on")
        for d in off:
            if r.random() < .5:
                pc.away(d)
        if not clear:
            self.backup(quiet=False)
            for p in tree(pc.docs):
                if p.endswith(".zqx"):
                    os.remove(os.path.join(pc.docs, p))
            pc.days(9)
        self.backup()
        if r.random() < .25:
            here = tree(pc.docs)
            for d in self.drives:
                if d not in self.plugged():
                    pc.back(d)
            self.backup()
            pc.lose_pc()
            pc.run("recover", pc.at["Red"], pc.db, ok=None)
            os.makedirs(pc.docs, exist_ok=True)
            for p, b in here.items():
                pc.write(p, b)
            self.see("scan", pc.db, quiet=False)
            self.backup(quiet=False)

    def live(self):
        r, pc = self.r, self.pc
        self.backup()
        weeks = r.randint(5, 9)
        at = set(r.sample(range(1, weeks), r.choice((1, 1, 2)))) if self.attacked else set()
        job = {r.randrange(weeks)} if r.random() < .5 else set()
        for w in range(weeks):
            pc.days(r.choice((3, 7, 14, 30, 30)))
            self.work()
            if w in job:
                self.big_job()
                pc.days(8)
            if r.random() < .3:
                self.scan()
                pc.days(1)
            self.backup()
            if w in at:
                pc.days(r.choice((1, 4, 10)))
                if r.random() < .5:
                    self.edit(2)
                self.attack()
            for cmd in ("status", "need", "changed"):
                if r.random() < .3:
                    self.see(cmd, pc.db, ok=(0, 2) if cmd == "need" else (0,))
            if r.random() < .5:
                self.look()
        for d in self.drives:
            if d not in self.plugged():
                pc.back(d)
        self.backup()
        self.look()


def main():
    kinds = [a for a in ARGS[2:] if a in ("life", "attack")] or ["life", "attack"]
    seeds = []
    for a in ARGS[2:]:
        if a not in kinds:
            lo, _, hi = a.partition("-")
            seeds += range(int(lo), int(hi or lo) + 1)
    bad, sums = 0, [0, 0, 0]
    os.makedirs(WORK, exist_ok=True)
    for kind in kinds:
        for seed in seeds or range(1, 7):
            p = Person(seed, kind == "attack")
            try:
                p.live()
            except Wrong as e:
                bad += 1
                print("FAIL %s %d: %s" % (kind, seed, e), flush=True)
                if LOUD:
                    print("\n".join(p.pc.log[-3:])[:6000])
                if KEEP:
                    with open(p.pc.p("transcript.txt"), "w") as f:
                        f.write("\n".join(p.pc.log))
                    continue
            sums = [a + b for a, b in zip(sums, (p.warned, p.codes, p.asked))]
            shutil.rmtree(p.pc.t, ignore_errors=True)
        if COUNT:
            print("%s: %d answers with a warning, %d exit codes other than 0, %d questions" % (kind, *sums))
            sums = [0, 0, 0]
    print("%d stories, %d wrong" % (len(kinds) * len(seeds or range(6)), bad))
    return bad != 0


sys.exit(main())
