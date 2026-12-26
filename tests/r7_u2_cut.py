#!/usr/bin/env python3
"""A backup is cut off and the PC is lost: what is whole on the drive under a
temp name, and what the backup read again after the scan, comes back too.

- A group of copies is cut off before it has its names: each file comes back,
  from drives that are plain, encrypted, and with hidden names; the copies
  have the names a backup gives them, and none is over another file.
- A command that only reads renames nothing. Leftovers are never removed while
  they may be whole copies, also not to make room.
- Files edited after the scan come back as they were last, also on a drive that
  was wiped or emptied and is being filled again, and where an older drive is
  at hand first.
- A copy that was damaged or changed on the drive is never taken for one of
  them: it is named, with its file, and the last good version stays.
- What a drive cut off in a backup may have is said as "up to so many", and
  need and status do not pass over it.
- A person's own file named like a damaged copy comes back.
- With the PC there, nothing is asked; the list on the drive goes with the
  next backup that ends.

r7_u2_cut.py <brodalf-cli-hw> <empty work folder>   (Linux: it uses
libkill_at_rename.so, from beside the program)
"""
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r7_u1_cut as lab  # noqa: E402  (the same drives, PC and cuts)

from r7_u1_cut import KINDS, check, new_bytes, p, pc_files, put, run, start, story, tree  # noqa: E402

TMP = ".brodalf-tmp"
lab.HALVE = False
# cut_after counts the files of the group: not the copy of the database, which is
# there before them with its lists.
lab.CUT_ENV = {"KILL_AT_RENAME": "*/BRODALF/", "KILL_AT_RENAME_NOT": "-r0"}


def temps(drive):
    return sorted(k for k in tree(drive) if k.endswith(TMP))


def lists(drive):
    return [k for k in tree(drive) if "read-again-" in k]


def top(drive):
    d = p(drive, "BRODALF")
    return os.path.join(drive, "BRODALF", [x for x in os.listdir(d) if os.path.isdir(os.path.join(d, x))][0])


def back(what, state, but=()):
    now = pc_files()
    for k in sorted(state):
        if k not in but:
            check(now.get(k) == state[k], "%s: %s does not come back as it was last" % (what, k))


def edit(names):
    for n in names:
        put(n, new_bytes())


def group_cut(kind):
    """The whole group is there, under temp names."""
    story("group-" + kind)
    start(kind)
    run("backup", "a.brodalf", p("d0"), "--scan")
    edit("Docs/o%d.txt" % i for i in range(4))
    put("Docs/new/a.txt", new_bytes())
    put("Pics/deep/er/b.jpg", new_bytes())
    # A name so long that its temp name is a short one.
    put("Docs/" + "n" * 240 + ".txt", new_bytes())
    state = pc_files()
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=0)
    check(len(temps("d0")) == 7, "%s: the group is there under temp names" % kind, str(temps("d0")))
    before = {k: v for k, v in tree("d0").items() if not k.endswith(TMP)}
    lab.lose_pc()
    code, out = run("recover", p("d0"), "a.brodalf")
    check(code == 0 and "7 whole files on the drive" in out, "%s: recover counts them" % kind, out)
    code, out = lab.restore_all()
    check(code == 0, "%s: all is restored" % kind, out)
    back("group, " + kind, state)
    after = tree("d0")
    check(not temps("d0") and all(after.get(k) == v for k, v in before.items()), "%s: they have their names, over nothing" % kind)
    code, out = run("check", "a.brodalf", p("d0"))
    check(code == 0 and "0 damaged, 0 missing" in out, "%s: check" % kind, out)
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(code == 0 and "copied" not in out.replace("0 copied", ""), "%s: nothing is copied again" % kind, out)
    if kind == "plain":
        check(any(k.endswith(".versions/Docs/o0.v2.txt") for k in after), "an older version's place is not taken", str(sorted(after)))


def spared():
    """Leftovers that are whole, on a drive that knows more than the open database."""
    story("spared")
    start("plain")
    run("drive", "a.brodalf", p("d1"), "Blue")
    run("backup", "a.brodalf", p("d0"), p("d1"), "--scan")
    old = pc_files()
    edit(["Docs/o0.txt", "Docs/o1.txt", "Docs/later.txt"])
    run("scan", "a.brodalf")
    edit(["Docs/o1.txt", "Docs/later.txt"])  # and once more after the scan: still one file each
    state = pc_files()
    run("backup", "a.brodalf", p("d1"), cut_after=0)
    whole = temps("d1")
    half = top("d1") + "/Docs/half.txt" + TMP
    put(half, os.urandom(500))
    lab.lose_pc()
    os.rename(p("d1"), p("away"))
    run("recover", p("d0"), "a.brodalf")
    lab.restore_all()
    back("the older drive", old)
    os.rename(p("away"), p("d1"))
    for cmd in ("status", "need"):
        code, out = run(cmd, "a.brodalf")
        check("up to 3 files on it may be newer" in out and "(1 new, 2" in out, "%s says what the cut drive may have" % cmd, out)
    code, out = run("leftovers", "a.brodalf", p("d1"), "--remove", "--yes")
    check(set(whole) <= set(temps("d1")) and "may be whole copies" in out, "none that may be whole is removed", out)
    # Nor by a backup short of room.
    put("Docs/big.bin", os.urandom(3000000))
    code, out = run("backup", "a.brodalf", p("d1"), "--scan", env={"BRODALF_TEST_FREE": "1000"})
    check(set(whole) <= set(temps("d1")), "a backup short of room spares them", out)
    code, out = run("take-in", "a.brodalf", p("d1"))
    check(code == 0 and "3 whole files" in out, "take-in finds them", out)
    code, out = run("catch-up", "a.brodalf")
    back("after the take-in", state)
    code, out = run("leftovers", "a.brodalf", p("d1"), "--json")
    check(json.loads(out[out.index("{"):])["may_be_whole"] == 0 and temps("d1") == [os.path.relpath(half, "d1")], "only the half one is left", out)
    os.utime(p(half), (1, 1))
    run("leftovers", "a.brodalf", p("d1"), "--remove", "--yes")
    check(not temps("d1"), "and that one can be removed")


def only_reads(kind):
    """A command that only reads finds the drive first."""
    story("reads-" + kind)
    start(kind)
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=0)
    n = len(temps("d0"))
    state = pc_files()
    code, out = run("status", "a.brodalf")
    check(len(temps("d0")) == n and "%d files" % n in out and "may be whole copies" in out, "%s: status renames nothing, and says it" % kind, out)
    code, out = run("backup", "a.brodalf", p("d0"))
    check("%d whole files" % n in out and not temps("d0"), "%s: the next backup takes them" % kind, out)
    check(pc_files() == state and "Red" in out, "%s: nothing on the PC changes" % kind)


def read_again(kind, how):
    """Edited after the scan; the drive has all, wiped or emptied, or not."""
    what = "%s, %s" % (kind, how)
    story("again-%s-%s" % (kind, how), drives=3)
    start(kind)
    run("backup", "a.brodalf", p("d0"), "--scan")
    if how == "wiped":
        shutil.rmtree(p("d0/BRODALF"))
        code, out = run("drive", "a.brodalf", p("d0"), "--wiped", "Red", "--yes")
        check(code == 0, "%s: wiped" % what, out)
    elif how == "emptied":
        for x in os.listdir(p(top("d0"))):
            if os.path.isdir(p(top("d0"), x)):
                shutil.rmtree(p(top("d0"), x))
        run("check", "a.brodalf", p("d0"))
    else:
        edit(["Docs/o%d.txt" % i for i in range(3)])
        run("scan", "a.brodalf")
    edit(["Docs/o%d.txt" % i for i in range(3)] + (["Pics/a/o1.jpg"] if how != "not" else []))
    state = pc_files()
    # The first files have their names, the rest is there under temp names.
    run("backup", "a.brodalf", p("d0"), cut_after=2)
    check(len(lists("d0")) == 1, "%s: the drive has a list of them" % what, str(sorted(tree("d0"))))
    if kind != "plain":
        check(b"o1" not in tree("d0")[lists("d0")[0]], "%s: sealed" % what)
    lab.lose_pc()
    code, out = run("recover", p("d0"), "a.brodalf")
    check(code == 0 and "were edited after the scan" in out and "ransomware" not in out, "%s: recover says it" % what, out)
    code, out = lab.restore_all()
    check(code == 0, "%s: restore" % what, out)
    back(what, state)
    code, out = run("versions", "a.brodalf", "Docs", "o1.txt")
    check("current" in next(x for x in out.split("\n") if x.startswith("v")), "%s: the last is current" % what, out)
    code, out = run("scan", "a.brodalf")
    check(" 0 new, 0 changed" in out, "%s: the PC has the last ones" % what, out)
    code, out = run("check", "a.brodalf", p("d0"))
    check("0 damaged" in out, "%s: check" % what, out)
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(code == 0 and not lists("d0"), "%s: the list goes with a backup that ends" % what, out + str(lists("d0")))
    code, out = run("status", "a.brodalf")
    check(code == 0 and "no version of" not in out, "%s: nothing is left to say" % what, out)


def older_first():
    """The older drive first, then the wiped one whose refill was cut."""
    story("older-first")
    start("plain")
    run("drive", "a.brodalf", p("d1"), "Blue")
    run("backup", "a.brodalf", p("d0"), p("d1"), "--scan")
    edit(["Docs/o0.txt"])
    run("backup", "a.brodalf", p("d1"), "--scan")
    shutil.rmtree(p("d1/BRODALF"))
    run("drive", "a.brodalf", p("d1"), "--wiped", "Blue", "--yes")
    edit(["Docs/o0.txt", "Docs/o2.txt"])
    state = pc_files()
    run("backup", "a.brodalf", p("d1"), cut_after=0)
    lab.lose_pc()
    os.rename(p("d1"), p("away"))
    run("recover", p("d0"), "a.brodalf")
    lab.restore_all()
    run("scan", "a.brodalf")
    os.rename(p("away"), p("d1"))
    code, out = run("need", "a.brodalf")
    check("take-in" in out and "may be newer" in out, "need says that the other drive may have newer ones", out)
    code, out = run("take-in", "a.brodalf", p("d1"))
    check(code == 0 and "2 files are not brought up to date yet" in out, "take-in: both are older here", out)
    code, out = run("catch-up", "a.brodalf")
    back("older drive first", state)


def held_copy():
    """All that the drive's copy of the database knows is known here, but not
    what a second cut backup read again."""
    story("held")
    start("plain")
    run("drive", "a.brodalf", p("d1"), "Blue")
    run("backup", "a.brodalf", p("d1"), "--scan", cut_after=3)
    lab.halve()
    run("backup", "a.brodalf", p("d0"), "--scan")
    edit("Docs/o%d.txt" % i for i in range(6))
    state = pc_files()
    run("backup", "a.brodalf", p("d1"), cut_after=0)
    there = tree("d1").values()
    want = {"Docs/o%d.txt" % i for i in range(6) if state["Docs/o%d.txt" % i] in there}
    check(len(want) >= 2, "held copy: some were copied as they were last (%d)" % len(want))
    lab.lose_pc()
    os.rename(p("d1"), p("away"))
    run("recover", p("d0"), "a.brodalf")
    lab.restore_all()
    run("scan", "a.brodalf")
    os.rename(p("away"), p("d1"))
    code, out = run("status", "a.brodalf")
    code, out = run("take-in", "a.brodalf", p("d1"))
    code, out = run("catch-up", "a.brodalf")
    back("held copy", state, set(state) - want)


def not_theirs(kind):
    """Damaged, or changed on the drive: never the file's contents."""
    story("damaged-" + kind)
    start(kind)
    run("backup", "a.brodalf", p("d0"), "--scan")
    first = pc_files()
    edit(["Docs/o%d.txt" % i for i in range(3)])
    run("scan", "a.brodalf")
    edit(["Docs/o%d.txt" % i for i in range(3)])
    run("backup", "a.brodalf", p("d0"), cut_after=2)
    state = pc_files()
    put("Docs/n.txt", b"")
    spoilt = []
    seal = ".bdenc" if kind != "plain" else ""
    for i, name in enumerate(("o0.v3.txt", "o1.v3.txt")):
        at = top("d0") + "/.versions/Docs/" + name + seal
        check(os.path.exists(p(at)), "%s: %s is there" % (kind, at), str(sorted(tree("d0"))))
        with open(p(at), "r+b") as f:
            if i == 0:  # one byte, as a failing disk does
                f.seek(100)
                b = f.read(1)
                f.seek(100)
                f.write(bytes([b[0] ^ 1]))
            else:  # other contents and a date of now, as ransomware does
                f.truncate(0)
                f.write(os.urandom(5000))
        spoilt.append(name)
    lab.lose_pc()
    code, out = run("recover", p("d0"), "a.brodalf")
    check(code == 0 and "2 files" in out and "no version of a file" in out, "%s: they are counted" % kind, out)
    for name in ("Docs/o0.txt", "Docs/o1.txt"):
        check("in the place of " + name in out, "%s: %s is named" % (kind, name), out)
    code, out = lab.restore_all()
    now = pc_files()
    for name in ("Docs/o0.txt", "Docs/o1.txt"):
        check(now.get(name) == first[name], "%s: %s is the last good version" % (kind, name))
    check(now.get("Docs/o2.txt") == state["Docs/o2.txt"], "%s: the whole one is the last" % kind)
    code, out = run("leftovers", "a.brodalf", p("d0"))
    check(out.count("in the place of") >= 2, "%s: leftovers lists every one" % kind, out)
    code, out = run("leftovers", "a.brodalf", p("d0"), "--json")
    check(out.count('"in_the_place_of"') == 2, "%s: and as JSON" % kind, out)
    run("catch-up", "a.brodalf", "--keep")
    code, out = run("status", "a.brodalf")
    check("no version of a file" not in out, "%s: dealt with" % kind, out)


def named_as_theirs():
    """A file only the copy of the database there knows: it is named, too."""
    story("named-theirs")
    start("plain")
    run("drive", "a.brodalf", p("d1"), "Blue")
    run("backup", "a.brodalf", p("d0"), p("d1"), "--scan")
    edit(["Docs/new%d.txt" % i for i in range(4)])
    run("backup", "a.brodalf", p("d1"), "--scan", cut_after=3)
    named = [f for f in sorted(tree("d1")) if "/Docs/new" in f and not f.endswith(TMP)]
    check(named, "one has its name", str(sorted(tree("d1"))))
    put("d1/" + named[0], b"changed by a person" * 50)
    lab.lose_pc()
    run("recover", p("d0"), "a.brodalf")
    run("take-in", "a.brodalf", p("d1"))
    code, out = run("leftovers", "a.brodalf", p("d1"))
    check("in the place of Docs/" + os.path.basename(named[0]) in out, "it is named with its file", out)


def named_damaged():
    story("named")
    start("plain")
    put("Docs/car.damaged.jpg", new_bytes())
    put("Docs/car.jpg", new_bytes())
    run("backup", "a.brodalf", p("d0"), "--scan")
    edit(["Docs/car.damaged.jpg", "Docs/car.jpg", "Pics/x.jpg", "Pics/y.jpg"])
    state = pc_files()
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=3)
    lab.lose_pc()
    run("recover", p("d0"), "a.brodalf")
    code, out = lab.restore_all()
    back("a file named like a damaged copy", state)


def with_the_pc():
    story("alive")
    start("plain")
    run("scan", "a.brodalf")
    edit(["Docs/o0.txt", "Docs/o1.txt"])
    run("backup", "a.brodalf", p("d0"), cut_after=0)
    edit(["Docs/o1.txt"])
    state = pc_files()
    code, out = run("status", "a.brodalf")
    check("take-in" not in out, "nothing is to be brought in", out)
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(code == 0 and "take-in" not in out and not lists("d0") and not temps("d0"), "the next backup goes on", out + str(sorted(tree("d0"))))
    check(pc_files() == state, "nothing on the PC changes")
    code, out = run("versions", "a.brodalf", "Docs", "o1.txt")
    v = [x for x in out.split("\n") if x.startswith("v")]
    check(len(v) == 3 and v[0].startswith("v3") and "current" in v[0], "what was read again is a version between the two", out)
    lab.lose_pc()
    run("recover", p("d0"), "a.brodalf")
    lab.restore_all()
    back("the PC lost after that", state)


def main():
    os.makedirs(lab.WORK, exist_ok=True)
    for kind in KINDS:
        group_cut(kind)
        only_reads(kind)
        for how in ("not", "wiped", "emptied"):
            read_again(kind, how)
    for kind in ("plain", "enc"):
        not_theirs(kind)
    spared()
    older_first()
    held_copy()
    named_as_theirs()
    named_damaged()
    with_the_pc()
    if lab.failures:
        print("%d failed" % len(lab.failures))
        sys.exit(1)
    print("all passed")


if __name__ == "__main__":
    main()
