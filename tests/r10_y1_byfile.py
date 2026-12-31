#!/usr/bin/env python3
"""A change of many files at once is told file by file, by what each holds.

Which files something encrypted, and which the person worked on, the contents
say, not the scan that found them: also where one scan found both, where the
first or the last few were too few for a warning, and after the database was
recovered from a drive. After the restore that is offered nothing puts back
what the change left, and what the person changed is there in its newest
version, or is named.

Run as  r10_y1_byfile.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import BEFORE, PC, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
STORIES = {}


def story(*args):
    def add(f):
        for a in args or [()]:
            a = a if isinstance(a, tuple) else (a,)
            STORIES["-".join([f.__name__.replace("_", "-")] + [str(x) for x in a])] = lambda f=f, a=a: f("-".join([f.__name__] + [str(x) for x in a]), *a)
        return f
    return add


def begun(name, n, types=None):
    pc = PC(CLI, WORK, name)
    pc.fill(n, **({"types": types} if types else {}))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(6)
    pc.good, pc.left = tree(pc.docs), sorted(tree(pc.docs))
    pc.r.shuffle(pc.left)
    return pc


def wave(pc, n, way="inplace", own=0, yes=False):
    """n files are encrypted and own others edited, and one scan finds both."""
    hit, mine, pc.left = pc.left[:n], pc.left[n:n + own], pc.left[n + own:]
    pc.hit(hit, way)
    for p in mine:
        pc.good[p] = contents(pc.r, p.rsplit(".", 1)[-1])
        pc.write(p, pc.good[p])
    pc.run("scan", pc.db, ok=(0, 2))
    pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
    pc.run("backup", pc.db, "--plugged", ok=(0, 5))
    held = pc.code == 5
    if held and yes:
        pc.run("backup", pc.db, "--plugged", "--accept-changes")
    pc.days(1)
    return hit, mine, held


def recovered(pc):
    pc.lose_pc()
    return pc.run("recover", pc.at["Red"], pc.db)


def named(what, files, said):
    missing = [p for p in files if "Docs/" + p not in said]
    expect("%s: %s are named" % (what, missing), not missing)


def settled(pc, what):
    """What anybody does next: a scan, and what it offers."""
    said = pc.run("scan", pc.db, ok=(0, 2)) + pc.run("catch-up", pc.db, ok=(0, 2))
    same(what + ", and after a scan and catch-up", pc.good, tree(pc.docs))
    return said


# k: a last wave of one or two files, after a right restore

@story(("inplace", "date"), ("inplace", "change"), ("rename", "date"), ("rename", "change"))
def last_few(name, way, how):
    pc = begun(name, 60)
    yield pc
    wave(pc, 12, way)
    wave(pc, 2, way)
    said = recovered(pc)
    date = BEFORE.search(said)
    expect("the way back is offered", date and (how == "date" or "--before-change" in said))
    pc.run("restore", pc.db, pc.docs, *(("--before", date[1]) if how == "date" else ("--before-change",)))
    same("after the restore", pc.good, tree(pc.docs))
    settled(pc, "after the restore")


@story("inplace", "rename")
def catch_up_only(name, way):
    """The files on the PC are good, the database comes from the drive."""
    pc = begun(name, 60)
    yield pc
    wave(pc, 12, way)
    wave(pc, 1, way)
    recovered(pc)
    for p, b in pc.good.items():
        pc.write(p, b)
    pc.run("scan", pc.db, ok=(0, 2))
    settled(pc, "with the good files here")
    pc.run("catch-up", pc.db, "--before-change", ok=(0, 2))
    settled(pc, "and with catch-up --before-change")


# the first few, encrypted before anything warned

@story((45, 400, 1000, "inplace"), (5, 40, 120, "inplace"), (1, 45, 120, "rename"), (9, 60, 120, "rename"), (1, 45, 120, "inplace"))
def first_few(name, head, body, files, way):
    pc = begun(name, files)
    yield pc
    first, _, held = wave(pc, head, way)
    expect("the first few raise no warning", not held)
    hit, _, held = wave(pc, body, way)
    expect("the rest do", held)
    got, said = pc.restored("--changed")
    same("restore --changed", {p: pc.good[p] for p in first + hit}, got)
    said = pc.run("changed", pc.db)
    named("changed", first, said)
    got, said = pc.restored("--before-change")
    same("restore --before-change", pc.good, got)
    named("the restore", first + hit, said)


@story((9, 1), (3, 1), (9, 5))
def on_a_new_pc(name, files, waves):
    """No change is known: files too few for a warning, or a few each week."""
    pc = begun(name, 300 if waves > 1 else 120)
    yield pc
    hit = []
    for _ in range(waves):
        hit += wave(pc, files)[0]
        pc.days(7)
    recovered(pc)
    got, said = pc.restored()
    expect("no plain success", pc.code == 2)
    expect("it says how many", re.search(r"\b%d files" % len(hit), said))
    expect("and how to get them as they were", "--before-change" in said)
    plan = pc.run("restore-plan", pc.db, ok=(0, 2))
    expect("restore-plan says so before", re.search(r"\b%d files" % len(hit), plan) and "--before-change" in plan)
    pc.run("restore", pc.db, pc.docs, "--before-change", ok=(0, 2))
    same("after the restore", pc.good, tree(pc.docs))
    settled(pc, "after the restore")


# the person's own work, in the scan that found the change

@story("inplace", "rename")
def own_work(name, way):
    pc = begun(name, 100)
    yield pc
    hit, mine, held = wave(pc, 12, way, own=5)
    expect("under the warning", not held)
    said = recovered(pc)
    expect("12 files are said to look encrypted, not 17", re.search(r"\b12 files were rewritten or replaced", said))
    named("the own work", mine, said)
    # 2 where it cannot be told of the own work that it is that: it is named, and there.
    named("the own work", mine, pc.run("restore", pc.db, pc.docs, "--before-change", ok=(0, 2)))
    same("after the restore", pc.good, tree(pc.docs))
    settled(pc, "after the restore")


def older_own_is_named(name):
    """Everything as at a date: the own work is older then, and is named."""
    pc = begun(name, 100)
    yield pc
    was = tree(pc.docs)
    _, mine, _ = wave(pc, 12, own=5)
    date = BEFORE.search(recovered(pc))[1]
    said = pc.run("restore", pc.db, pc.docs, "--before", date, ok=(0, 2))
    same("as at that date", was, tree(pc.docs))
    named("what is newer", mine, said)
    expect("and how to have it", "--before-change --before" in said)


STORIES["older-own-is-named"] = lambda: older_own_is_named("older_own")


@story("inplace", "rename")
def own_work_on_the_same_pc(name, way):
    """What the scan that warned found goes back whole: who changed a file in it that can still be read, nobody can
    tell. It is named, and said where the newer version is."""
    pc = begun(name, 100)
    yield pc
    was = dict(pc.good)
    hit, mine, held = wave(pc, 40, way, own=5)
    expect("held back", held)
    got, said = pc.restored("--changed")
    same("restore --changed: all that raised the warning", {p: was[p] for p in hit + mine}, got)
    got, said = pc.restored("--before-change")
    same("restore --before-change", was, got)
    named("the person's work", mine, said)
    expect("and where its newer version is", pc.code == 2 and "newer version" in said and "versions shows whether a drive has it" in said)


def accepted(name):
    pc = begun(name, 100)
    yield pc
    was = dict(pc.good)
    _, mine, _ = wave(pc, 40, own=5, yes=True)
    newer = {p: pc.good[p] for p in mine}
    for what in ("after a yes too", "and with one more since"):
        got, said = pc.restored("--before-change")
        same(what, was, got)
        named(what + ", the person's work", mine, said)
        date = re.search(r'--before-change --before "([^"]+)" --not-sure', said)
        expect(what + ", there is a command for its newer version", date and pc.code == 2)
        got, _ = pc.restored("--before-change", "--before", date[1], "--not-sure")
        same(what + ", which brings just that", newer, got)
        wave(pc, 1)


STORIES["accepted"] = lambda: accepted("accepted")


# where it cannot be told

def unsure(name):
    pc = begun(name, 90, types=("txt", "jpg", "bin"))
    yield pc
    bins = [p for p in pc.left if p.endswith(".bin")]
    pc.left = [p for p in pc.left if p not in bins]
    pc.good[bins[0]] = contents(pc.r, "bin")  # the person's vault, say
    pc.write(bins[0], pc.good[bins[0]])
    pc.hit(bins[1:3], "inplace")
    wave(pc, 12)
    said = recovered(pc)
    said += pc.run("restore", pc.db, pc.docs, "--before-change", ok=(0, 2))
    got = tree(pc.docs)
    same("those that can be told", {p: b for p, b in pc.good.items() if p != bins[0]}, {p: b for p, b in got.items() if p != bins[0]})
    named("those that cannot", bins[:3], said)


STORIES["unsure"] = lambda: unsure("unsure")


# no word where there is nothing to say

@story(1, 2, 3)
def by_oneself(name, n):
    pc = begun(name, 60)
    yield pc
    wave(pc, n)
    now = tree(pc.docs)
    recovered(pc)
    got, said = pc.restored()
    same("what was there last", now, got)
    expect("one or two are nothing to speak of; three are named", ("encrypted" in said) == (n >= 3) and pc.code == (2 if n >= 3 else 0))
    if n >= 3:
        pc.run("catch-up", pc.db, "--accept-changes", ok=(0, 2))
        got, said = pc.restored()
        same("still what was there last", now, got)
        expect("said to be one's own, it is not asked about again", "NOTE" not in said and "You said on" in said and pc.code == 0)


def main():
    os.makedirs(WORK, exist_ok=True)
    failed = 0
    for name, run in STORIES.items():
        if ONLY and not any(o in name for o in ONLY):
            continue
        pcs = []
        try:
            for pc in run():
                pcs.append(pc)
            print("ok   " + name, flush=True)
        except Wrong as e:
            failed += 1
            print("FAIL %s: %s" % (name, e), flush=True)
            if pcs:
                print("\n".join(pcs[-1].log)[-5000:], flush=True)
        for pc in pcs:
            if not KEEP:
                shutil.rmtree(pc.t, ignore_errors=True)
    print("%d failed" % failed if failed else "all as they should be")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
