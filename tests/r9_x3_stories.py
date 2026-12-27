#!/usr/bin/env python3
"""Random lives of a made-up PC, with and without an attack, and a new PC then.

Files are written, edited, retagged, moved, renamed and deleted, one at a time
and folders of them, and backed up to one drive or both. In every other story
something then encrypts files, in place or renamed, in waves or in one go, and
a backup or two go through. The PC is lost; the database is recovered from one
of the drives, the files are restored, the other drive is brought in, and the
files are brought up to date, by what BRODALF says at each step.

 - No attack: nothing says that many files changed at once, but where a backup
   was held back for it before and the person said yes; and in the end every
   file is as it was last.
 - An attack of which the drives have ten files or more: it is said, and with
   the way back that is offered no encrypted file is on the new PC, and each
   file hit is there as it was before, if a drive ever had it so.

Run as  r9_x3_stories.py <brodalf-cli-hw> <empty work folder> [seed | first-last]... [--keep]
"""
import os
import random
import re
import shutil
import sys

from r9_x3_world import BEFORE, PC, SAYS, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv


def ordinary(pc, r):
    """Something a person does; new names and contents only."""
    docs = pc.docs
    files = sorted(tree(docs))
    folders = sorted({os.path.dirname(p) for p in files})
    what = r.choice(("edit", "edit", "edit", "add", "add", "delete", "rename", "folder-edit", "folder-move", "import", "tidy", "back"))
    pc.n = getattr(pc, "n", 0) + 1
    ext = lambda p: p.rsplit(".", 1)[-1]
    if what == "edit":
        for p in r.sample(files, min(len(files), r.randint(1, 8))):
            pc.write(p, contents(r, ext(p)))
    elif what == "add":
        for i in range(r.randint(1, 10)):
            e = r.choice(("txt", "jpg", "docx", "pdf", "o", "sav", "gz", "bin", "latin"))
            pc.write("%s/new%d-%d.%s" % (r.choice(folders), pc.n, i, e), contents(r, e))
    elif what == "delete":
        for p in r.sample(files, min(len(files) // 4, r.randint(1, 5))):
            os.remove(os.path.join(docs, p))
    elif what == "rename":
        for p in r.sample(files, min(len(files), r.randint(1, 4))):
            to = "%s/moved%d-%s" % (r.choice(folders), pc.n, os.path.basename(p))
            os.rename(os.path.join(docs, p), os.path.join(docs, to))
    elif what == "folder-edit":  # a tagger, an editor, a checkout
        f = r.choice(folders)
        for p in files:
            if p.startswith(f + "/") and not p.endswith(".bin"):
                pc.write(p, contents(r, ext(p)))
    elif what == "folder-move":
        f = r.choice(folders)
        os.rename(os.path.join(docs, f), os.path.join(docs, "moved%d" % pc.n))
    elif what == "import":
        e = r.choice(("jpg", "mp4", "mp3"))
        for i in range(r.randint(10, 60)):
            pc.write("import%d/p%d.%s" % (pc.n, i, e), contents(r, e))
    elif what == "tidy":  # some out, others in
        f = r.choice(folders)
        for p in files:
            if p.startswith(f + "/") and r.random() < .6:
                os.remove(os.path.join(docs, p))
        for i in range(r.randint(1, 20)):
            pc.write("%s/tidy%d-%d.pdf" % (f, pc.n, i), contents(r, "pdf"))
    elif what == "back" and pc.past:
        p, b = r.choice(sorted(pc.past.items()))
        pc.write(p, r.choice(b))
    for p, b in tree(docs).items():
        if b not in pc.past.setdefault(p, []):
            pc.past[p].append(b)


def backup(pc, r, to):
    """1 it went through, 2 after the person's yes to many changes, 0 refused."""
    pc.run("scan", pc.db, ok=(0, 2))
    pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
    pc.run("backup", pc.db, *(pc.at[d] for d in to), ok=(0, 2, 5))
    if pc.code == 0:
        pc.held |= set(tree(pc.docs).values())
        return 1
    if pc.attack and r.random() < .6:
        return 0
    pc.run("backup", pc.db, *(pc.at[d] for d in to), "--accept-changes")
    pc.yes += 1
    pc.held |= set(tree(pc.docs).values())
    return 2


def story(seed):
    r = random.Random(seed)
    kinds = [r.choice(("plain", "plain", "plain", "enc", "hide")) for _ in range(2)]
    pc = PC(CLI, WORK, "s%d" % seed, red=kinds[0], blue=kinds[1], seed=seed)
    yield pc
    pc.attack, pc.yes, pc.past, pc.held = seed % 2 == 1, 0, {}, set()  # held: what a drive has
    pc.fill(r.randint(24, 200), folders=r.randint(3, 9))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    for p, b in tree(pc.docs).items():
        pc.past[p] = [b]
        pc.held.add(b)
    away = None
    for _ in range(r.randint(3, 9)):
        pc.days(r.randint(1, 6))
        for _ in range(r.randint(1, 3)):
            ordinary(pc, r)
        if r.random() < .3:
            if away:
                pc.back(away)
                away = None
            else:
                away = r.choice(("Red", "Blue"))
                pc.away(away)
        here = [d for d in ("Red", "Blue") if d != away]
        backup(pc, r, here if r.random() < .5 else [r.choice(here)])
    here = [d for d in ("Red", "Blue") if d != away]
    hit, bad, lost = {}, set(), set()
    if pc.attack:
        pc.yes = 0
        way = r.choice(("inplace", "rename"))
        good = tree(pc.docs)
        backup(pc, r, here)
        order = sorted(good)
        r.shuffle(order)
        shares = r.choice(([1.0], [.08, .3, 1.0], [.05, .1, .15, .8], [.3, .3], [.12], [.15, .15]))
        for share in shares:
            n = min(len(order), max(4, int(share * len(good))))
            now, order = order[:n], order[n:]
            before = tree(pc.docs)
            now = [p for p in now if p in before]
            pc.hit(now, way)
            after = tree(pc.docs)
            fresh = {after[p if way == "inplace" else p + ".locked"] for p in now}
            hit.update({p: good[p] for p in now})
            if backup(pc, r, here):
                bad |= fresh
            else:
                lost |= fresh
            pc.days(r.choice((.3, 1)))
            if r.random() < .3:
                ordinary(pc, random.Random(seed + 1))
                hit = {p: b for p, b in hit.items() if p in good}
    last = tree(pc.docs)
    if not pc.attack:
        backup(pc, r, here)
    if away:
        pc.back(away)
    pc.days(1)
    pc.lose_pc()
    first = r.choice(("Red", "Blue"))
    other = "Blue" if first == "Red" else "Red"
    pc.away(other)
    said = pc.run("recover", pc.at[first], pc.db)
    told, silent = bool(SAYS.search(said)), not pc.attack and not pc.yes
    if silent:
        expect("the recovery is told of no change of many files", not told)
    if r.random() < .8:
        date = BEFORE.search(said) if pc.attack else None
        said = pc.run("restore", pc.db, pc.docs, *(("--before", date[1]) if date else ()), ok=(0, 2))
        told |= bool(SAYS.search(said))
        if silent:
            expect("the restore is told of no change of many files", not SAYS.search(said))
        pc.back(other)
        said = pc.run("take-in", pc.db, other)
        told |= bool(SAYS.search(said))
    else:
        pc.back(other)
        said = pc.run("take-in", pc.db, other)
        told |= bool(SAYS.search(said))
        said2 = pc.run("restore", pc.db, pc.p("look"), ok=(0, 2))
        shutil.rmtree(pc.p("look"), ignore_errors=True)
        date = (BEFORE.search(said) or BEFORE.search(said2)) if pc.attack else None
        said += said2 + pc.run("restore", pc.db, pc.docs, *(("--before", date[1]) if date else ()), ok=(0, 2))
        told |= bool(SAYS.search(said))
    had = tree(pc.docs)
    said += pc.run("catch-up", pc.db, ok=(0, 2))
    if silent:
        expect("nothing is told of a change of many files", not SAYS.search(said) and "changed or gone at once" not in said)
    if "--before-change" in said:
        now = tree(pc.docs)
        expect("no encrypted file came with the catch-up", not [p for p in now if now[p] in bad and had.get(p) != now[p]])
        pc.run("catch-up", pc.db, "--before-change" if pc.attack else "--accept-changes", ok=(0, 2))
    pc.run("scan", pc.db, ok=(0, 2))
    pc.run("catch-up", pc.db, ok=(0, 2))
    now = tree(pc.docs)
    pc.told, pc.bad = told, len(bad)
    if not pc.attack:
        same("in the end", last, {p: b for p, b in now.items() if p in last})
        # What was deleted meanwhile is named, and is the person's to delete.
        extra = [p for p in now if p not in last]
        expect("what is there though deleted is said: %s" % extra[:5], not extra or "deleted before the last backup" in said)
    elif len(bad) >= 10:
        expect("the change is told of (%d encrypted files on the drives)" % len(bad), told)
        left = [p for p in now if now[p] in bad]
        expect("no encrypted file is on the new PC: %s" % left[:5], not left)
        # Under the name of its folder since, or as it was earlier: the way
        # back can begin before an earlier edit of the person's own.
        there, ever = set(now.values()), {b for v in pc.past.values() for b in v}
        gone = [p for p, b in hit.items() if b in pc.held and b not in there and now.get(p) not in ever]
        # A new one that looks like nothing known, from the scan at which the
        # way back begins, may be of the change: it is said and listed.
        if gone and "new with that change" in "".join(pc.log):
            listed = pc.run("deleted", pc.db)
            gone = [p for p in gone if not (p.endswith((".bin", ".sav")) and "Docs/%s (" % p in listed)]
        # A first wave of a few: said by the restore, with the date before it.
        few = re.search(r"not in it: (\d+) files? that", "".join(pc.log))
        expect("each file hit is as before: %s" % gone[:5], not gone or (few and len(gone) <= int(few[1])))
    for p, b in now.items():
        expect("%s holds nothing from nowhere" % p, b in lost or b in bad or any(b in v for v in pc.past.values()))


def main():
    seeds = []
    for a in sys.argv[3:]:
        if not a.startswith("--"):
            lo, _, hi = a.partition("-")
            seeds += range(int(lo), int(hi or lo) + 1)
    os.makedirs(WORK, exist_ok=True)
    n = {"quiet": 0, "quiet, told": 0, "quiet after a yes": 0, "attack": 0, "attack, told": 0, "attack of few": 0, "failed": 0}
    for seed in seeds or range(8):
        pcs = []
        try:
            for pc in story(seed):
                pcs.append(pc)
            pc = pcs[-1]
            if pc.attack:
                n["attack"] += 1
                n["attack, told"] += pc.told
                n["attack of few"] += pc.bad < 10
            else:
                n["quiet after a yes" if pc.yes else "quiet"] += 1
                n["quiet, told"] += pc.told and not pc.yes
        except Wrong as e:
            n["failed"] += 1
            print("FAIL seed %d: %s" % (seed, e), flush=True)
            if pcs and (KEEP or len(seeds) < 3):
                print("\n".join(pcs[-1].log)[-60000:], flush=True)
        for pc in pcs:
            if not KEEP:
                shutil.rmtree(pc.t, ignore_errors=True)
    print(", ".join("%s: %d" % kv for kv in n.items()))
    return 1 if n["failed"] else 0


if __name__ == "__main__":
    sys.exit(main())
