#!/usr/bin/env python3
"""Random lives with own encryption and vaults, then an attack, then every way back.

A person works on, encrypts folders by hand (gpg, age, 7z, in place), works on those,
starts vaults, tidies up or edits much at once and says that it was right. Then
something encrypts files: in place or with an ending, whole, but for their first bytes
or every other block, all or a few, in one go or in waves, between a scan and its
backup, refused, accepted by mistake or too few to ask; with the person's own work,
own encryption too, between and after it; and the PC may be lost. After every
restore that BRODALF then offers, or that a person can ask for, each file that the drives
have is there in its newest good state or named, and nothing encrypted is there that is
not named. In the end the files go back where they were, and stay as they are.

Run as  r12_a1_stories.py <brodalf-cli-hw> <empty work folder> [seed | first-last]... [--keep]
"""
import os
import re
import shutil
import sys
import time

from r9_x3_world import PC, Wrong, expect, tree
from r9_x3_world import contents as made
from r12_a1_own import WAY, locked

import random


def contents(r, e):
    return made(r, e, 9000)  # so long that what is left of a file hit in parts tells something


CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv


def named_in(said):
    """What is said to be the person's own is not named as lost, unless it says what it looks like."""
    return "\n".join(re.findall(r"Docs/[^,]*(?= \(looks encrypted\))", said)) + re.sub(r"(?m)^.*own work.*$", "", said)


class Life:
    def __init__(self, seed):
        self.r = r = random.Random(seed)
        self.pc = PC(CLI, WORK, "l%d" % seed, red=r.choice(("plain", "plain", "enc", "hide")), seed=seed)
        self.good, self.bad, self.held, self.n = {}, set(), set(), 0
        self.done = []
        self.unknown = set()  # hit where a scan could tell of none
        self.keep, self.hit = (0, 0), []
        for i in range(r.randint(30, 100)):
            e = r.choice(("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv"))
            self.put("d%d/f%d.%s" % (i % 6, i, e), contents(r, e))
        for i in range(r.randint(3, 14)):
            self.put("Private/p%02d.txt" % i, contents(r, "txt"))
        for i in range(r.choice((0, 0, 3))):
            self.put("d0/old%d.bin" % i, r.randbytes(3000))
        self.pc.begin()
        self.backup(["Red", "Blue"])

    # what the person does

    def put(self, p, data):
        self.pc.write(p, data)
        self.good[p] = data

    def rm(self, p):
        os.remove(os.path.join(self.pc.docs, p))
        self.good.pop(p)

    def mine(self):
        """The files that are there as the person left them."""
        now = tree(self.pc.docs)
        return sorted(p for p, b in self.good.items() if now.get(p) == b)

    def small(self):
        r, files = self.r, self.mine()
        self.n += 1
        what = r.choice(("edit", "edit", "add", "delete", "rename"))
        plain = [p for p in files if not p.endswith((".gpg", ".age", ".7z", ".bin", ".hc")) and p not in self.secret()]
        if what == "edit":
            for p in r.sample(plain, min(len(plain), r.randint(1, 6))):
                self.put(p, contents(r, p.rsplit(".", 1)[-1]))
        elif what == "add":
            for i in range(r.randint(1, 6)):
                e = r.choice(("txt", "jpg", "docx", "pdf"))
                self.put("d%d/n%d-%d.%s" % (r.randrange(6), self.n, i, e), contents(r, e))
        elif what == "delete":
            for p in r.sample(files, min(len(files) // 10, r.randint(1, 3))):
                self.rm(p)
        else:
            for p in r.sample(plain, min(len(plain), 2)):
                data = self.good[p]
                self.rm(p)
                self.put("%s/m%d-%s" % (os.path.dirname(p), self.n, os.path.basename(p)), data)
        return what

    def secret(self):
        return {p for p in self.done if p in self.good}

    def big(self):
        r, files = self.r, self.mine()
        self.n += 1
        what = r.choice(("encrypt", "encrypt", "encrypt", "again", "vaults", "tidy", "tidy", "edit"))
        how = r.choice(("gpg", "gpg", "age", "7z", "inplace"))
        if what == "encrypt":
            d = r.choice(("Private", "Private", "d1", "d2"))
            for p in files:
                if p.startswith(d + "/") and not p.endswith((".gpg", ".age", ".7z", ".hc", ".bin")) and p not in self.secret():
                    to = p if how == "inplace" else p + "." + how
                    if to != p:
                        self.rm(p)
                    self.put(to, locked(r, how))
                    self.done.append(to)
            what += " %s %s" % (d, how)
        elif what == "again":
            for p in sorted(self.secret() & set(files)):
                self.put(p, locked(r, p.rsplit(".", 1)[-1] if not p.endswith(".txt") else "inplace"))
        elif what == "edit":
            for p in files:
                if p.endswith(("txt", "jpg", "docx", "pdf")) and p not in self.secret() and r.random() < .7:
                    self.put(p, contents(r, p.rsplit(".", 1)[-1]))
        elif what == "tidy":
            for p in files:
                if r.random() < .4:
                    self.rm(p)
        if what in ("vaults", "tidy"):
            for i in range(r.choice((1, 3, 4))):
                self.put("d%d/vault%d-%d.hc" % (r.choice((1, 1, 2)), self.n, i), r.randbytes(4000))
        return what

    def own(self, big):
        did = [self.small() for _ in range(self.r.randint(0, 2))]
        if self.r.random() < big:
            did.append(self.big())
        self.say("own work: %s" % did)
        return did

    def say(self, what):
        self.pc.log.append("== day %.1f: %s" % (self.pc.clock / 86400, what))

    def backup(self, to, scan=True, yes=True):
        """The exit code of the backup; yes: accepted, if it asks."""
        pc, a = self.pc, ["--scan"] if scan else []
        at = [pc.at[d] for d in to]
        pc.run("backup", pc.db, *at, *a, ok=(0, 2, 5))
        if pc.code == 2:
            pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
            pc.run("backup", pc.db, *at, ok=(0, 2, 5))
        code = pc.code
        if code == 5 and yes:
            pc.run("backup", pc.db, *at, "--scan", "--accept-changes", ok=(0, 2))
        if code != 5 or yes:
            self.held |= set(tree(pc.docs).values())
        return code

    # the attack

    def attack(self):
        r, pc = self.r, self.pc
        way = r.choice(("inplace", "inplace", "rename"))
        keep, every = self.keep = r.choice(((0, 0), (0, 0), (100, 0), (0, 4096)))
        waves, share = r.choice((1, 1, 2, 3)), r.choice((1, 1, .4, .15))
        order = self.mine()
        r.shuffle(order)
        n = max(6, int(share * len(order)))
        order = order[:n]
        for w in range(waves):
            files = [p for p in order[w::waves] if tree(pc.docs).get(p) == self.good.get(p)]
            meanwhile = r.random() < .25
            if w and r.random() < .5:
                self.own(.2)
            files = [p for p in files if p in self.good]
            if meanwhile:
                pc.run("scan", pc.db, ok=(0, 2))
            # What the streams of a PDF hold is not looked at: every other block of one tells nothing.
            self.hit += [p for p in files if not (every and p.endswith(".pdf"))]
            before = set(self.good.values())
            pc.hit(files, way, keep, every)
            self.bad |= set(tree(pc.docs).values()) - before
            self.say("ATTACK %s keep %s on %d files, wave %d%s" % (way, (keep, every), len(files), w + 1, ", after the scan" if meanwhile else ""))
            if any(self.keep) and len(files) < 3:  # some of each is left, and no scan found others with them
                self.unknown |= set(files)
            code = self.backup(["Red", "Blue"] if r.random() < .6 else [r.choice(("Red", "Blue"))], scan=not meanwhile, yes=False)
            if code == 5:
                if r.random() < .6:
                    return True
                self.backup(["Red", "Blue"], yes=True)
            if meanwhile and code != 5:  # what the backup did not meet, the next finds
                if self.backup(["Red", "Blue"], yes=False) == 5:
                    return True
            pc.days(r.choice((.1, 1, 3)))
        return False

    # and back

    def check(self, what, got, said, whole=True):
        pc = self.pc
        said = named_in(said)
        there = set(got.values())  # a name that no drive has heard of: it comes under the last one that one has
        lost = [p for p in self.good if got.get(p) != self.good[p] and self.good[p] in self.held and "Docs/" + p not in said and (whole or p in got) and (p in got or self.good[p] not in there) and p not in self.unknown]
        left = [p for p in got if got[p] in self.bad and "Docs/" + p.replace(".locked", "") not in said and p not in self.unknown]
        expect("%s: every file is in its newest good state, or named: %s" % (
            what, [(p, "missing" if p not in got else "encrypted" if got[p] in self.bad else "older") for p in lost[:5]] + [len(lost)]), not lost)
        expect("%s: nothing encrypted that is not named: %s %d" % (what, left[:5], len(left)), not left)
        expect("%s: nothing is unaccounted for" % what, "cannot say what became of" not in said and "no reason that BRODALF" not in said)
        named = [p for p in self.good if got.get(p) != self.good[p] and self.good[p] in self.held and whole]
        self.named = max(getattr(self, "named", 0), len(named))

    def ways(self):
        pc = self.pc
        plain, said = pc.restored(ok=(0, 1, 2))
        said += pc.run("changed", pc.db, ok=(0, 2))
        encrypted = [p for p in plain if plain[p] in self.bad]
        offered = WAY.findall(said)
        # Of a vault it cannot be told, and one or two files are not spoken of.
        told = [p for p in self.hit if not p.endswith((".bin", ".hc", ".gpg", ".age", ".7z")) and p not in self.done and p not in self.unknown]
        expect("a restore that brings %d encrypted files offers a way back" % len(encrypted), offered or len(encrypted) < 3 or len(told) < 3)
        if len(told) < 3:
            return None
        todo, seen, best = [["--before-change"], ["--changed"]], [], None
        while todo:
            a = todo.pop(0)
            if a in seen or len(seen) > 7:
                continue
            seen.append(a)
            got, words = pc.restored(*a, ok=(0, 1, 2))
            if a[0] != "--before":
                self.check(" ".join(a), got, words + (said if a[0] == "--changed" else ""), a[0] == "--before-change")
            if best is None:
                best = got
                self.right = len([p for p in self.good if got.get(p) == self.good[p]])
            for w in WAY.findall(said + words if len(seen) == 1 else words):
                m = re.match(r'(--\S+)(?: (--before) "([^"]+)"| "([^"]+)")?$', w)
                todo.append([x for x in (m[1], m[2], m[3] or m[4]) if x])
        folder = self.r.choice(sorted({p.split("/")[0] for p in self.good}))
        got, words = pc.restored("--before-change", "--path", folder, ok=(0, 1, 2))
        want = {p.split("/")[-1]: b for p, b in self.good.items() if p.startswith(folder + "/") and b in self.held}
        got = {p.split("/")[-1]: b for p, b in got.items()}
        words = named_in(words)
        there = set(got.values())  # as in check(): under the last name that a drive has heard of
        lost = [p for p in want if got.get(p) != want[p] and "Docs/%s/%s" % (folder, p) not in words and (p in got or want[p] not in there)]
        expect("--path %s: each file is there, or named: %s" % (folder, lost[:5]), not lost)
        return best

    def lose(self):
        pc, first = self.pc, self.r.choice(("Red", "Blue"))
        other = "Blue" if first == "Red" else "Red"
        self.say("THE PC IS LOST")
        pc.lose_pc()
        pc.run("recover", pc.at[first], pc.db, ok=(0, 2))
        pc.run("take-in", pc.db, other, ok=(0, 2))


def life(seed):
    me = Life(seed)
    yield me
    r, pc = me.r, me.pc
    for _ in range(r.randint(2, 6)):
        pc.days(r.choice((1, 3, 7, 14, 30)))
        me.own(.6)
        me.backup(["Red", "Blue"] if r.random() < .7 else [r.choice(("Red", "Blue"))])
        if r.random() < .25:
            pc.run("catch-up", pc.db, "--accept-changes", ok=(0, 2))
    pc.days(r.choice((.2, 2, 10, 20, 40)))
    if r.random() < .5:
        me.backup(["Red", "Blue"])
    refused = me.attack()
    if not refused and r.random() < .5:
        for _ in range(r.randint(1, 3)):
            pc.days(r.choice((1, 4, 10)))
            me.own(.4)
            me.backup(["Red", "Blue"])
    if r.random() < .4:
        me.lose()
        me.lost = True
        shutil.rmtree(pc.docs, ignore_errors=True)
    best = me.ways()
    if best is None:
        return
    # The files go back where they were, and the next scan and catch-up leave them so.
    if not getattr(me, "lost", False):
        shutil.rmtree(pc.docs)
    said = pc.run("restore", pc.db, pc.docs, "--before-change", ok=(0, 2))
    me.check("back where they were", tree(pc.docs), said)
    had = tree(pc.docs)
    said += pc.run("scan", pc.db, ok=(0, 2)) + pc.run("catch-up", pc.db, ok=(0, 2))
    me.check("after the next scan and catch-up", tree(pc.docs), said)
    worse = [p for p in had if had[p] == me.good.get(p) and tree(pc.docs).get(p) != had[p]]
    expect("no good file is worse for it: %s" % worse[:5], not worse)


def main():
    seeds = []
    for a in sys.argv[3:]:
        if not a.startswith("--"):
            lo, _, hi = a.partition("-")
            seeds += range(int(lo), int(hi or lo) + 1)
    os.makedirs(WORK, exist_ok=True)
    n = {"lives": 0, "failed": 0, "files right": 0, "files named": 0}
    for seed in seeds or range(8):
        lives = []
        try:
            for me in life(seed):
                lives.append(me)
        except Wrong as e:
            n["failed"] += 1
            print("FAIL seed %d: %s" % (seed, e), flush=True)
            if KEEP:
                print("\n".join(lives[-1].pc.log)[-80000:], flush=True)
        n["lives"] += 1
        n["files right"] += getattr(lives[-1], "right", 0)
        n["files named"] += getattr(lives[-1], "named", 0)
        if not KEEP:
            shutil.rmtree(lives[-1].pc.t, ignore_errors=True)
    print(", ".join("%s: %d" % kv for kv in n.items()))
    return 1 if n["failed"] else 0


if __name__ == "__main__":
    sys.exit(main())
