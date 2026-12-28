#!/usr/bin/env python3
"""Random lives, and every way to restore: no file is missing or not as it should be in silence.

A person works, does big jobs of their own and says so, a tool rewrites files by mistake
(line ends, a word, text mode of an FTP program) or as it should (photos, office files saved
again), and something encrypts files: in place or under new names, whole or in part, in waves,
in the scan that finds the person's work too, or while a backup runs. The backup is refused, or
the change is said to be right, and the restore is on this PC or, after a recovery, on another.
Then plain, --changed, --before, --deleted and --path, and --before-change where there is one.

Of each file it is known what it should be. A file that is not so has to be named by the
restore, on the screen or in the log that the screen tells of. With --old <brodalf-cli-hw of another
version> each life is lived with that one too, and what it brought right, this one brings right
or names.

Run as  r12_b1_against.py <brodalf-cli-hw> <empty work folder> [--old <cli>] [seed or from-to]... [--keep] [-v]
"""
import os
import random
import re
import shutil
import sys
import time

from r9_x3_world import PC, Wrong, contents, tree

ARGS = sys.argv[1:]
OLD = None
if "--old" in ARGS:
    i = ARGS.index("--old")
    OLD = os.path.abspath(ARGS[i + 1])
    del ARGS[i:i + 2]
KEEP, LOUD = "--keep" in ARGS, "-v" in ARGS
ARGS = [a for a in ARGS if not a.startswith("-")]
CLI, WORK = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
TYPES = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv", "xlsx", "doc", "sav", "latin", "mp4", "zip")
MISTAKES = {"crlf": lambda b: b.replace(b"\n", b"\r\n"), "sed": lambda b: b.replace(b"e", b"E"), "ftp": lambda b: b.replace(b"\r\n", b"\n"),
            "spaces": lambda b: b.replace(b"  ", b" ").replace(b" \n", b"\n") + b"\n", "word": lambda b: b.replace(b"the", b"this")}
RESAVED = {"photos": ("jpg", "png"), "office": ("docx", "xlsx", "doc"), "all": None}


class Life:
    """One life with one version. Every draw is made whatever the program says, so that both live the same."""

    def __init__(self, cli, name, seed):
        self.pc = PC(cli, WORK, name, seed=seed)
        self.r = random.Random("life %d" % seed)
        self.story = []

    def backup(self, yes, scan=True):
        pc = self.pc
        pc.run("backup", pc.db, "--plugged", *(["--scan"] if scan else []), ok=(0, 2, 5))
        refused = pc.code == 5
        if refused and yes:
            pc.run("backup", pc.db, "--plugged", "--accept-changes", ok=(0, 2, 5))
        return refused

    def files(self):
        return sorted(tree(self.pc.docs))

    def edit(self, n):
        """The person's own work: what the files hold since."""
        pc, made = self.pc, {}
        for p in self.r.sample(self.left, min(n, len(self.left))):
            made[p] = contents(pc.r, p.rsplit(".", 1)[-1])
            pc.write(p, made[p])
        for i in range(self.r.randrange(3)):
            p = "d%d/new%d_%d.%s" % (self.r.randrange(8), int(-pc.clock) // 60, i, self.r.choice(TYPES))
            made[p] = contents(pc.r, p.rsplit(".", 1)[-1])
            pc.write(p, made[p])
        return made

    def event(self, what, n):
        """What rewrites, encrypts or deletes n of the files that are left."""
        pc, r = self.pc, self.r
        hit = r.sample(self.left, min(n, len(self.left)))
        now = tree(pc.docs)
        if what in MISTAKES:
            for p in hit:
                b = MISTAKES[what](now[p])
                if b != now[p]:
                    pc.write(p, b)
        elif what in RESAVED:
            for p in hit:
                if not RESAVED[what] or p.endswith(RESAVED[what]):
                    pc.write(p, contents(pc.r, p.rsplit(".", 1)[-1]))
        elif what == "delete":
            for p in hit:
                os.remove(os.path.join(pc.docs, p))
        elif what == "newname":
            keep = r.choice((0, 0, 512))
            for p in hit:
                b = pc.r.randbytes(1700) if not keep else now[p][:keep] + pc.r.randbytes(1700)
                pc.write("%s/%s" % (os.path.dirname(p), pc.r.randbytes(8).hex()), b)
                os.remove(os.path.join(pc.docs, p))
        else:
            pc.hit(hit, what, keep=self.keep, every=self.every)
        self.left = [p for p in self.left if p not in hit]
        return hit

    def live(self):
        pc, r = self.pc, self.r
        types = TYPES if r.random() < 0.6 else tuple(r.sample(TYPES, 4))
        pc.fill(r.choice((30, 50, 80, 120)), types=types)
        pc.begin()
        self.backup(False)
        for _ in range(r.randrange(3)):
            pc.days(r.randrange(2, 9))
            self.left = self.files()
            self.edit(r.randrange(5))
            self.backup(True)
        if r.random() < 0.35:  # a big job of their own, and they say so
            pc.days(r.randrange(2, 15))
            self.left = self.files()
            job = r.choice(("photos", "office", "all", "delete"))
            self.event(job, int(len(self.left) * r.uniform(0.1, 0.6)))
            self.story.append("own " + job)
            self.backup(True)
            if r.random() < 0.5:
                pc.days(r.randrange(1, 9))
                self.left = self.files()
                self.edit(r.randrange(4))
                self.backup(True)
        pc.days(r.randrange(1, 9))
        self.was = tree(pc.docs)  # as it was before what comes now
        self.date = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time() + pc.clock - 1800))
        self.mine, self.ever = {}, {}  # what the person did since, the last of each file and all
        what = r.choice(tuple(MISTAKES) + tuple(RESAVED) + ("delete",) + ("inplace", "rename", "newname") * 3)
        self.keep, self.every = r.choice(((0, 0), (0, 0), (512, 0), (0, 256), (300, 0)))
        yes, waves = r.random() < 0.4, r.choice((1, 1, 1, 2, 3))
        self.said_yes = yes  # else a drive knows nothing of the question
        self.left = self.files()
        many = len(self.left)
        meanwhile = r.random() < 0.15
        self.story.append("%s, %s, %d waves%s%s" % (what, "accepted" if yes else "refused", waves, ", in part" if self.keep or self.every else "", ", during a backup" if meanwhile else ""))
        self.what, self.hits, self.quiet, self.asked = what, [], [], False
        for w in range(waves):
            share = r.choice((0.03, 0.1, 0.2, 0.3, 0.5, 0.8, 1.0)) if waves == 1 or w else r.choice((0.02, 0.05, 0.1))
            if meanwhile:
                pc.run("scan", pc.db, ok=(0, 2))
            hit = self.event(what, max(1, int(many * share)))
            self.hits += hit
            if r.random() < 0.5:
                edited = self.edit(r.choice((1, 2, 5, 12)))
                self.mine.update(edited)
                for p, b in edited.items():
                    self.ever.setdefault(p, set()).add(b)
            asked = self.backup(yes, scan=not meanwhile)
            if meanwhile:
                asked |= self.backup(yes)
            self.asked |= asked
            if not asked and what in MISTAKES:  # a few files that a program rewrote: nobody can tell that from work
                self.quiet += hit
            pc.days(r.randrange(1, 6))
        self.now = tree(pc.docs)
        self.new_pc = r.random() < 0.4
        self.folder = "d%d" % r.randrange(8)
        if self.new_pc:
            pc.lose_pc()
            pc.run("recover", pc.at["Red"], pc.db, ok=(0, 2))
        self.story.append("new PC" if self.new_pc else "same PC")

    def ways(self, before_change):
        out = {}
        for way in ((), ("--changed",), ("--before", self.date), ("--deleted",), ("--path", "Docs/" + self.folder), ("--changed", "--path", "Docs/" + self.folder)) + ((("--before-change",),) if before_change else ()):
            log = self.pc.p("log")
            at = os.path.getsize(log) if os.path.exists(log) else 0
            got, said = self.pc.restored(*way, ok=(0, 1, 2))
            told = ""
            if ("the log names all" in said or "in the log file" in said) and os.path.exists(log):
                with open(log, "rb") as f:
                    f.seek(at)
                    told = f.read().decode("utf-8", "replace")
            if "--path" in way:  # into the folder itself
                got = {p if p.startswith(self.folder + "/") else self.folder + "/" + p: b for p, b in got.items()}
            out[way] = (got, said + told, self.pc.code)
        return out


def names(said):
    return set(re.findall(r"(?:Docs|/out\d+)/([^\s,:;]+)", said))


def one(seed):
    lives = []
    try:
        new = Life(CLI, "new-%d" % seed, seed)
        lives.append(new)
        new.live()
        now = new.ways(True)
        old = None
        if OLD:
            other = Life(OLD, "old-%d" % seed, seed)
            lives.append(other)
            other.live()
            if other.was != new.was or other.now != new.now or other.hits != new.hits:
                raise Wrong("the two lives are not the same: a fault of this test")
            old = other.ways(False)
        # What each file should be: the newest that the person left; before what came. Something that the
        # person may have meant is right both ways.
        should = {p: {b} for p, b in new.was.items()}
        for p, b in new.mine.items():
            should.setdefault(p, set()).add(b)
        if new.what in RESAVED or new.what == "delete":
            for p in new.hits:
                should[p].add(new.now.get(p))
        bad = []
        for way, (got, said, code) in now.items():
            known = names(said)
            if old and way in old:
                was, _, _ = old[way]
                # What a refusal was about comes, all that the other version brought too.
                whole = way[:1] == ("--changed",) and new.asked and not new.said_yes and not new.new_pc
                for p, b in was.items():
                    if b not in should.get(p, ()) or (p in known and not whole):
                        continue
                    if got.get(p) not in should[p]:
                        bad.append("%s: %s was right in the other version's, is %s here, and is not named" % (" ".join(way) or "plain", p, "missing" if p not in got else "not right"))
                    elif got[p] != b and b == new.mine.get(p) and p not in known:
                        bad.append("%s: %s was newer in the other version's, and is not named" % (" ".join(way) or "plain", p))
            if way == ("--changed",) and new.asked and not new.new_pc:
                for p, b in got.items():
                    if p in should and b not in should[p] | new.ever.get(p, set()) and p not in known:
                        bad.append("--changed: %s comes, not as it should be, and is not named" % p)
            if way == ("--before-change",) and new.asked and (new.said_yes or not new.new_pc) and (new.what in ("inplace", "rename") or new.what in MISTAKES):
                held = set(tree(new.pc.at["Red"]).values()) | set(tree(new.pc.at["Blue"]).values())
                for p in should:
                    if new.new_pc and not should[p] & held:  # nothing there knows that it was
                        continue
                    if got.get(p) not in should[p] and p not in known and p not in new.quiet:
                        bad.append("--before-change: %s is %s, and is not named" % (p, "missing" if p not in got else "not right"))
            wrong = [p for p in should if way == ("--before-change",) and got.get(p) not in should[p] | new.ever.get(p, set()) and p not in new.quiet]
            if wrong and code != 2 and new.asked and (new.said_yes or not new.new_pc) and new.what != "newname" and new.what not in RESAVED and new.what != "delete":
                bad.append("%s: %d are not as they should be, and it ends with %d" % (" ".join(way), len(wrong), code))
        if bad:
            raise Wrong("%d: %s" % (len(bad), "; ".join(bad[:4])))
        return True, new.story
    except Wrong as e:
        print("FAIL %d (%s): %s" % (seed, "; ".join(lives[0].story), e), flush=True)
        if LOUD:
            print("\n".join(lives[-1].pc.log)[-6000:])
        return False, None
    finally:
        for l in lives:
            if not KEEP:
                shutil.rmtree(l.pc.t, ignore_errors=True)


def main():
    os.makedirs(WORK, exist_ok=True)
    seeds = []
    for a in ARGS[2:] or ["1-20"]:
        lo, _, hi = a.partition("-")
        seeds += range(int(lo), int(hi or lo) + 1)
    failed, kinds = 0, {}
    for s in seeds:
        good, story = one(s)
        failed += not good
        if good:
            k = [x for x in story if "waves" in x][0].split(",")
            kinds[k[0] + "," + k[1]] = kinds.get(k[0] + "," + k[1], 0) + 1
    print("lives: %d, failed: %d (%s)" % (len(seeds), failed, "; ".join("%s: %d" % k for k in sorted(kinds.items()))))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
