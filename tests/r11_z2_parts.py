#!/usr/bin/env python3
"""An attack that leaves the first bytes of the files, or every other block of them.

The mark that a type of file begins with says nothing of what follows it. Of made-up
files with the insides of real ones, some are overwritten with random bytes but for
their first 5, 16, 100 or 5000 bytes or every other block, in place or with an ending
behind their name; the person changes a few in the same scan. Then:
 - it is told, also where few files were hit;
 - each file that was hit comes back as before, by --before-change and by --changed;
 - what is encrypted and cannot be told is named, never called the person's own work,
   and the restore is no plain success;
 - the person's own changes are there in their newest version, or named.
And jobs that a person does, with as many files, are not said to look encrypted.

Run as  r11_z2_parts.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import OPAQUE, PC, Wrong, contents, expect, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
TOLD = ("jpg", "png", "pdf", "docx", "mp3", "txt", "csv")  # with 14000 bytes of picture, sound or text in each
UNTOLD = ("gz", "heic", "mp4")
WAYS = [(way, keep, every) for way in ("inplace", "rename") for keep, every in ((0, 0), (5, 0), (16, 0), (100, 0), (5000, 0), (0, 4096))]


def make(r, ext):
    return contents(r, ext, 14000)


def begun(name, types, n):
    pc = PC(CLI, WORK, name)
    pc.fill(n, types=types, make=make)
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(6)
    return pc


def own_work(said):
    return set(re.findall(r"Docs/([^,\s]+)", " ".join(re.findall("own work.*", said))))


def attack(way, keep, every, n):
    """n of sixty, three edited by the person, two of which it cannot be told."""
    pc = begun("a-%s-%d-%d-%d" % (way, keep, every, n), TOLD, 60)
    for i, e in enumerate(UNTOLD * 2):
        pc.write("more/u%d.%s" % (i, e), make(pc.r, e))
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(6)
    good = tree(pc.docs)
    told = sorted(p for p in good if not p.endswith(OPAQUE))
    pc.r.shuffle(told)
    hit, mine = told[:n], told[n:n + 3]
    unsure = [p for p in good if p.endswith(OPAQUE)][:2]
    pc.hit(hit + unsure, way, keep, every)
    bad = set(tree(pc.docs).values()) - set(good.values())
    for p in mine:
        good[p] = make(pc.r, p.rsplit(".", 1)[-1])
        pc.write(p, good[p])
    pc.run("scan", pc.db, ok=(0, 2))

    def right(what, said, got, all_there):
        for p in hit + unsure:
            expect("%s: %s is as before" % (what, p), got.get(p) == good[p] or (p in unsure and "Docs/" + p in said))
        for p in mine if all_there else [p for p in mine if p in got]:
            expect("%s: %s is as the person left it, or named" % (what, p), got.get(p) == good[p] or "Docs/" + p in said)
        for p in set(good) - set(hit) - set(unsure) - set(mine) if all_there else ():
            expect("%s: %s is there" % (what, p), got.get(p) == good[p])
        left = [p for p in got if got[p] in bad and "Docs/" + p not in said]
        expect("%s: what is encrypted is named: %s" % (what, left), not left)
        wrong = [p for p in own_work(said) if got.get(p) in bad]
        expect("%s: nothing encrypted is called own work: %s" % (what, wrong), not wrong)

    # Before a backup had it: the two ways back agree.
    got, said = pc.restored("--before-change")
    right("before a backup, --before-change", said, got, True)
    expect("it is no plain success", pc.code == 2)
    got2, said2 = pc.restored("--changed")
    right("before a backup, --changed", said2 + pc.run("changed", pc.db), got2, False)
    differ = [p for p in got2 if p in got and got2[p] != got[p] and "Docs/" + p not in said + said2]
    expect("--changed and --before-change bring the same: %s" % differ, not differ)
    said = pc.run("backup", pc.db, "--plugged", ok=(5,) if n >= 10 else (0,))
    if n >= 10:
        expect("the backup says why it stops", "ransomware" in said)
        return pc
    # And after one had, as they were too few for it to ask.
    pc.days(1)
    got, said = pc.restored()
    expect("a restore of the newest says what it brings", pc.code == 2 and "--before-change" in said)
    wrong = [p for p in own_work(said) if got.get(p) in bad]
    expect("nothing encrypted is called own work: %s" % wrong, not wrong)
    got, said = pc.restored("--before-change")
    right("after a backup, --before-change", said, got, True)
    pc.lose_pc()
    pc.run("recover", pc.at["Red"], pc.db)
    got, said = pc.restored("--before-change")
    right("on a new PC, --before-change", said, got, True)
    return pc


def cut_short(r, e):
    return make(r, e)[:9000]


def odd(r, e):
    b = bytearray(make(r, e))
    b[-2000:] = bytes(2000)
    return bytes(b)


JOBS = {  # what they were, what they are, the name after
    "edited": (TOLD, make, None), "cut-short": (("jpg", "png", "pdf", "docx", "mp3"), cut_short, None), "zeros-behind": (("jpg", "png", "pdf", "docx", "mp3"), odd, None),
    "packed": (("txt", "csv", "pdf"), lambda r, e: make(r, "gz"), ".gz"), "copies": (TOLD, make, ".bak"),
    "films": (("mp4", "heic", "gz"), make, None),
}


def job(name):
    """Twelve files of a job, of sixty: nothing says that they look encrypted."""
    types, after, more = JOBS[name]
    pc = begun("j-" + name, types, 60)
    files = sorted(tree(pc.docs))
    for p in files[::5]:
        data = after(pc.r, p.rsplit(".", 1)[-1])
        if more:
            os.remove(os.path.join(pc.docs, p))
        pc.write(p + (more or ""), data)
    said = pc.run("backup", pc.db, "--plugged", "--scan")
    got, more = pc.restored()
    expect("the restore is right", got == tree(pc.docs) and pc.code == 0)
    expect("nothing looks encrypted", "encrypt" not in said + more and "ransom" not in said + more)
    return pc


def main():
    stories = {"%s-%d-%d-%d" % (*w, n): (attack, (*w, n)) for w in WAYS for n in (12, 6)}
    stories.update({"job-" + n: (job, (n,)) for n in JOBS})
    failed = 0
    for name, (f, args) in stories.items():
        if ONLY and not any(o in name for o in ONLY):
            continue
        try:
            pc = f(*args)
            print("ok   " + name, flush=True)
            if not KEEP:
                shutil.rmtree(pc.t, ignore_errors=True)
        except Wrong as e:
            failed += 1
            print("FAIL %s: %s" % (name, e), flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    os.makedirs(WORK, exist_ok=True)
    sys.exit(main())
