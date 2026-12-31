#!/usr/bin/env python3
"""Random lives with attacks that make it hard, and what each restore says held against what is true.

An attack names files in two ways with one ending, comes back after it was put right, renames the folder
too, hits photos that have a twin elsewhere, files that a scan has seen and no backup has, or a file that the
person copies as it runs. A drive is in a drawer, or lost. The person edits, deletes, and does a big job of
their own that is asked about and answered, with a few files in it that they encrypted (made-up files all;
an attack is random bytes written over them).

After each look, for the plain restore and for every command that it offers:
 - each file that the person has is in the restore as they had it last, or as it was before the attack, or it is
   named, and the restore ends with 2; the same for one that is gone since while a drive holds it;
 - nothing encrypted by an attack, and nothing that went, is called the person's own work;
 - "as they were before" counts files that are there so, "not here yet" those that wait, "never backed up"
   those of which no drive has the contents;
 - what is said of the drives is true of the copies on them, and an undo is offered only where one has a file;
 - a job that the person answered for is in every restore that is offered without its date, as they left it.

Run as  r14_d2_stories.py <brodalf-cli-hw> <empty work folder> [seed or from-to]... [--keep] [-v]
"""
import os
import random
import re
import shlex
import shutil
import sys

from r9_x3_world import PC, Wrong, contents, tree

ARGS = [a for a in sys.argv[1:] if not a.startswith("-")]
KEEP, LOUD = "--keep" in sys.argv, "-v" in sys.argv
CLI, WORK = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
TYPES = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv", "xlsx")
WAY = re.compile(r"^\s*brodalf-cli restore \S+ <[^>]*>((?: --(?:before-change|changed|before \"[^\"]*\"))+)\s*$", re.M)


class Life:
    def __init__(self, seed):
        self.pc = PC(CLI, WORK, "d%d" % seed, seed=seed)
        self.r = random.Random("r14_d2 %d" % seed)
        self.story, self.n = [], 0
        self.good = {}      # what the person has, or had until something encrypted it
        self.hit = {}       # the files that were: path -> where what is left of it lies
        self.spoiled = set()
        self.junk = set()   # of those what the person threw away: --changed puts back all that went since a drive had it
        self.went = {}      # deleted by the person since the first attack
        self.theirs = set()
        self.job = {}       # the big job that they answered for: path -> contents
        self.lost = set()
        self.unsure = set() # paths of which it cannot be told
        self.attacks = 0
        self.copied = set()

    # ---- the person ---------------------------------------------------------------
    def new(self, rel):
        self.pc.write(rel, contents(self.pc.r, rel.rsplit(".", 1)[1], int(self.r.choice((900, 1500, 4000, 9000)) * self.r.uniform(.8, 1.3))))
        self.good[rel] = self.now(rel)
        self.hit.pop(rel, None)  # a new file of theirs under that name
        if rel in self.job:
            self.job[rel] = self.good[rel]

    def now(self, rel):
        with open(os.path.join(self.pc.docs, rel), "rb") as f:
            return f.read()

    def remove(self, rel):
        os.remove(os.path.join(self.pc.docs, rel))

    def whole(self, *ends):
        out = [p for p in sorted(self.good) if p not in self.hit and (not ends or p.endswith(ends))]
        self.r.shuffle(out)
        return out

    def begin(self):
        pc, r = self.pc, self.r
        for i in range(r.choice((60, 80))):
            self.new("d%d/f%d.%s" % (i % 6, i, r.choice(TYPES)))
        for i in range(8):
            self.new("Album/IMG_%d.jpg" % i)
        for i in range(r.choice((0, 4, 8))):  # twins
            pc.write("Best/IMG_%d.jpg" % i, self.good["Album/IMG_%d.jpg" % i])
            self.good["Best/IMG_%d.jpg" % i] = self.good["Album/IMG_%d.jpg" % i]
        pc.begin()
        self.scan_and_back_up(True)

    def live(self, what):
        r = self.r
        if what == "edit":
            for p in self.whole()[:r.randrange(1, 5)]:
                self.new(p)
        elif what == "new":
            for i in range(r.randrange(1, 9)):
                self.new("d%d/n%d_%d.%s" % (r.randrange(6), self.n, i, r.choice(TYPES)))
        elif what == "import":  # and only scanned
            for i in range(r.randrange(8, 25)):
                self.new("Import%d/i%d.%s" % (self.n, i, r.choice(TYPES)))
        elif what == "delete":
            for p in self.whole()[:r.randrange(1, 4)]:
                self.remove(p)
                b = self.good.pop(p)
                self.job.pop(p, None)
                if self.attacks:
                    self.went[p] = b
        elif what == "job":  # most of the files edited at once, and a few encrypted by the person
            files = self.whole()[:r.randrange(28, 45)]
            for p in files:
                self.new(p)
            for p in self.whole()[:r.choice((0, 1, 1, 2, 4))]:
                if p in files:
                    files.remove(p)
                self.pc.write(p + ".aes", b"AES\x02\0\0" + self.pc.r.randbytes(2500))
                self.remove(p)
                self.good.pop(p)
                self.job.pop(p, None)
                self.good[p + ".aes"] = self.now(p + ".aes")
                self.went[p] = None  # their own doing; no word is asked for
            self.job.update({p: self.good[p] for p in files})
            self.theirs |= set(self.job)

    # ---- what encrypts --------------------------------------------------------------
    def attack(self, files, way, ending, folder=False):
        pc = self.pc
        self.attacks += 1
        for p in files:
            was = self.now(p)
            top, name = os.path.split(p)
            if folder:
                top += ending
            q = {"inplace": p, "add": "%s/%s%s" % (top, name, ending), "replace": "%s/%s%s" % (top, name.rsplit(".", 1)[0], ending), "random": "%s/%s%s" % (top, pc.r.randbytes(8).hex(), ending)}[way]
            data = pc.r.randbytes(len(was) + self.r.choice((0, 16, 256)))
            if self.seen.get(p) != was:  # no scan has seen that: what the one before saw
                if p in self.seen:
                    self.good[p] = self.seen[p]
                else:
                    self.good.pop(p)
                    self.unsure.add(q)
            self.job.pop(p, None)
            pc.write(q, data)
            if q != p:
                self.remove(p)
            self.spoiled.add(data)
            if p in self.good:
                self.hit[p] = q
            if len(files) < 4:  # no word is promised of so few
                self.unsure |= {p, q}
            if folder and self.r.random() < .7 and not os.listdir(os.path.join(pc.docs, os.path.dirname(p))):
                os.rmdir(os.path.join(pc.docs, os.path.dirname(p)))

    def put_right(self):
        """As the person does who follows the app: the good files back, the others away."""
        for p, q in self.hit.items():
            path = os.path.join(self.pc.docs, q)
            if os.path.exists(path):
                self.junk.add(self.now(q))
                os.remove(path)
            self.pc.write(p, self.good[p])
        self.hit = {}

    # ---- the backup -------------------------------------------------------------------
    def scan_and_back_up(self, yes, only_scan=False):
        pc = self.pc
        pc.run("scan", pc.db, ok=(0, 2))
        self.seen = tree(pc.docs)
        if only_scan:
            return "scanned"
        pc.run("backup", pc.db, "--plugged", ok=(0, 2, 5))
        if pc.code == 5 and yes:
            pc.run("backup", pc.db, "--plugged", "--accept-changes", ok=(0, 2, 5))
            return "accepted"
        return "refused" if pc.code == 5 else "backed up"

    def held(self):
        """The contents that a drive that counts has."""
        out = set()
        for d in ("Red", "Blue"):
            for top in (self.pc.at[d], self.pc.p("off/" + d)):
                if d not in self.lost and os.path.isdir(top):
                    out |= set(tree(top).values())
        return out

    def here(self):
        return set().union(*[set(tree(self.pc.at[d]).values()) for d in ("Red", "Blue") if os.path.isdir(self.pc.at[d])] or [set()])

    # ---- a restore, held against the truth ----------------------------------------------
    def restore(self, *more):
        pc = self.pc
        size = os.path.getsize(pc.p("log")) if os.path.exists(pc.p("log")) else 0
        self.n += 1
        to = pc.p("out%d" % self.n)
        said = pc.run("restore", pc.db, to, *more, ok=(0, 1, 2))
        code = pc.code
        got = tree(to) if os.path.isdir(to) else {}
        shutil.rmtree(to, ignore_errors=True)
        with open(pc.p("log"), "rb") as f:
            f.seek(size)
            log = f.read().decode("utf-8", "replace")
        return got, said, code, (said + log).replace("\\", "/")

    @staticmethod
    def named(path, words):
        return re.search(re.escape(path) + r"(?![\w.])", words) is not None

    def look(self):
        bad, held, here = [], self.held(), self.here()
        plain, said, code, words = self.restore()
        # What it says of the drives.
        originals = {p: self.good[p] for p in self.hit}
        on_drives = [p for p, b in originals.items() if b in held]
        if self.attacks and self.hit and not self.job and self.waves == 1:
            if re.search(r"drives\s+still\s+hold\s+(?:them|it)\s+as\s+before", said) and len(on_drives) < len(originals):
                bad.append("plain: the drives are said to hold all, and have %d of %d" % (len(on_drives), len(originals)))
            if re.search(r"No drive\s+has", said) and on_drives:
                bad.append("plain: no drive is said to have any, and %d are there" % len(on_drives))
        for part in re.findall(r"never backed up as (?:they were|it was)[^:]*: (.*)", said):
            for name, older in re.findall(r"Docs/([^,]+?)( \([^)]*\))?(?=,| and \d+ more|$)", part):
                if name in originals and originals[name] in held:
                    bad.append("plain: %s is said to be on no drive%s, and is" % (name, older))
        ways = list(dict.fromkeys(w.strip() for w in WAY.findall(said)))
        undo = [w for w in ways if "--before-change" in w or w == "--changed"]
        if undo and self.hit and not on_drives and not self.job:
            older = [p for p in originals if any(p == q for q in self.old)]
            if not older:
                bad.append("plain: an undo is offered, and no drive has any file of it")
        left = [p for p, b in plain.items() if b in self.spoiled]
        if len(left) > 3 and code != 2 and not self.yes:
            bad.append("plain: %d encrypted files in it, and exit %d" % (len(left), code))
        if self.attacks and "--before-change" not in ways:
            ways.append("--before-change")
        for way in ways:
            got, said, code, words = self.restore(*shlex.split(way))
            bad += ["%s: %s" % (way, x) for x in self.check(way, got, said, code, words, held, here)]
        if bad:
            raise Wrong("\n     ".join(["after: " + "; ".join(self.story)] + bad[:9]))

    def check(self, way, got, said, code, words, held, here):
        bad = []
        dated = re.match(r'--before "', way)
        alone = way == "--changed"
        # Of a job that is undone as its date was asked for, each file comes as before it, and is named as brought back.
        theirs = self.theirs if "--before " in way else ()
        # Every file as the person had it, or a word of it and no plain success.
        for p, b in sorted(self.good.items()):
            if got.get(p) == b or alone and p not in self.hit or p in self.unsure:
                continue
            if dated:
                continue  # as at that time: what is newer is not in it, and that is said
            if p in theirs and self.named(p, words):
                continue
            if alone and p in got and b not in held and self.named(p, words):
                continue  # edited while it ran, and no drive had that: as before it, and named
            if p not in self.hit and p not in got and b not in here and code == 2:
                continue  # on a drive that is not here, or on none: how many is said
            if not self.named(p, words):
                bad.append("%s is %s, and not a word (exit %d)" % (p, "not in it" if p not in got else "encrypted" if got[p] in self.spoiled else "another version", code))
            elif code != 2 and (b in held or p in got):
                bad.append("%s is %s, and the restore ends with %d" % (p, "not in it" if p not in got else "not as it was", code))
        for p, b in sorted(self.went.items()):
            if b and b in held and p not in self.copied and "Copy of " not in p and p not in got and "--before " not in way and not alone and (not self.named(p, words) or code != 2) and self.while_attack.get(p) and not self.few:
                bad.append("%s was there before and is gone since: %s, exit %d" % (p, "named" if self.named(p, words) else "not a word", code))
        for p, b in sorted(got.items()):
            if b in self.spoiled and p not in self.unsure and not (alone and b in self.junk) and (not self.named(p, words) and not any(self.named(o, words) for o, q in self.hit.items() if q == p) or code != 2 and not self.yes):
                bad.append("%s is in it, encrypted, %s, exit %d" % (p, "named" if self.named(p, words) else "not a word", code))
        # Whose work a file is.
        for line in re.findall(r"your own work[^:\n]*: (.*)", said):
            for name in re.findall(r"Docs/([^,]+?)(?= \(|,| and \d+ more|$)", line):
                if name in self.hit or name not in self.good or got.get(name) in self.spoiled:
                    bad.append("%s is called own work" % name)
        if dated:
            return bad
        # The job they answered for, where its date was not asked for.
        if "--before " not in way and not alone and self.answered:
            old = [p for p, b in self.job.items() if got.get(p) != b and b in here]
            if old:
                bad.append("%d files of their own job are not as they left them: %s" % (len(old), old[:4]))
        # What it says that it did.
        lines = re.findall(r"^\s*Docs/([^:]+?): brought back as it was before", said, re.M)
        for p in lines:
            if p not in got or got[p] in self.spoiled:
                bad.append("%s is said to be brought back, and is %s" % (p, "encrypted" if p in got else "not there"))
        m = re.search(r"^(\d+) files? (?:is|are) as (?:it was|they were) before the change of many", said, re.M)
        if m and int(m[1]) > len(lines):
            bad.append("%s files are said to be as before, and %d are named" % (m[1], len(lines)))
        m = re.search(r"^(\d+) files? (?:is|are) not here yet, hit by it too", said, re.M)
        waits = [p for p in self.hit if p not in got and p not in self.unsure and self.good[p] in held and self.good[p] not in here]
        lost = [p for p in self.hit if p not in got and self.good[p] not in held]
        if waits and not (m and int(m[1]) >= len(waits)):
            bad.append("%d files wait for a drive, and it says %s: %s" % (len(waits), m and m[1], ", ".join(waits[:3])))
        if m and int(m[1]) > len(waits) + len(lost) + len([p for p in self.good if p not in got]):
            bad.append("%s files are said to wait for a drive, and %d do" % (m[1], len(waits)))
        m = re.search(r"^(\d+) files? (?:is|are) not in this, hit by it too", said, re.M)
        # What the person deleted from the same folder in the time of that scan nobody can tell from the others.
        if m and int(m[1]) > len(lost) + len(self.while_attack):
            bad.append("%s files are said never to have been backed up, and that is so of %d" % (m[1], len(lost)))
        return bad

    def tell(self):
        pc, r = self.pc, self.r
        self.begin()
        self.few, self.waves, self.yes, self.answered, self.while_attack, self.old = False, 0, False, False, {}, dict(self.seen)
        ending = r.choice((".zz9", ".lockd", ".x3f9a", ".crypted"))
        kind = r.choice(("two ways", "two ways", "returns", "returns", "twins", "folder", "never", "never", "job", "job", "copy", "away", "lost", "mixed"))
        self.story.append(kind)
        for _ in range(r.randrange(0, 3)):
            pc.days(r.choice((1, 3, 9)))
            what = r.choice(("edit", "new", "delete"))
            self.live(what)
            self.story.append(what + " " + self.scan_and_back_up(True))
        first = r.choice(("add", "add", "replace", "random", "inplace"))
        second = r.choice([w for w in ("add", "replace", "random") if w != first])
        count = r.choice((4, 6, 9, 12))
        if kind in ("job", "mixed") and r.random() < .8:
            pc.days(r.choice((1, 8, 20)))
            self.live("job")
            did = self.scan_and_back_up(True)
            self.answered = did == "accepted"
            if not self.answered:
                self.job = {}
            self.story.append("job " + did)
        if kind in ("never", "mixed"):
            pc.days(2)
            self.live("import")
            self.story.append("import " + self.scan_and_back_up(True, only_scan=True))
        if kind in ("away", "mixed") and r.random() < .7:
            pc.away("Blue")
            self.live("new")
            self.story.append("Blue away, new " + self.scan_and_back_up(True))
        if kind == "job" and r.random() < .5:
            self.look()
            return
        pc.days(r.choice((.2, 1, 5, 12)))
        for wave in range(2 if kind in ("two ways", "returns", "mixed") else r.choice((1, 1, 2))):
            if wave:
                if kind == "returns":
                    again = list(self.hit)
                    self.put_right()
                    self.waves = 0
                    self.story.append("put right " + self.scan_and_back_up(True))
                    pc.days(r.choice((5, 12, 40, 90)))
                    if r.random() < .5:
                        self.live(r.choice(("edit", "new")))
                        self.scan_and_back_up(True)
                else:
                    pc.days(r.choice((.2, 1, 4)))
            way = first if not wave or kind == "returns" else second
            files = self.whole()
            if kind in ("twins", "folder"):
                files = [p for p in files if p.startswith("Album/")] + files[:r.choice((0, 3))]
                files = list(dict.fromkeys(files))
            elif kind == "never":
                files = [p for p in files if p.startswith("Import")][:r.randrange(4, 14)] + [p for p in files if not p.startswith("Import")][:r.choice((0, 0, 4))]
            elif kind == "returns" and wave:
                files = [p for p in again if p in self.good][:r.choice((4, 6, 99))]
            else:
                files = files[:count]
            did = ["%s on %d" % (way, len(files))]
            if kind == "copy":
                for p in files[:3]:
                    to = "%s/Copy of %s" % tuple(os.path.split(p))
                    pc.write(to, self.now(p))
                    self.good[to] = self.now(p)
                    self.copied.add(p)
            if r.random() < .3:
                what = r.choice(("edit", "delete"))
                was = dict(self.good)
                self.live(what)
                self.while_attack.update({p: 1 for p in was if p not in self.good})
                self.went.update({p: was[p] for p in was if p not in self.good})
                for p in [p for p in self.job if self.good.get(p) != was.get(p)]:
                    del self.job[p]  # found with the attack: it comes as before that, and is named
                did.append(what)
                files = [p for p in files if p in self.good]
            folder = kind in ("folder", "mixed") and way in ("add", "replace") and r.random() < .7
            if folder:
                files = [p for p in files if p.startswith("Album/")] or files[:0]
                files = files or [p for p in self.whole() if p.startswith("d3/")]
            self.attack(files, way, ending, folder)
            self.few |= len(files) < 4  # nor is a word promised of what went beside so few
            self.waves += 1
            yes = r.random() < .6
            did.append(self.scan_and_back_up(yes, only_scan=r.random() < .15))
            self.yes |= did[-1] == "accepted"
            self.story.append(" + ".join(did) + (" with the folder" if folder else ""))
            if did[-1] == "refused":
                break
            if r.random() < .4:
                self.look()
        if r.random() < .4:
            pc.days(r.choice((1, 10, 30)))
            what = r.choice(("edit", "delete", "new"))
            was = set(self.went)
            self.live(what)
            self.while_attack.update({p: 1 for p in set(self.went) - was})
            self.story.append(what + " " + self.scan_and_back_up(False))
        if kind == "lost" or r.random() < .1:
            d = r.choice(("Red", "Blue"))
            if os.path.isdir(pc.at[d]):
                pc.away(d)
            pc.run("drive-lost", pc.db, d, "lost", "--yes", ok=(0, 2))
            self.lost.add(d)
            self.story.append(d + " lost")
        elif not os.path.isdir(pc.at["Blue"]) and r.random() < .5:
            pc.back("Blue")
            pc.away("Red")
            self.story.append("Red away, Blue here")
        self.look()


def one(seed):
    life = Life(seed)
    try:
        life.tell()
    except Wrong as e:
        with open(life.pc.p("story.log"), "w", encoding="utf-8") as f:
            f.write("\n".join(life.pc.log))
        print("FAIL %d: %s" % (seed, e), flush=True)
        return False
    if LOUD:
        print("ok   %d: %s" % (seed, "; ".join(life.story)), flush=True)
    if not KEEP:
        shutil.rmtree(life.pc.t, ignore_errors=True)
    return True


def main():
    os.makedirs(WORK, exist_ok=True)
    seeds = []
    for a in ARGS[2:] or ["1-24"]:
        lo, _, hi = a.partition("-")
        seeds += range(int(lo), int(hi or lo) + 1)
    wrong = [s for s in seeds if not one(s)]
    print("%d lives, %d wrong%s" % (len(seeds), len(wrong), ": %s" % wrong if wrong else ""))
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
