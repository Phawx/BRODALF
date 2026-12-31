#!/usr/bin/env python3
"""A change of many files goes back whole, and one that the person said was theirs stays.

A tool runs over a folder by mistake (line ends, a word replaced in every file), and
the backup refuses the change: `restore --changed` brings every file that it was about
as before, also those that a program could still read, and `--before-change` too, with
each of those by name and a command for the newer version. Files that went as noise came
are never called the person's own work. A change that the person said was theirs, with
nothing in it that looks encrypted, is undone by no choice that is offered first, only
by its own date, and it is said when they said so.

Run as  r12_b1_whole.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import BEFORE, PC, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
NEWER = re.compile(r'restore \S+ <another folder> --before-change --before "([^"]+)" --not-sure')
STORIES = {}


def story(*args):
    def add(f):
        for a in args or [()]:
            a = a if isinstance(a, tuple) else (a,)
            STORIES["-".join([f.__name__.replace("_", "-")] + [str(x) for x in a])] = lambda f=f, a=a: f("-".join([f.__name__] + [str(x) for x in a]), *a)
        return f
    return add


def begun(name, n=110):
    pc = PC(CLI, WORK, name)
    pc.fill(n)
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(10)
    pc.write("d1/later.txt", contents(pc.r, "txt"))
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(5)
    return pc


def named(what, files, said):
    missing = [p for p in files if not re.search(re.escape(p) + r"(?![\w.])", said)]
    expect("%s: named, all but %s" % (what, missing[:4]), not missing)


def backup(pc, *more, ok):
    pc.run("backup", pc.db, "--plugged", "--scan", *more, ok=(ok,))


TOOLS = {"crlf": lambda b: b.replace(b"\n", b"\r\n"), "sed": lambda b: b.replace(b"e", b"E"),
         "text": lambda b: b.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")}


def tool(pc, how, files):
    """It rewrites every one of those: what it made of each that it changed."""
    was, made = tree(pc.docs), {}
    for p in files:
        b = TOOLS[how](was[p])
        if b != was[p]:
            pc.write(p, b)
            made[p] = b
    return made


# a tool's mistake: pictures and documents are broken by it, texts are still texts

@story(("crlf", "refused"), ("sed", "refused"), ("text", "refused"), ("crlf", "accepted"), ("sed", "accepted"))
def a_tool_over_a_folder(name, how, answer):
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    made = tool(pc, how, sorted(good))
    backup(pc, ok=5)
    if answer == "refused":
        got, said = pc.restored("--changed")
        same("--changed: every file that the refusal was about", {p: good[p] for p in made}, got)
        expect("and that is a success", pc.code == 0)
        expect("nothing of it is called own work", "own work" not in said)
    else:
        backup(pc, "--accept-changes", ok=0)
    got, said = pc.restored("--before-change", *([] if answer == "refused" else ["--before", min(BEFORE.findall(pc.run("changed", pc.db)))]))
    same("--before-change", good, got)
    expect("nothing of it is called own work", "own work" not in said)
    if answer == "accepted" and pc.code == 2:
        # Those that can still be read come as before too, by name, and the newer is a command away.
        date = NEWER.search(said)
        expect("a command for the newer versions", date)
        newer, _ = pc.restored("--before-change", "--before", date[1], "--not-sure")
        named("what came as before though it may be own", newer, said)
        same("the newer versions", {p: made[p] for p in newer}, newer)


@story(3, 4, 6, 9)
def broken_ones_beside_readable(name, broken):
    """How many of them something broke says nothing of the others."""
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    texts = [p for p in files if p.endswith((".txt", ".c", ".csv"))][:36]
    pics = [p for p in files if p.endswith((".jpg", ".png"))][:broken]
    for p in texts:
        pc.write(p, good[p].upper() if good[p].upper() != good[p] else good[p] + b"\n1;2;3")
    for p in pics:
        pc.write(p, pc.r.randbytes(len(good[p])))
    backup(pc, ok=5)
    got, said = pc.restored("--changed")
    same("--changed", {p: good[p] for p in texts + pics}, got)
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)


# an attack that gives the files new names: what went is not the person's doing

@story("refused", "accepted")
def new_names(name, answer):
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    hit = files[:70]
    for p in hit:  # the first 512 bytes stay, the name is another
        with open(os.path.join(pc.docs, p), "rb") as f:
            b = f.read()
        to = os.path.join(os.path.dirname(p), "%s" % pc.r.randbytes(8).hex())
        pc.write(to, b[:512] + pc.r.randbytes(len(b) - 512))
        os.remove(os.path.join(pc.docs, p))
    backup(pc, ok=5)
    if answer == "accepted":
        backup(pc, "--accept-changes", ok=0)
    got, said = pc.restored("--before-change")
    expect("no file that went is called own work", "(deleted)" not in said)
    missing = [p for p in good if got.get(p) != good[p]]
    named("what is not there as before", missing, said)
    beside = [p for p in got if p not in good]
    if beside:
        named("what the attack made and comes too", beside, said)
        expect("no plain success", pc.code == 2)


# under a quarter: no alarm, and files that went as noise came

@story()
def few_with_new_names(name):
    pc = begun(name, 200)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    pc.hit(files[:12], "inplace")
    for p in files[12:20]:
        pc.write("d1/" + pc.r.randbytes(8).hex(), pc.r.randbytes(1700))
        os.remove(os.path.join(pc.docs, p))
    pc.run("scan", pc.db, ok=(0, 2))
    pc.run("backup", pc.db, "--plugged", ok=(0, 5))
    said = pc.run("changed", pc.db)
    expect("changed: who deleted them is not made up", "(deleted)" not in said)
    got, said = pc.restored("--before-change")
    expect("the restore: nor there", "(deleted)" not in said)
    named("what went and is not in it", [p for p in good if got.get(p) != good[p]], said)


@story("here", "new-pc")
def waves_with_new_names(name, where):
    """A few files in every folder, then all: the first waves come back too, also when only a drive knows of them."""
    pc = begun(name, 92)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    pc.r.shuffle(files)
    for lo, hi in ((0, 9), (9, 21), (21, len(files))):
        for p in files[lo:hi]:
            pc.write("%s/%s.lk3" % (os.path.dirname(p), pc.r.randbytes(6).hex()), pc.r.randbytes(1700))
            os.remove(os.path.join(pc.docs, p))
        pc.run("backup", pc.db, "--plugged", "--scan", ok=(0, 5))
        if pc.code == 5:
            backup(pc, "--accept-changes", ok=0)
        pc.days(2)
    if where == "new-pc":
        pc.lose_pc()
        pc.run("recover", pc.at["Blue"], pc.db)
    got, said = pc.restored("--before-change")
    same("--before-change", good, {p: b for p, b in got.items() if p in good})
    named("what comes beside", [p for p in got if p not in good], said)


# what the person said was theirs

def big_edit(pc, how):
    """The person's own: nothing in it is encrypted."""
    good = tree(pc.docs)
    files = [p for p in sorted(good) if not p.endswith(".7z")]
    pc.r.shuffle(files)
    for p in files[:60]:
        if how == "edited":
            good[p] = contents(pc.r, p.rsplit(".", 1)[-1])
            pc.write(p, good[p])
        else:
            os.remove(os.path.join(pc.docs, p))
            del good[p]
    backup(pc, ok=5)
    pc.days(1)
    pc.said_day = pc.clock
    backup(pc, "--accept-changes", ok=0)
    pc.days(3)
    return good


@story("edited", "deleted")
def said_to_be_theirs(name, how):
    pc = begun(name)
    yield pc
    was = tree(pc.docs)
    good = big_edit(pc, how)
    got, _ = pc.restored()
    same("restore: as it is now", good, got)
    for ask in ((), ("--changed",)):
        said = pc.run("changed", pc.db)
    expect("changed says that it was answered", re.search(r"You said on \S+ .*was yours", said))
    date = BEFORE.search(said)
    expect("and gives its date", date)
    got, said = pc.restored("--before-change")
    same("--before-change without a date undoes nothing of it", good, got)
    expect("says so, and when it was answered", re.search(r"You said on \S+ .*was yours", said) and pc.code == 2)
    got, said = pc.restored("--before-change", "--before", date[1])
    same("with its date it does", was, {p: b for p, b in got.items() if p in was})


@story(("edited", "recover"), ("deleted", "recover"), ("edited", "behind"), ("edited", "take-in"))
def theirs_on_a_new_pc(name, how, way):
    pc = begun(name)
    yield pc
    old = tree(pc.docs)
    if way == "take-in":
        shutil.copytree(pc.p("pc"), pc.p("other"))
    good = big_edit(pc, how)
    pc.lose_pc()
    if way == "take-in":  # another PC, whose database is from before
        shutil.rmtree(pc.p("pc"))
        shutil.move(pc.p("other"), pc.p("pc"))
        said = pc.run("take-in", pc.db, pc.at["Red"], ok=(0, 2))
    else:
        said = pc.run("recover", pc.at["Red"], pc.db, ok=(0, 2))
    if way == "behind":  # the files here are from before it
        for p, b in old.items():
            pc.write(p, b)
    if way == "recover":
        pc.run("restore", pc.db, pc.docs, ok=(0, 2))
    else:
        pc.run("scan", pc.db, ok=(0, 2))
        code = pc.run("catch-up", pc.db, "--before-change", ok=(1, 2))
        expect("catch-up --before-change undoes nothing of it", "You said" in code)
        same("and touches nothing", old, tree(pc.docs))
        said = pc.run("catch-up", pc.db, ok=(0, 2))
        expect("catch-up says that it was answered", re.search(r"You said\s+on \S+ .*was yours", said))
    same("what is there is as the person left it", good, tree(pc.docs))


@story("inplace", "sed")
def theirs_the_day_before(name, what):
    """A big job of their own, said to be theirs, and the next day something hits the files: only that is undone."""
    pc = begun(name)
    yield pc
    good = big_edit(pc, "edited")
    if what == "inplace":
        pc.hit(sorted(good)[:70], "inplace")
    else:
        tool(pc, what, sorted(good))
    backup(pc, ok=5)
    got, said = pc.restored("--before-change")
    same("--before-change: as they had left it", good, got)
    expect("says what stays, and when it was answered", re.search(r"you said\s+on \S+ .*was yours", said))
    got, said = pc.restored("--changed")
    same("--changed too", {p: good[p] for p in got}, got)


@story()
def theirs_after_a_few_vaults(name):
    """Files put away with 7z, and days later a big job: what is said of the job names its own files."""
    pc = begun(name)
    yield pc
    for p in sorted(tree(pc.docs))[:11]:
        pc.write(p + ".7z", b"7z\xbc\xaf\x27\x1c\0\4" + pc.r.randbytes(3000))
        os.remove(os.path.join(pc.docs, p))
    backup(pc, ok=0)
    pc.days(4)
    was = tree(pc.docs)
    good = big_edit(pc, "edited")
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    with open(pc.p("log"), encoding="utf-8") as f:
        said += f.read()
    named("the files of the job", [p for p in good if good[p] != was.get(p)], said)


@story()
def theirs_but_encrypted(name):
    """Said to be theirs, and it encrypted: the way back is offered all the same."""
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    pc.hit(sorted(good)[:60], "inplace")
    backup(pc, ok=5)
    backup(pc, "--accept-changes", ok=0)
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)


# the smaller ones

@story()
def scanned_never_backed_up(name):
    """Edited and scanned, and never backed up before the change came: an older version comes, and that is said."""
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    edited = files[:5]
    for p in edited:
        pc.write(p, contents(pc.r, p.rsplit(".", 1)[-1]))
    pc.run("scan", pc.db)
    pc.days(1)
    pc.hit(files[:70], "inplace")
    backup(pc, ok=5)
    got, said = pc.restored("--changed")
    same("the last that a drive has", {p: good[p] for p in files[:70]}, got)
    expect("5 of them are older than the last scan before saw, and it is no plain success", re.search(r"\b5 files came back as an older version", said) and pc.code == 2)
    named("those", edited, said)


@story()
def two_left_of_nine(name):
    """Nine files in one scan, seven put back by hand: the two that are left are spoken of."""
    pc = begun(name)
    yield pc
    good = tree(pc.docs)
    files = sorted(good)
    pc.hit(files[:9], "inplace")
    backup(pc, ok=0)
    pc.days(1)
    for p in files[:7]:
        pc.write(p, good[p])
    backup(pc, ok=0)
    got, said = pc.restored()
    named("the two that come encrypted", files[7:9], said)
    expect("no plain success", pc.code == 2)
    got, said = pc.restored("--before-change")
    same("and the way back", good, got)


@story()
def both_held_roots(name):
    """Two backup roots, both replaced: a backup names both."""
    pc = PC(CLI, WORK, name)
    yield pc
    pc.fill(40)
    more = pc.p("pc/More")
    for i in range(40):
        os.makedirs(os.path.join(more, "m%d" % (i % 4)), exist_ok=True)
        with open(os.path.join(more, "m%d/x%d.txt" % (i % 4, i)), "wb") as f:
            f.write(contents(pc.r, "txt"))
    pc.begin()
    pc.run("add", pc.db, more)
    backup(pc, ok=0)
    pc.days(3)
    for top in (pc.docs, more):
        shutil.rmtree(top)
        os.makedirs(top)
        with open(os.path.join(top, "other.txt"), "w") as f:
            f.write("something else")
    said = pc.run("backup", pc.db, "--plugged", "--scan", ok=None)
    expect("both by name", pc.code != 0 and re.search(r"\bDocs\b", said) and re.search(r"\bMore\b", said))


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
            if pcs and "-v" in sys.argv:
                print("\n".join(pcs[-1].log)[-6000:], flush=True)
        for pc in pcs:
            if not KEEP:
                shutil.rmtree(pc.t, ignore_errors=True)
    print("%d failed" % failed if failed else "all as they should be")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
