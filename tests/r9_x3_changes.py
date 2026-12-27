#!/usr/bin/env python3
"""Many files changed at once, backed up, and then a PC recovered from a drive.

The database of a drive says of the change what the PC's did, whichever drive
the PC is recovered from first; and where the change came in waves too small for
a warning, it is found when the database is recovered or takes in another copy.
Before a file on the PC gives way to what such a change left, that is said, and
the files as they were before are the first thing offered. Ordinary work raises
no word of it, and a small collection counts when nearly all of it was hit.

Run as  r9_x3_changes.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import os
import shutil
import sys

from r9_x3_world import BEFORE, PC, SAYS, Wrong, contents, expect, same, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")
N = 160


def attacked(name, way, waves, kind="plain", accept=False, types=None):
    """Red has all but a week of work, Blue has that and what the attack left."""
    pc = PC(CLI, WORK, name, red=kind, blue=kind)
    pc.fill(N, **({"types": types} if types else {}))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.away("Red")
    pc.days(6)
    for i in range(5):
        pc.write("d%d/f%d.txt" % (i, 8 * i), contents(pc.r, "txt"))
    pc.write("d3/new.txt", contents(pc.r, "txt"))
    pc.run("backup", pc.db, pc.at["Blue"], "--scan")
    pc.days(2)
    pc.want = tree(pc.docs)
    pc.red_has = {p: b for p, b in pc.want.items()}
    left = sorted(pc.want)
    for n in waves:
        hit, left = left[:n], left[n:]
        pc.hit(hit, way)
        if way == "rename":
            pc.write("d0/stays.txt", contents(pc.r, "txt"))
            pc.want["d0/stays.txt"] = b""  # a good new file: mine() leaves it out below
        pc.run("scan", pc.db, ok=(0, 2))
        if way == "rename":  # a root nearly without its files is left out until the person says that they are gone
            pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
        pc.run("backup", pc.db, pc.at["Blue"], ok=(0, 5))
        pc.days(1)
    if accept:
        pc.run("backup", pc.db, pc.at["Blue"], "--accept-changes")
        pc.days(1)
    pc.want.pop("d0/stays.txt", None)
    pc.hit_n = sum(waves[:-1]) if not accept else sum(waves)
    if types:  # contents that never had a type: the first wave is named as an earlier scan's
        pc.hit_n = waves[-2]
    pc.lose_pc()
    return pc


def mine(got):
    return {p: b for p, b in got.items() if p != "d0/stays.txt"}


def older_first(way, waves, kind, accept, types=None):
    """Red, then what Blue knows: nothing here gives way unasked."""
    pc = attacked("older-%s-%s-%s%s" % (way, "x".join(map(str, waves)), kind, "-noise" if types else ""), way, waves, kind, accept, types)
    yield pc
    pc.away("Blue")
    pc.back("Red")
    pc.run("recover", pc.at["Red"], pc.db)
    pc.run("restore", pc.db, pc.docs)
    good = tree(pc.docs)
    pc.back("Blue")
    said = pc.run("take-in", pc.db, "Blue")
    m = SAYS.search(said)
    expect("take-in says how many files changed at once", m and int(m[1]) >= pc.hit_n)
    expect("take-in says how to go back", BEFORE.search(said))
    for cmd in (("catch-up", pc.db), ("scan", pc.db), ("need", pc.db), ("changed", pc.db), ("catch-up", pc.db)):
        said = pc.run(*cmd, ok=(0, 2))
        now = mine(tree(pc.docs))  # what is newer by ordinary work comes
        same("%s leaves the good files" % cmd[0], {p: pc.want[p] if now.get(p) == pc.want[p] else good.get(p) for p in pc.want if p in now or p in good}, now)
        expect("%s says that many files changed at once" % cmd[0], SAYS.search(said))
        expect("%s offers them as they were before, first" % cmd[0], "--before-change" in said and said.index("--before-change") < said.index("--accept-changes"))
        for bad in ("older version", "Delete them", "every file your drives hold is as it is now"):
            expect("%s does not say: %s" % (cmd[0], bad), bad not in said)
    expect("a catch-up that left files says so by its exit code", pc.code == 2)
    got, said = pc.restored()
    expect("a restore says it first", SAYS.search(said) and said.index(SAYS.search(said)[0]) < said.index("restore: "))
    pc.run("catch-up", pc.db, "--before-change")
    same("as before the change", pc.want, mine(tree(pc.docs)))
    said = pc.run("changed", pc.db) + pc.run("scan", pc.db) + pc.run("need", pc.db, ok=(0, 2))
    expect("nothing more is said", not SAYS.search(said) and "brought up to date" not in said)
    got, said = pc.restored(ok=(0,))
    same("a restore after it", pc.want, mine(got))
    pc.run("backup", pc.db, "--plugged", "--scan")
    same("a backup after it", pc.want, mine(tree(pc.docs)))


def newer_first(way, waves, kind, accept, types=None):
    """Blue: told before the first restore, and it goes back into its place."""
    pc = attacked("newer-%s-%s-%s%s" % (way, "x".join(map(str, waves)), kind, "-noise" if types else ""), way, waves, kind, accept, types)
    yield pc
    said = pc.run("recover", pc.at["Blue"], pc.db)
    m = SAYS.search(said)
    expect("the recovery says how many files changed at once", m and int(m[1]) >= pc.hit_n)
    before = BEFORE.search(said)
    expect("the recovery says how to go back", before)
    got, said = pc.restored()
    expect("a restore says it first", SAYS.search(said) and said.index(SAYS.search(said)[0]) < said.index("restore: "))
    expect("a restore of what nobody was asked about is no plain success", accept or pc.code == 2)
    pc.run("restore", pc.db, pc.docs, "--before", before[1])
    same("into the root, as before the change", pc.want, tree(pc.docs))
    said = pc.run("scan", pc.db) + pc.run("need", pc.db, ok=(0, 2)) + pc.run("catch-up", pc.db)
    same("nothing takes their place", pc.want, mine(tree(pc.docs)))
    expect("the good files are not called out of date", not SAYS.search(said) and "older version" not in said)
    got, said = pc.restored(ok=(0,))
    same("a restore after it", pc.want, mine(got))
    pc.back("Red")
    pc.run("backup", pc.db, "--plugged", "--scan")
    same("a backup after it", pc.want, mine(tree(pc.docs)))


def take_in_first():
    """Red, what Blue knows, and only then the first restore."""
    pc = attacked("take-in-first", "inplace", (12, 40, 90), "plain", False)
    yield pc
    pc.back("Red")
    pc.away("Blue")
    pc.run("recover", pc.at["Red"], pc.db)
    pc.back("Blue")
    said = pc.run("take-in", pc.db, "Blue")
    expect("said", SAYS.search(said))
    pc.run("restore", pc.db, pc.docs, "--before", BEFORE.search(said)[1])
    same("as before the change", pc.want, tree(pc.docs))
    pc.run("scan", pc.db)
    pc.run("catch-up", pc.db)
    same("a catch-up after it", pc.want, tree(pc.docs))


def plain_restore_then_newer():
    """What the change left is on the PC, as the person let it: Blue first, a
    plain restore into the root, and the way back still works."""
    pc = attacked("plain-restore", "inplace", (12, 40, 90), "plain", False)
    yield pc
    pc.run("recover", pc.at["Blue"], pc.db)
    pc.run("restore", pc.db, pc.docs, ok=(2,))
    said = pc.run("changed", pc.db)
    expect("changed says it", SAYS.search(said))
    got, _ = pc.restored("--before", BEFORE.search(said)[1])
    same("as before the change, elsewhere", pc.want, got)


def it_was_me():
    """The person made the change: it comes when they say so, and is not said again."""
    pc = attacked("it-was-me", "inplace", (N + 1,), "plain", True)
    yield pc
    theirs = tree(pc.p("lost1", "Docs"))
    pc.away("Blue")
    pc.back("Red")
    pc.run("recover", pc.at["Red"], pc.db)
    pc.run("restore", pc.db, pc.docs)
    pc.back("Blue")
    pc.run("take-in", pc.db, "Blue")
    pc.run("catch-up", pc.db, "--accept-changes")
    same("as the change left them", theirs, tree(pc.docs))
    said = pc.run("need", pc.db, ok=(0, 2)) + pc.run("scan", pc.db)
    expect("need does not go on about it", not SAYS.search(said))


def cut_off():
    """A catch-up as before the change, killed at each rename of the first few."""
    if not os.path.exists(KILL):
        return
    cuts = 0
    for at in range(1, 11):
        pc = attacked("cut-%d" % at, "rename" if at % 2 else "inplace", (N + 1,), "plain", True)
        yield pc
        pc.away("Blue")
        pc.back("Red")
        pc.run("recover", pc.at["Red"], pc.db)
        pc.run("restore", pc.db, pc.docs)
        good = tree(pc.docs)
        pc.back("Blue")
        pc.run("take-in", pc.db, "Blue")
        pc.run("scan", pc.db)
        pc.run("catch-up", pc.db, "--before-change", ok=None, more={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*Docs/", "KILL_AT_RENAME_SKIP": str(at // 2 * 2 - 2 if at < 9 else at),
                                                                          "KILL_AT_RENAME_WHEN": "after" if at % 3 else "before"} if at > 2 else
               {"LD_PRELOAD": KILL, "KILL_AT_FLUSH": "x.brodalf", "KILL_AT_FLUSH_SKIP": str(at - 1)})
        cuts += pc.code == -9
        now = tree(pc.docs)
        for p, b in good.items():
            expect("%s is there, or put aside" % p, b in (now.get(p), now.get(p + ".brodalf-older")) or now.get(p) == pc.want.get(p))
        pc.run("catch-up", pc.db, "--before-change", ok=(0, 2))
        pc.run("scan", pc.db)
        pc.run("catch-up", pc.db, ok=(0, 2))
        same("done after the cut", pc.want, mine({p: b for p, b in tree(pc.docs).items() if not p.endswith(".brodalf-older")}))
    expect("most were cut off", cuts >= 7)


def small(n, what, alarm):
    pc = PC(CLI, WORK, "small-%d-%s" % (n, what))
    yield pc
    pc.fill(n, folders=2, types=("sav",) if what == "saves" else ("mp3",) if what == "retag" else ("txt", "jpg", "docx"))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(3)
    want = tree(pc.docs)
    if what in ("inplace", "rename"):
        pc.hit(sorted(want), what)
        pc.write("note.txt", b"still here")
    elif what == "clear":
        for p in sorted(want)[1:]:
            os.remove(os.path.join(pc.docs, p))
    else:
        for p in want:
            pc.write(p, contents(pc.r, p.rsplit(".", 1)[1]))
    pc.run("scan", pc.db, ok=(0, 2))
    if what in ("rename", "clear"):
        pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
    pc.run("backup", pc.db, "--plugged", ok=(5,) if alarm else (0,))
    if alarm:
        got, _ = pc.restored("--changed")
        same("restore --changed", want, {p: b for p, b in got.items() if p != "note.txt"})


def ordinary(what):
    """A day's work on many files at once, then a recovered PC: not a word."""
    pc = PC(CLI, WORK, "ordinary-" + what)
    yield pc
    pc.fill(240)
    for i in range(40):
        pc.write("photos/IMG_%d.heic" % i, contents(pc.r, "heic"))
        pc.write("proj/m%d.o" % i, contents(pc.r, "o"))
        pc.write("proj/.git/objects/%02x/%d" % (i % 4, i), b"\x78\x01" + pc.r.randbytes(200))
        pc.write("office/plan %d.xlsx" % i, contents(pc.r, "xlsx"))
        pc.write("games/slot%d.sav" % i, contents(pc.r, "sav"))
        pc.write("old/brief %d.latin" % i, contents(pc.r, "latin"))
        pc.write("vault/%d.bin" % i, pc.r.randbytes(900))
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(3)
    docs, r = pc.docs, pc.r

    def again(folder, ext=None):
        for p in sorted(tree(docs)):
            if p.startswith(folder) and (not ext or p.endswith("." + ext)):
                pc.write(p, contents(r, p.rsplit(".", 1)[-1] if "." in os.path.basename(p) else "obj"))

    def drop(folder):
        for p in tree(docs):
            if p.startswith(folder):
                os.remove(os.path.join(docs, p))

    if what == "photo-edits":
        again("", "jpg")
    elif what == "tagger":
        again("", "mp3")
        again("", "png")
    elif what == "converted":  # and the originals deleted
        drop("photos/")
        for i in range(40):
            pc.write("photos/IMG_%d.jpg" % i, contents(r, "jpg"))
    elif what == "git-checkout":
        again("", "c")
        again("", "txt")
        for i in range(60):
            pc.write("proj/.git/objects/zz/%d" % i, b"\x78\x01" + r.randbytes(200))
    elif what == "build":
        again("proj/", "o")
        for i in range(80):
            pc.write("proj/out/%d.o" % i, contents(r, "o"))
            pc.write("proj/out/%d.js.gz" % i, contents(r, "gz"))
    elif what == "moved":
        os.rename(os.path.join(docs, "d1"), os.path.join(docs, "archive"))
        os.rename(os.path.join(docs, "vault"), os.path.join(docs, "safe"))
    elif what == "moved-and-edited":
        os.rename(os.path.join(docs, "d1"), os.path.join(docs, "archive"))
        again("archive/")
    elif what == "office":
        again("office/")
        again("", "docx")
    elif what == "saves":
        again("games/")
        again("old/")
    elif what == "tidied":  # old ones out, others in, the same folder
        drop("d2/")
        for i in range(35):
            pc.write("d2/new %d.mp4" % i, contents(r, "mp4"))
        os.makedirs(os.path.join(docs, "zips"), exist_ok=True)
        drop("old/")
        pc.write("old/all of it.zip", contents(r, "zip", 40000))
    elif what == "vault":  # its files have no type: a few at a time
        for i in range(8):
            pc.write("vault/%d.bin" % i, r.randbytes(900))
    elif what == "first-backup":
        for i in range(300):
            pc.write("import/%d.jpg" % i, contents(r, "jpg"))
    pc.run("backup", pc.db, "--plugged", "--scan")
    pc.days(2)
    pc.write("last.txt", b"the last day")
    pc.run("backup", pc.db, "--plugged", "--scan")
    want = tree(docs)
    pc.lose_pc()
    said = pc.run("recover", pc.at["Blue"], pc.db)
    got, more = pc.restored(ok=(0,))
    same("the restore", want, got)
    said += more + pc.run("changed", pc.db) + pc.run("need", pc.db, ok=(0, 2))
    expect("no word of a change of many files", not SAYS.search(said))


STORIES = {}
for way in ("inplace", "rename"):
    for order in (older_first, newer_first):
        n = "older" if order is older_first else "newer"
        STORIES["%s-%s-one-go" % (n, way)] = lambda o=order, w=way: o(w, (N + 1,), "plain", True)
        STORIES["%s-%s-waves" % (n, way)] = lambda o=order, w=way: o(w, (12, 40, 90), "plain", False)
        STORIES["%s-%s-waves-hidden" % (n, way)] = lambda o=order, w=way: o(w, (12, 40, 90), "hide", False)
        STORIES["%s-%s-waves-of-few" % (n, way)] = lambda o=order, w=way: o(w, (6, 6, 6, 120), "plain", False)
STORIES["older-inplace-one-go-hidden"] = lambda: older_first("inplace", (N + 1,), "hide", True)
STORIES["newer-rename-one-go-hidden"] = lambda: newer_first("rename", (N + 1,), "hide", True)
STORIES["older-inplace-noise"] = lambda: older_first("inplace", (15, 40, 90), "plain", False, ("bin", "dat"))
STORIES["newer-rename-noise"] = lambda: newer_first("rename", (15, 40, 90), "plain", False, ("bin", "dat"))
STORIES["take-in-first"] = take_in_first
STORIES["plain-restore"] = plain_restore_then_newer
STORIES["it-was-me"] = it_was_me
STORIES["cut-off"] = cut_off
for n, what, alarm in ((45, "inplace", 1), (45, "rename", 1), (12, "inplace", 1), (12, "rename", 1), (9, "inplace", 0), (12, "edit", 0), (12, "retag", 0), (12, "clear", 0), (45, "edit", 0), (30, "saves", 0)):
    STORIES["small-%d-%s" % (n, what)] = lambda n=n, w=what, a=alarm: small(n, w, a)
for what in ("photo-edits", "tagger", "converted", "git-checkout", "build", "moved", "moved-and-edited", "office", "saves", "tidied", "vault", "first-backup"):
    STORIES["ordinary-" + what] = lambda w=what: ordinary(w)


def main():
    os.makedirs(WORK, exist_ok=True)
    failed = 0
    for name, story in STORIES.items():
        if ONLY and not any(o in name for o in ONLY):
            continue
        pcs = []
        try:
            for pc in story():
                pcs.append(pc)
            print("ok   " + name, flush=True)
        except Wrong as e:
            failed += 1
            print("FAIL %s: %s" % (name, e), flush=True)
            if pcs:
                print("\n".join(pcs[-1].log)[-6000:], flush=True)
        for pc in pcs:
            if not KEEP:
                shutil.rmtree(pc.t, ignore_errors=True)
    print("%d failed" % failed if failed else "all as they should be")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
