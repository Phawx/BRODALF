#!/usr/bin/env python3
"""After an attack, what a restore leaves out it names, and what it says is so.

Made-up files, some of them written over with random bytes under names as an attack gives them: in two ways with
one ending, or a second time after all was put right; an album of which some photos have a twin elsewhere, in a
folder that is renamed too; files that a scan has seen and no drive has; a drive in a drawer, or lost; a copy made as
it began. And the person's own big job, that they said was theirs, with a letter in it that they encrypted.

 - every original that a drive holds is back, byte for byte, or is named, and then the restore ends with 2;
 - none of them is called the person's own work;
 - "as before" is said of as many files as are so, on the drives and in the folder restored to;
 - a way back is offered where a drive has something to bring back, and else not;
 - what the person answered for stays, whatever they encrypted among it.

Run as  r14_d2_whole.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import PC, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
END = ".zz9"
STORIES = {}


def story(*variants):
    def put(f):
        for v in variants or ((),):
            v = v if isinstance(v, tuple) else (v,)
            STORIES["-".join([f.__name__.replace("_", "-"), *map(str, v)])] = (f, v)
        return f
    return put


def begun(name, n=80, album=0, **more):
    pc = PC(CLI, WORK, name, **more)
    pc.fill(n)
    for i in range(album):
        pc.write("Album/IMG_%d.jpg" % i, contents(pc.r, "jpg"))
    pc.begin()
    backup(pc)
    pc.days(9)
    return pc


def backup(pc, yes=False):
    said = pc.run("backup", pc.db, "--plugged", "--scan", ok=(0, 2, 5))
    if yes:
        expect("it asks whether the change was theirs", pc.code == 5)
        said += pc.run("backup", pc.db, "--plugged", "--accept-changes", ok=(0, 2))
    return said


def turn(pc, files, how, folder=False):
    """Random bytes in the place of the files: <name>.zz9, <stem>.zz9 or <random>.zz9, in the folder with a new name too."""
    for p in files:
        top, name = os.path.split(p)
        new = {"name": name, "stem": name.rsplit(".", 1)[0], "random": pc.r.randbytes(8).hex()}[how] + END
        size = os.path.getsize(os.path.join(pc.docs, p))
        os.remove(os.path.join(pc.docs, p))
        pc.write("%s%s/%s" % (top, END if folder else "", new), pc.r.randbytes(size + 16))
    if folder:
        for top in {os.path.dirname(p) for p in files}:
            os.rmdir(os.path.join(pc.docs, top))


def put_right(pc, good):
    for p in set(tree(pc.docs)) - set(good):
        os.remove(os.path.join(pc.docs, p))
    for p, b in good.items():
        if tree(pc.docs).get(p) != b:
            pc.write(p, b)


def own_work(said):
    return "".join(re.findall(r"your own work.*(?:\n(?!  brodalf).*)?", said))


def undone(pc, good, *more, hit=()):
    """--before-change: every file as it was, and it is said of none that was hit that it is the person's own."""
    got, said = pc.restored("--before-change", *more)
    same("--before-change", good, got)
    expect("nothing of it is called own work: " + own_work(said), not any("Docs/" + p in own_work(said) for p in hit))
    return got, said


# an ending used in two ways, and an attack that comes back

@story(("random", "scans"), ("stem", "scans"), ("random", "one"), ("random", "turned"), ("stem", "turned"), ("random", "few"))
def two_ways(name, second, order):
    pc = begun(name)
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    ways = [("name", files[:8]), ("name", files[8:16]), (second, files[16:24]), (second, files[24:32])]
    if order == "turned":
        ways.reverse()
    if order == "few":
        ways = [("name", files[:3]), (second, files[3:13])]
    for how, some in ways:
        turn(pc, some, how)
        if order != "one":
            backup(pc)
            pc.days(1)
    backup(pc)
    undone(pc, good, hit=files[:32])
    return pc


@story("half", "all", "in-another-way", "months-later")
def it_comes_back(name, how):
    pc = begun(name)
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    turn(pc, files[:12], "name")
    backup(pc)
    undone(pc, good, hit=files[:12])
    put_right(pc, good)
    pc.days(1)
    backup(pc)
    pc.days(200 if how == "months-later" else 3)
    again = files[:12] if how == "all" else files[:6]
    turn(pc, again, "random" if how == "in-another-way" else "name")
    backup(pc)
    undone(pc, good, hit=again)
    return pc


@story()
def left_in_a_folder_not_scanned_before(name):
    """An ending that an attack left where no scan had been is no program's own when it comes elsewhere."""
    pc = begun(name)
    good = tree(pc.docs)
    for i in range(3):
        pc.write("New/%s%s" % (pc.r.randbytes(8).hex(), END), pc.r.randbytes(3000))
    backup(pc)
    pc.days(2)
    files = [p for p in sorted(good) if p[:2] in ("d1", "d2", "d3")][:12]
    turn(pc, files, "random")
    backup(pc)
    got, said = pc.restored("--before-change")
    same("--before-change", good, {p: b for p, b in got.items() if not p.startswith("New/")})
    expect("nothing of it is called own work", not own_work(said))
    return pc


# a twin elsewhere, and the folder with a new name

@story((4, "name"), (8, "name"), (4, "stem"), (8, "random"))
def twins(name, n, how):
    pc = PC(CLI, WORK, name)
    pc.fill(80)
    for i in range(8):
        pc.write("Album/IMG_%d.jpg" % i, contents(pc.r, "jpg"))
        if i < n:
            pc.write("Best of/IMG_%d.jpg" % i, tree(pc.docs)["Album/IMG_%d.jpg" % i])
    pc.begin()
    backup(pc)
    pc.days(9)
    good = tree(pc.docs)
    album = [p for p in sorted(good) if p.startswith("Album/")]
    turn(pc, album, how, folder=True)
    backup(pc)
    said = pc.restored()[1]
    expect("the plain restore says so", pc.code == 2 and "--before-change" in said)
    undone(pc, good, hit=album)
    return pc


# what no drive has

@story((12, 4), (16, 0), (9, 1))
def never_backed_up(name, new, old):
    pc = begun(name)
    held = sorted(tree(pc.docs))
    fresh = ["Import/letter%02d.txt" % i for i in range(24)]
    for p in fresh:
        pc.write(p, contents(pc.r, "txt"))
    pc.run("scan", pc.db)
    good = tree(pc.docs)
    pc.days(1)
    turn(pc, fresh[:new] + held[:old], "name")
    pc.run("scan", pc.db)
    for said in (pc.run("changed", pc.db, ok=(0, 2)), pc.restored()[1]):
        expect("it is not said that the drives hold them all", "drives still hold them as" not in said and "backed up like that" not in said)
        expect("that %d were never backed up is said" % new, re.search(r"\b%d (?:of them )?w(?:as|ere) never backed up" % new, said) or not old and "never backed up as they were" in said)
        expect("a way back is offered where there is one", ("--before-change" in said) == bool(old))
        expect("some of those that no drive has are named", "letter0" in said)
    if old:
        got, said = pc.restored("--before-change")
        expect("those that a drive has are back", all(got.get(p) == good[p] for p in held))
        expect("of the others none is said to be", not any("%s: brought back" % p in said for p in fresh))
        expect("as many are said to be as before as are: %d" % old, re.search(r"(?m)^%d files? (?:is|are) as (?:it was|they were) before" % old, said))
        expect("and the others not in it", re.search(r"(?m)^%d files are not in this" % new, said) and pc.code == 2)
    return pc


@story()
def held_by_a_twin(name):
    """Copied and not backed up yet, but the drives have the contents: a restore brings the copy too, and it is said so."""
    pc = begun(name)
    held = [p for p in sorted(tree(pc.docs)) if p.startswith("d1/")]
    for p in held:
        pc.write("Copies/" + p[3:], tree(pc.docs)[p])
    pc.run("scan", pc.db)
    good = tree(pc.docs)
    pc.days(1)
    turn(pc, [p for p in good if p.startswith("Copies/")], "name")
    pc.run("scan", pc.db)
    said = pc.run("changed", pc.db, ok=(0, 2))
    expect("none is said never to have been backed up", "never backed up" not in said and "--before-change" in said)
    undone(pc, good)
    return pc


@story("away", "lost")
def on_one_drive_only(name, how):
    pc = begun(name)
    pc.away("Blue")
    fresh = ["Import/photo%02d.jpg" % i for i in range(14)]
    for p in fresh:
        pc.write(p, contents(pc.r, "jpg"))
    backup(pc)
    good = tree(pc.docs)
    pc.days(1)
    turn(pc, fresh, "name")
    backup(pc)
    pc.away("Red")
    pc.back("Blue")
    if how == "lost":
        pc.run("drive-lost", pc.db, "Red", "lost", "--yes", ok=(0, 2))
        said = pc.run("changed", pc.db, ok=(0, 2))
        expect("it is not said that drives hold them", "drives still hold them as" not in said and "marked lost" in said)
        expect("and no way back is offered", "--before-change" not in said)
    got, said = pc.restored("--before-change")
    expect("none of them is there", not set(fresh) & set(got) and pc.code == 2)
    expect("nor said to be", "brought back" not in said and not re.search(r"(?m)^\d+ files? (?:is|are) as", said))
    expect("what waits for a drive is counted", re.search(r"(?m)^14 files are not here yet", said))
    if how == "away":
        pc.away("Blue")
        pc.back("Red")
        got, said = pc.restored("--before-change")
        same("with the drive that has them", good, got)
        expect("now they are said to be", re.search(r"(?m)^14 files are as they were", said))
    return pc


# the person's own

@story(("aes", 1), ("aes", 3), ("pcv", 3), ("enc", 1), ("gpg", 3), ("unknown", 1))
def a_job_of_ones_own(name, ending, letters):
    pc = begun(name, 60, album=42)
    pc.write("d0/keep.txt", b"a letter that stays")
    backup(pc)
    for i in range(42):
        p = "Album/IMG_%d.jpg" % i
        pc.write(p, contents(pc.r, "jpg"))
    texts = [p for p in sorted(tree(pc.docs)) if p.endswith(".txt") and "keep" not in p][:letters]
    head = {"aes": b"AES\x02\0\0", "enc": b"Salted__", "gpg": b"\x8c\x0d\x04"}.get(ending, b"")
    for p in texts:
        pc.write(p + "." + ending, head + pc.r.randbytes(3000))
        os.remove(os.path.join(pc.docs, p))
    mine = tree(pc.docs)
    backup(pc, yes=True)
    pc.days(30)
    got, said = pc.restored()
    same("the plain restore", mine, got)
    expect("which of it looks encrypted is said: ", ending != "unknown" or texts[0] in said)
    got, said = pc.restored("--before-change")
    changed = {p for p in mine if got.get(p) != mine[p]}
    expect("--before-change leaves the job as it is: %s" % sorted(changed)[:3], changed <= {p + "." + ending for p in texts})
    date = re.findall(r'--before "([0-9: -]+)"', pc.run("changed", pc.db, ok=(0, 2)))
    expect("its own date is offered", date)
    expect("one is, several are", not re.search(r"(?:[2-9]|\d\d) files came with it and is", pc.log[-1]))
    got, said = pc.restored("--before-change", "--before", min(date))
    expect("and undoes it", not any(got.get(p) == mine[p] for p in mine if p.startswith("Album/")))
    return pc


@story("vault", "7z")
def files_put_away_by_oneself(name, how):
    """Into a vault, while the folders they were in stay there empty; or packed each for itself, and one packed again."""
    pc = begun(name)
    some = [p for p in sorted(tree(pc.docs)) if p[:2] in ("d1", "d2", "d3")]
    for p in some:
        pc.write("Vault/d/%s/%s.c9r" % (pc.r.randbytes(15).hex().upper(), pc.r.randbytes(20).hex()) if how == "vault" else p + ".7z",
                 (b"" if how == "vault" else b"7z\xbc\xaf\x27\x1c\0\4") + pc.r.randbytes(2000))
        os.remove(os.path.join(pc.docs, p))
    if how == "vault":
        pc.write("Vault/vault.cryptomator", b"eyJraWQiOiJtYXN0ZXJrZXlmaWxlOm1hc3RlcmtleS5jcnlwdG9tYXRvciIs")
    backup(pc, yes=True)
    if how == "7z":
        pc.days(1)
        pc.write(some[0] + ".7z", b"7z\xbc\xaf\x27\x1c\0\4" + pc.r.randbytes(2100))
        backup(pc)
    mine = tree(pc.docs)
    pc.days(20)
    same("the plain restore", mine, pc.restored()[0])
    said = pc.run("changed", pc.db, ok=(0, 2))
    expect("it is undone only by its date", re.findall(r"(--before-change.*)", said) and not re.search(r"--before-change *$", said, re.M))
    expect("the drives hold all of it as before", "drives still hold them as before" in said and "%d files were changed or gone" % len(some) in said)
    return pc


@story()
def all_of_an_answered_change_looks_encrypted(name):
    pc = begun(name)
    files = sorted(tree(pc.docs))[:40]
    turn(pc, files, "name")
    backup(pc, yes=True)
    expect("it is said that all look encrypted", "All of them look encrypted since" in pc.run("changed", pc.db, ok=(0, 2)))
    return pc


# what is gone, and what is there twice

@story()
def a_copy_made_as_it_began(name):
    pc = begun(name)
    good = tree(pc.docs)
    files = [p for p in sorted(good) if p.endswith(".docx")][:8]
    top, base = os.path.split(files[0])
    copy = "%s/Copy of %s" % (top, base)
    pc.write(copy, good[files[0]])
    turn(pc, files, "name")
    backup(pc)
    got, said = pc.restored("--before-change")
    expect("the contents are there", got.get(files[0], got.get(copy)) == good[files[0]])
    expect("and the original has its name, or is named with the copy's", files[0] in got or
           any("Docs/%s:" % files[0] in line and copy in line for line in said.splitlines()) and pc.code == 2)
    same("all others", {p: b for p, b in good.items() if p != files[0]}, {p: b for p, b in got.items() if p not in (files[0], copy)})
    return pc


@story("with-it", "later", "new-between")
def deleted_since(name, when):
    """Who deleted a file nobody can tell: it is named, and never called the person's work."""
    pc = begun(name)
    good = tree(pc.docs)
    files = [p for p in sorted(good) if p[:2] in ("d1", "d2", "d3")]
    turn(pc, files[:12], "name")
    if when != "with-it":
        backup(pc)
        pc.days(3)
    gone = sorted(p for p in good if p.startswith("d7/"))[:2]
    if when == "new-between":  # there only since the first files were encrypted, and before the last
        gone = ["d7/new%d.txt" % i for i in range(2)]
        for p in gone:
            pc.write(p, contents(pc.r, "txt"))
        backup(pc)
        pc.days(1)
        turn(pc, files[12:20], "name")
        backup(pc)
        pc.days(1)
    for p in gone:
        os.remove(os.path.join(pc.docs, p))
    backup(pc)
    got, said = pc.restored("--before-change")
    expect("not called own work", not any(p in own_work(said) for p in gone))
    expect("each is named", all("Docs/%s:" % p in said for p in gone) and pc.code == 2)
    same("all others", {p: b for p, b in good.items() if p not in gone}, {p: b for p, b in got.items() if p not in gone})
    return pc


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
