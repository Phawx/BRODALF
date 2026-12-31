#!/usr/bin/env python3
"""What a person encrypted, and an attack later: undoing the attack brings back what
every file held just before it, whatever that looks like.

A person encrypts some of the files (gpg, age, 7z, in place), or puts vaults beside
them in a week in which much was tidied away and says that this was right; works on;
and weeks or days later something encrypts files. Each restore that BRODALF then offers,
and each that the person can ask for, gives every file in its newest good state, or
names it. An older event is undone only by its own date. And as a net below it: a
file that is to come back and does not is named, and the restore is no success.

Run as  r12_a1_own.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import PC, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
WAY = re.compile(r"brodalf-cli restore \S+ <folder to restore to> (--(?:before-change|changed|before)(?: --before)?(?: \"[^\"]+\")?)$", re.M)


def locked(r, how, was=b""):
    """What a program of the person's leaves."""
    if how == "gpg":
        return b"\x8c\x0d\x04" + r.randbytes(5000)
    if how == "age":
        return b"age-encryption.org/v1\n-> X25519 abcdefgh\n" + r.randbytes(5000)
    if how == "7z":
        return b"7z\xbc\xaf\x27\x1c\0\4" + r.randbytes(5000)
    return r.randbytes(5000)  # in place


def own(pc, n, how):
    """The person encrypts the first n files of Private: their names since."""
    now = []
    for i in range(n):
        p = "Private/paper%02d.txt" % i
        to = p if how == "inplace" else p + "." + how
        pc.write(to, locked(pc.r, how))
        if to != p:
            os.remove(os.path.join(pc.docs, p))
        now.append(to)
    return now


def begun(name, n=20, files=80):
    pc = PC(CLI, WORK, name)
    pc.fill(files)
    for i in range(n):
        pc.write("Private/paper%02d.txt" % i, contents(pc.r, "txt"))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(7)
    return pc


def backup(pc, yes=True):
    pc.run("backup", pc.db, "--plugged", "--scan", ok=(0, 2, 5))
    code = pc.code
    if pc.code == 2:  # so many have new names that it is asked whether that is the folder
        pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
        pc.run("backup", pc.db, "--plugged", ok=(0, 5))
        code = pc.code
    if code == 5 and yes:
        pc.run("backup", pc.db, "--plugged", "--scan", "--accept-changes")
    return code


def attack(pc, files, way, keep=0):
    pc.hit(files, way, keep)
    return set(tree(pc.docs).values())


def check(what, good, bad, got, said, whole=True):
    """Every file in its newest good state, or named; nothing encrypted that is not named."""
    said = re.sub(r"(?m)^.*own work.*$", "", said)  # what is said to be the person's is not named as lost
    lost = [p for p in good if got.get(p) != good[p] and "Docs/" + p not in said and (whole or p in got)]
    expect("%s: every file is as it was last, or named: %s" % (what, [(p, "missing" if p not in got else "encrypted" if got[p] in bad else "older") for p in lost[:4]]), not lost)
    left = [p for p in got if got[p] in bad and "Docs/" + p not in said]
    expect("%s: what is encrypted is named: %s" % (what, left[:4]), not left)


def all_ways(pc, good, bad, exact=True):
    """The plain restore, and every way back that it, `changed` and the ways themselves name. exact: the
    first of them brings every file."""
    said = pc.restored(ok=(0, 2, 1))[1] + pc.run("changed", pc.db, ok=(0, 2))
    todo, seen = [["--before-change"], ["--changed"]], []
    first = True
    while todo:
        a = todo.pop(0)
        if a in seen:
            continue
        seen.append(a)
        got, words = pc.restored(*a, ok=(0, 1, 2))
        whole = a[0] == "--before-change"
        if a[0] == "--before":
            continue  # everything as then: another question
        check(" ".join(a), good, bad, got, words + said if not whole else words, whole)
        if first and exact:
            same("restore --before-change", good, {p: b for p, b in got.items() if p in good})
        first = False
        for w in WAY.findall(said if len(seen) == 1 else words):
            m = re.match(r'(--\S+)(?: (--before) "([^"]+)"| "([^"]+)")?$', w)
            todo.append([x for x in (m[1], m[2], m[3] or m[4]) if x])
    return seen


# the finding: own encryption, then an attack

def own_then(name, how, n, gap, way, share, yes, edited, told):
    pc = begun(name, n)
    mine = own(pc, n, how)
    backup(pc)
    if told:
        pc.run("catch-up", pc.db, "--accept-changes", ok=(0, 2))
    if edited:
        pc.days(5)
        for p in mine:
            pc.write(p, locked(pc.r, how))
        backup(pc)
    for _ in range(3):
        pc.days(gap / 4 if not edited else (gap - 5) / 4)
        pc.write("d0/new%d.txt" % pc.r.randrange(10 ** 6), contents(pc.r, "txt"))
        backup(pc)
    pc.days(gap / 4)
    good = tree(pc.docs)
    order = sorted(p for p in good if p not in mine)
    pc.r.shuffle(order)
    attack(pc, (order[:max(4, int(share * len(order)))] if share < 1 else order) + mine, way)
    bad = set(tree(pc.docs).values()) - set(good.values())
    code = backup(pc, yes)
    all_ways(pc, good, bad)
    got, said = pc.restored("--before-change", "--path", "Private")
    same("--path with --before-change", {p[8:]: good[p] for p in mine}, {p.split("/")[-1]: b for p, b in got.items()})
    expect("the plain files do not come back in their place", not [p for p in got if p.endswith(".txt") and p not in mine])
    if code == 0 or yes:  # and on a new PC, back where they were
        pc.lose_pc()
        pc.run("recover", pc.at["Red"], pc.db)
        said = pc.run("restore", pc.db, pc.docs, "--before-change", ok=(0, 2))
        same("on a new PC", good, tree(pc.docs))
        said = pc.run("scan", pc.db, ok=(0, 2))
        expect("the next scan has nothing against the good files", "only an older version" not in said and "deleted from their folders" not in said)
    return pc


# a vault, first backed up with a big job of the person's

def vaults(name, gap, way, kind):
    pc = begun(name, 0)
    files = sorted(tree(pc.docs))
    for p in files[::5] + files[1::5]:  # two in five
        os.remove(os.path.join(pc.docs, p))
    for i in range(3):
        pc.write("d1/vault%d.%s" % (i, kind), contents(pc.r, kind))
    backup(pc)
    if gap:
        pc.days(gap / 2)
        pc.write("d0/later.txt", contents(pc.r, "txt"))
        backup(pc)
    pc.days(gap / 2 + 1)
    good = tree(pc.docs)
    attack(pc, sorted(good), way)
    bad = set(tree(pc.docs).values()) - set(good.values())
    backup(pc, yes=False)
    all_ways(pc, good, bad, exact=gap > 7)
    return pc


# own encryption and the attack, near one another

def one_scan(name, way):
    """One scan finds what the person encrypted and what the attack did."""
    pc = begun(name, 6)
    mine = own(pc, 6, "gpg")
    good = tree(pc.docs)
    order = sorted(p for p in good if p not in mine)
    pc.r.shuffle(order)
    attack(pc, order[:15], way)
    bad = set(tree(pc.docs).values()) - set(good.values())
    expect("too few to ask", backup(pc) == 0)
    all_ways(pc, good, bad)
    return pc


def own_after(name, how):
    """Few are hit, nobody notices, and the person encrypts a folder a few days later."""
    pc = begun(name, 6)
    good = tree(pc.docs)
    order = sorted(p for p in good if not p.startswith("Private"))
    pc.r.shuffle(order)
    attack(pc, order[:12], "inplace")
    bad = set(tree(pc.docs).values()) - set(good.values())
    backup(pc)
    pc.days(3)
    mine = own(pc, 6, how)
    now = tree(pc.docs)
    for i in range(6):
        good.pop("Private/paper%02d.txt" % i, None)
    good.update({p: now[p] for p in mine})
    backup(pc)
    pc.days(2)
    all_ways(pc, good, bad, exact=how != "inplace")  # one hand's work, as far as can be told: undone, and named
    return pc


def by_its_date(name):
    """Asked for that date, the own encryption is undone too, and each file left out is named."""
    pc = begun(name, 6)
    was = tree(pc.docs)
    mine = own(pc, 6, "gpg")
    backup(pc)
    pc.days(20)
    backup(pc)
    said = pc.restored()[1]
    way = re.search(r"--before-change --before \"([^\"]+)\"$", said, re.M)
    expect("the way back is offered, by its date", way)
    got, said = pc.restored("--before-change")
    same("without the date they stay as they are", tree(pc.docs), got)
    expect("and that is said", pc.code == 2 and all("Docs/" + p[:-4] in said for p in mine))
    got, said = pc.restored("--before-change", "--before", way[1])
    same("the plain files are back", was, got)
    expect("the encrypted ones are named", all("Docs/" + p in said for p in mine) and pc.code == 2)
    pc.run("catch-up", pc.db, "--accept-changes", ok=(0, 2))
    got, said = pc.restored()
    same("one's own, it is not spoken of", tree(pc.docs), got)
    expect("nor asked about", pc.code == 0 and "NOTE" not in said and "You said on" in said)
    return pc


def slow(name, way):
    """Three at a time, a week between: one attack, all of it undone."""
    pc = begun(name, 0, files=150)
    good = tree(pc.docs)
    order = sorted(good)
    pc.r.shuffle(order)
    for k in range(4):
        attack(pc, order[k * 9:k * 9 + 9], way)
        backup(pc)
        pc.days(6.5)
    bad = set(tree(pc.docs).values()) - set(good.values())
    all_ways(pc, good, bad)
    return pc


def second_wave(name):
    """Too few to ask, both times, and the second hits only files that nobody could read before
    either: they got the same new ending."""
    pc = begun(name, 0)
    for i in range(4):
        pc.write("d1/vault%d.hc" % i, contents(pc.r, "hc"))
    backup(pc)
    pc.days(20)
    backup(pc)
    good = tree(pc.docs)
    attack(pc, sorted(p for p in good if p.endswith(".txt"))[:4], "rename")
    expect("too few to ask", backup(pc) == 0)
    pc.days(.1)
    pc.write("d0/mine.txt", contents(pc.r, "txt"))
    good["d0/mine.txt"] = tree(pc.docs)["d0/mine.txt"]
    attack(pc, ["d1/vault%d.hc" % i for i in range(4)], "rename")
    os.remove(os.path.join(pc.docs, "d2", sorted(p for p in good if p.startswith("d2/") and p in tree(pc.docs))[0][3:]))
    gone = [p for p in good if p.startswith("d2/") and p not in tree(pc.docs) and p + ".locked" not in tree(pc.docs)]
    for p in gone:
        good.pop(p)
    expect("nor now", backup(pc) == 0)
    bad = {b for b in tree(pc.docs).values() if b not in good.values()}
    all_ways(pc, good, bad)
    said = pc.restored("--before-change")[1]
    expect("what the person deleted is not said to be in it, and that is no plain success", all("Docs/%s: it was there before" % p in said for p in gone) and pc.code == 2)
    return pc


def unanswered(name):
    """An attack that BRODALF warned of and nobody answered, then own encryption: undone by its date, that
    leaves the attack, and says so."""
    pc = begun(name, 6)
    good = tree(pc.docs)
    hit = sorted(p for p in good if p.startswith("d"))
    for part in (hit[::4], hit[1::4]):
        attack(pc, part, "rename")
        pc.run("backup", pc.db, pc.at["Red"], "--scan", ok=(0, 5))
        pc.days(1)
    pc.days(9)
    own(pc, 6, "gpg")
    pc.run("backup", pc.db, "--plugged", "--scan", ok=(0, 2, 5))
    if pc.code == 2:
        pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
        pc.run("backup", pc.db, "--plugged", ok=(0, 2, 5))
    if pc.code == 5:
        return pc  # the drives hold nothing of the later one
    bad = set(tree(pc.docs).values()) - set(good.values())
    said = pc.restored("--before-change")[1]
    way = re.search(r"--before-change --before \"([^\"]+)\"$", said, re.M)
    expect("the own one is offered by its date", way)
    got, said = pc.restored("--before-change", "--before", way[1])
    left = [p for p in hit[::4] + hit[1::4] if p + ".locked" in got]
    expect("the attack is left in it (%d)" % len(left), left)
    expect("that is said, file by file", "not undone in this" in said and all("Docs/" + p in said for p in left) and pc.code == 2)
    pc.n_out += 1
    said = pc.run("restore", pc.db, pc.p("out%d" % pc.n_out), "--before-change", "--before", way[1], "--json", ok=(2,))
    expect("in JSON too", "files_of_a_change_of_many_not_undone" in said or "files_look_encrypted_of_another_change" in said)
    return pc


def two_only(name):
    """A big job of the person's, and weeks later two files are hit: too few to speak of a change, but
    they are not called the person's own work without a word on what they look like."""
    pc = begun(name, 0)
    files = sorted(tree(pc.docs))
    for p in files[::2]:
        os.remove(os.path.join(pc.docs, p))
    backup(pc)
    pc.days(20)
    left = sorted(p for p in tree(pc.docs) if p.endswith(".txt"))
    for p in left[5:14]:
        pc.write(p, contents(pc.r, "txt"))
    attack(pc, left[-2:], "inplace")
    backup(pc)
    said = pc.restored("--before-change")[1]
    expect("both are said to look encrypted", all("Docs/%s (looks encrypted)" % p in said for p in left[-2:]) and said.count("(looks encrypted)") == 2)
    return pc


def twice(name):
    """An attack that was undone, and months later another."""
    pc = begun(name, 6)
    for _ in range(2):
        good = tree(pc.docs)
        attack(pc, sorted(good), "inplace")
        bad = set(tree(pc.docs).values()) - set(good.values())
        expect("held back", backup(pc, yes=False) == 5)
        all_ways(pc, good, bad)
        got = pc.restored("--before-change")[0]
        for p, b in got.items():
            pc.write(p, b)
        backup(pc)
        pc.days(12)
        backup(pc)
        mine = [p for p in good if p.startswith("Private")]
        if not mine[0].endswith(".gpg"):
            own(pc, 6, "gpg")
            backup(pc)
            pc.days(12)
            backup(pc)
    return pc


# the net

def net(name, what):
    """A file that BRODALF loses on the way, by a mistake of its own: never in silence."""
    pc = begun(name, 6)
    good = tree(pc.docs)
    attack(pc, sorted(good), "inplace")
    backup(pc, yes=False)
    if what == "dated":
        way = ["--before", re.search(r"2\d\d\d-\d\d-\d\d \d\d:\d\d", pc.run("changed", pc.db, ok=(0, 2)))[0]]
    else:
        way = {"plain": [], "change": ["--before-change"], "changed": ["--changed"], "path": ["--before-change", "--path", "Private"]}[what]
    for hook in ("BRODALF_TEST_RESTORE_FORGETS", "BRODALF_TEST_RESTORE_PICKS_NOT") if what in ("change", "path") else ("BRODALF_TEST_RESTORE_FORGETS",):
        pc.n_out += 1
        to = pc.p("out%d" % pc.n_out)
        said = pc.run("restore", pc.db, to, *way, ok=None, more={hook: "2"})
        got = tree(to)
        want = len(good) if what != "path" else 6
        expect("%s: one file is missing (%d of %d)" % (hook, len(got), want), len(got) == want - 1)
        expect("%s: it is no success" % hook, pc.code == 2)
        gone = [p for p in good if p not in got and (what != "path" or p.startswith("Private")) and p.split("/")[-1] not in {q.split("/")[-1] for q in got}]
        expect("%s: the file is named" % hook, len(gone) == 1 and gone[0] in said and "BRODALF" in said)
    return pc


STORIES = {}
for a in (("gpg", 5, 60, "inplace", 1, False, False, False), ("gpg", 5, 60, "inplace", .15, True, False, False), ("gpg", 5, 60, "inplace", 1, True, False, False),
          ("gpg", 3, 20, "rename", 1, False, True, False), ("7z", 6, 14, "inplace", 1, False, False, False), ("age", 6, 20, "inplace", .15, True, True, True),
          ("gpg", 40, 14, "rename", .15, True, True, False), ("gpg", 40, 30, "inplace", 1, True, True, False), ("inplace", 6, 20, "inplace", 1, False, True, False),
          ("inplace", 40, 14, "rename", .15, True, False, False), ("inplace", 6, 34, "inplace", .15, True, False, True), ("gpg", 2, 60, "inplace", .15, True, True, False)):
    STORIES["own-%s-%d-%dd-%s-%s-%s%s%s" % (a[0], a[1], a[2], a[3], "all" if a[4] == 1 else "few", "yes" if a[5] else "held", "-edited" if a[6] else "", "-told" if a[7] else "")] = (own_then, a)
for a in ((0, "inplace", "bin"), (14, "inplace", "bin"), (60, "rename", "bin"), (60, "inplace", "sav")):
    STORIES["vaults-%d-%s-%s" % a] = (vaults, a)
STORIES.update({"one-scan-" + w: (one_scan, (w,)) for w in ("inplace", "rename")})
STORIES.update({"own-after-" + w: (own_after, (w,)) for w in ("gpg", "inplace")})
STORIES.update({"slow-" + w: (slow, (w,)) for w in ("inplace", "rename")})
STORIES.update({"second-wave": (second_wave, ()), "two-only": (two_only, ()), "unanswered": (unanswered, ())})
STORIES.update({"by-its-date": (by_its_date, ()), "twice": (twice, ())})
STORIES.update({"net-" + w: (net, (w,)) for w in ("plain", "change", "changed", "path", "dated")})


def main():
    os.makedirs(WORK, exist_ok=True)
    failed = 0
    for name, (f, a) in STORIES.items():
        if ONLY and not any(o in name for o in ONLY):
            continue
        try:
            pc = f(name, *a)
            print("ok   " + name, flush=True)
        except Wrong as e:
            failed += 1
            print("FAIL %s: %s" % (name, e), flush=True)
            continue
        if not KEEP:
            shutil.rmtree(pc.t, ignore_errors=True)
    print("%d failed" % failed if failed else "all as they should be")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
