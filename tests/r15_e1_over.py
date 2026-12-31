#!/usr/bin/env python3
"""After an attack was undone it is over; what is left of it, and only that, is still spoken of.

Made-up files, some of them written over with random bytes. People start BRODALF by hand for a backup now and then.

 - A change that waits for the person's word ends by itself when a scan finds none of its files as it left them:
   put back by a restore, by hand, in several steps, edited at once, or its junk thrown away. Then no scan, backup or
   restore speaks of it any more, whatever is edited later; nobody is said to have made it.
 - It does not end while one file is still as it left it.
 - Encrypted files that came with a change and are thrown away count for nothing, stop no backup, and come with
   no restore but --deleted. Files of the person's own that go still count.
 - A restore of only the changed files says how many others there are. One to a date before files were forgotten
   says that, and where to look for their copies, and ends with 2.

Run as  r15_e1_over.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep] [--deeds]
With --deeds only what the program does is held against what is right, not the sentences that it says it with.
"""
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r9_x3_world import PC, SECRET, Wrong, contents, expect, same, tree  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP, WORDS = "--keep" in sys.argv, "--deeds" not in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
STORIES = {}
CRY = re.compile(r"ransomware|WARNING|many files|changed at once|change of many|earlier, smaller burst")


def says(what, yes):
    if WORDS:
        expect(what, yes)


def story(*variants):
    def put(f):
        for v in variants or ((),):
            v = v if isinstance(v, tuple) else (v,)
            STORIES["-".join([f.__name__.replace("_", "-"), *map(str, v)])] = (f, v)
        return f
    return put


def begun(name, n=80, **more):
    pc = PC(CLI, WORK, name, **more)
    pc.fill(n)
    pc.begin()
    backup(pc)
    pc.days(20)
    return pc


def backup(pc, ok=(0,)):
    return pc.run("backup", pc.db, "--plugged", "--scan", ok=ok)


def files_of(pc):
    f = sorted(tree(pc.docs))
    pc.r.shuffle(f)
    return f


def edit(pc, files):
    """Work as a person does it: each file with new contents of its kind."""
    for p in files:
        pc.write(p, contents(pc.r, p.rsplit(".", 1)[1]))


def put(pc, files, at=None):
    for p, b in files.items():
        pc.write(p, b)


def attack(pc, files, way):
    """Random bytes over them, in place or as <name>.locked; with a backup asked for, which is refused."""
    pc.hit(files, way)
    said = pc.run("scan", pc.db)
    expect("the scan warns", "WARNING" in said)
    pc.run("backup", pc.db, "--plugged", ok=(5,))


def clear(pc):
    for p in tree(pc.docs):
        if p.endswith(".locked"):
            os.remove(os.path.join(pc.docs, p))


def quiet(pc, what, months=2):
    """Nothing speaks of an attack, and all goes on, through ordinary work after it."""
    for i in range(months):
        good = tree(pc.docs)
        for cmd in ("scan", "status", "need", "changed"):
            said = pc.run(cmd, pc.db, ok=(0, 2) if cmd == "need" else (0,))
            expect("%s: %s says nothing of an attack: %s" % (what, cmd, CRY.findall(said)), not CRY.search(said) or "is undone" in said)
        backup(pc)
        got, said = pc.restored(ok=(0,))
        same("%s: restore" % what, good, got)
        expect("%s: restore says nothing of an attack" % what, not CRY.search(said))
        got, said = pc.restored("--before-change", ok=(0,))
        same("%s: restore --before-change" % what, good, got)
        pc.days(9 + 20 * i)
        edit(pc, files_of(pc)[:3])
        pc.write("New/letter %d.txt" % i, contents(pc.r, "txt"))


def stands(pc, what):
    said = pc.run("scan", pc.db)
    expect("%s: the scan still warns" % what, "WARNING" in said and "is undone" not in said)
    pc.run("backup", pc.db, "--plugged", ok=(5,))


def ends(pc, what, rest=0):
    """rest: so many files that nobody can say who changed or deleted; each is named."""
    said = pc.run("scan", pc.db)
    says("%s: the scan says that it is over" % what, ("is undone, but for %d files" % rest if rest else "is undone: no file is as it left it") in said)
    says("%s: it names those" % what, len(re.findall(r"in the days of the change of many files, which is undone", said)) == rest)
    expect("%s: and warns of nothing" % what, "WARNING" not in said)
    expect("%s: nobody is said to have made it" % what, not re.search(r"yours|you made", said))


# ---- an alarm ends when nothing is left of it

@story(("inplace", "restore"), ("rename", "restore"), ("inplace", "by-hand"), ("rename", "by-hand"))
def undone(name, way, how):
    pc = begun(name)
    good = tree(pc.docs)
    attack(pc, files_of(pc)[:40], way)
    if how == "restore":
        got, said = pc.restored("--before-change")
        same("--before-change", good, got)
        pc.days(1)
        shutil.rmtree(pc.docs)
        os.makedirs(pc.docs)
        put(pc, got)
    else:
        put(pc, {p: b for p, b in good.items() if tree(pc.docs).get(p) != b})
        clear(pc)
    ends(pc, "undone")
    same("the PC", good, tree(pc.docs))
    quiet(pc, "undone")


@story("inplace", "rename")
def in_steps(name, way):
    pc = begun(name)
    good = tree(pc.docs)
    hit = files_of(pc)[:40]
    attack(pc, hit, way)
    for part in (hit[:20], hit[20:30], hit[30:39]):
        put(pc, {p: good[p] for p in part})
        for p in part:
            if way == "rename":
                os.remove(os.path.join(pc.docs, p + ".locked"))
        pc.days(1)
        if way == "inplace":
            stands(pc, "%d of 40 back" % (hit.index(part[-1]) + 1))
        else:
            expect("it is not over", "is undone" not in pc.run("scan", pc.db))
    put(pc, {hit[39]: good[hit[39]]})
    clear(pc)
    ends(pc, "all back")
    quiet(pc, "in steps")


@story(("inplace", 0), ("inplace", 1), ("rename", 0))
def edited_at_once(name, way, between):
    """The person edits before the next scan, some of the files that were put back among them; or between two steps."""
    pc = begun(name)
    good = tree(pc.docs)
    hit = files_of(pc)[:40]
    attack(pc, hit, way)
    if between:
        put(pc, {p: good[p] for p in hit[:20]})
        edit(pc, [p for p in sorted(good) if p not in hit][:3])
        pc.days(1)
        stands(pc, "half of it back")
    put(pc, {p: good[p] for p in hit[20 * between:]})
    clear(pc)
    edit(pc, hit[:3] + [p for p in sorted(good) if p not in hit][4:6])
    pc.write("New/one.docx", contents(pc.r, "docx"))
    ends(pc, "undone and edited")
    quiet(pc, "edited")


@story("inplace", "rename")
def a_drive_away(name, way):
    pc = begun(name)
    good = tree(pc.docs)
    edit(pc, sorted(good)[:4])
    good = tree(pc.docs)
    pc.away("Blue")
    backup(pc)
    pc.days(3)
    attack(pc, files_of(pc)[:40], way)
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    put(pc, got)
    clear(pc)
    ends(pc, "undone")
    backup(pc)
    pc.back("Blue")
    pc.days(30)
    quiet(pc, "with Blue back")


@story("one-first", "both")
def two_folders(name, how):
    """Two backup roots, hit days apart: the one that is put right does not end the other."""
    pc = PC(CLI, WORK, name)
    pc.fill(60)
    pc.begin()
    more = pc.p("pc/More")
    os.makedirs(more)
    for i in range(60):
        with open(os.path.join(more, "m%d.txt" % i), "wb") as f:
            f.write(contents(pc.r, "txt"))
    pc.run("add", pc.db, more)
    backup(pc)
    pc.days(9)
    good, other = tree(pc.docs), tree(more)
    attack(pc, sorted(good)[:40], "inplace")
    pc.days(2)
    for p in sorted(other)[:40]:
        with open(os.path.join(more, p), "wb") as f:
            f.write(pc.r.randbytes(1500))
    pc.run("scan", pc.db)
    put(pc, {p: b for p, b in good.items() if tree(pc.docs).get(p) != b})
    pc.days(1)
    if how == "one-first":
        stands(pc, "one of two folders put right")
    for p, b in other.items():
        with open(os.path.join(more, p), "wb") as f:
            f.write(b)
    ends(pc, "both put right")
    backup(pc)
    pc.days(9)
    edit(pc, sorted(good)[:3])
    backup(pc)
    expect("a restore says nothing of it", not CRY.search(pc.restored(ok=(0,))[1]))


@story(("docx", 1, 4), ("docx", 3, 4), ("pdf", 12, 6), ("xlsx", 5, 1))
def edits_in_the_week_before(name, ext, n, gap):
    """q1-3, s2-4, t1-2: an office file edited and backed up some days before is no part of an attack that is over."""
    pc = PC(CLI, WORK, name)
    for i in range(60):
        pc.write("Letters/l%02d.%s" % (i, ext if i < 14 else "jpg"), contents(pc.r, ext if i < 14 else "jpg"))
    pc.begin()
    backup(pc)
    pc.days(20)
    edit(pc, ["Letters/l%02d.%s" % (i, ext) for i in range(n)])
    backup(pc)
    good = tree(pc.docs)
    pc.days(gap)
    attack(pc, sorted(good), "inplace")
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    put(pc, good)
    ends(pc, "undone")
    quiet(pc, "undone")


@story("edited", "deleted")
def own_job(name, how):
    """The person's own big job: taken back it is over too; answered for it is as before."""
    pc = begun(name)
    good = tree(pc.docs)
    some = files_of(pc)[:40]
    for took_back in (1, 0):
        if how == "edited":
            edit(pc, some)
        else:
            for p in some:
                os.remove(os.path.join(pc.docs, p))
        expect("the scan asks", "WARNING" in pc.run("scan", pc.db))
        if took_back:
            put(pc, {p: good[p] for p in some})
            ends(pc, "taken back")
            backup(pc)
            pc.days(9)
    pc.run("backup", pc.db, "--plugged", "--accept-changes")
    pc.days(9)
    edit(pc, [p for p in sorted(good) if p not in some][:3])
    expect("nothing is asked after the answer", "WARNING" not in pc.run("scan", pc.db))
    backup(pc)


@story()
def two_of_forty_deletions_kept(name):
    """Of a clean-up that the person took back, two files stay deleted: that is no attack still going on."""
    pc = begun(name)
    good = tree(pc.docs)
    some = files_of(pc)[:40]
    for p in some:
        os.remove(os.path.join(pc.docs, p))
    pc.run("scan", pc.db)
    put(pc, {p: good[p] for p in some[2:]})
    pc.days(1)
    ends(pc, "taken back but for two", rest=2)
    for i in range(2):
        pc.days(9)
        edit(pc, some[5:8])
        expect("no word of an attack", "WARNING" not in pc.run("scan", pc.db))
        backup(pc)


# ---- and not before

@story("one-left", "encrypted-again", "never-backed-up", "small-wave-before", "gone")
def not_over(name, how):
    pc = begun(name)
    good = tree(pc.docs)
    hit = files_of(pc)[:40]
    if how == "small-wave-before":
        pc.hit(hit[:6], "inplace")
        backup(pc)
        pc.days(1)
    if how == "never-backed-up":
        pc.write("New/n.docx", contents(pc.r, "docx"))
        good["New/n.docx"] = tree(pc.docs)["New/n.docx"]
        pc.run("scan", pc.db)
        hit = ["New/n.docx"] + hit
    attack(pc, hit[6:] if how == "small-wave-before" else hit, "rename" if how == "gone" else "inplace")
    pc.days(1)
    if how == "one-left":
        put(pc, {p: good[p] for p in hit[1:]})
    elif how == "encrypted-again":
        put(pc, {p: good[p] for p in hit[3:]})
        pc.hit(hit[:3], "inplace")
    elif how == "never-backed-up":
        put(pc, {p: good[p] for p in hit[1:]})
    elif how == "small-wave-before":
        put(pc, {p: good[p] for p in hit[6:]})
    elif how == "gone":
        clear(pc)
        put(pc, {p: good[p] for p in hit[4:]})
        expect("four are not back: it is not over", "is undone" not in pc.run("scan", pc.db))
        put(pc, {p: good[p] for p in hit[:4]})
        ends(pc, "all back")
        return quiet(pc, "all back")
    said = pc.run("scan", pc.db)
    expect("not over", "is undone" not in said)
    if how != "small-wave-before":  # those are on the drives by now: a restore says so
        stands(pc, how)
    if how == "never-backed-up":
        os.remove(os.path.join(pc.docs, "New/n.docx"))
        ends(pc, "the last one thrown away")
        return quiet(pc, "thrown away")
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    put(pc, good)
    ends(pc, "all back")
    quiet(pc, "all back")


@story("inplace", "rename")
def in_a_folder_not_backed_up_now(name, way):
    """A backup root that is stopped with an attack in it: that is not undone."""
    pc = begun(name)
    good = tree(pc.docs)
    more = pc.p("pc/More")
    os.makedirs(more)
    with open(os.path.join(more, "a.txt"), "wb") as f:
        f.write(contents(pc.r, "txt"))
    pc.run("add", pc.db, more)
    backup(pc)
    pc.days(3)
    attack(pc, files_of(pc)[:40], way)
    pc.run("root-stop", pc.db, "Docs")
    expect("stopped is not undone", "is undone" not in pc.run("scan", pc.db))
    pc.days(3)
    pc.run("root-resume", pc.db, "Docs", ok=None)
    stands(pc, "backed up again")
    put(pc, good)
    clear(pc)
    ends(pc, "undone")


@story()
def a_new_one_is_seen(name):
    """The next attack after one that is over is warned of like the first."""
    pc = begun(name)
    good = tree(pc.docs)
    attack(pc, files_of(pc)[:40], "inplace")
    put(pc, good)
    ends(pc, "undone")
    backup(pc)
    for way in ("rename", "inplace"):
        pc.days(5)
        attack(pc, files_of(pc)[:30], way)
        got, said = pc.restored("--before-change")
        same("--before-change", good, got)
        put(pc, good)
        clear(pc)
        ends(pc, "undone again")
        quiet(pc, "undone again", 1)
        good = tree(pc.docs)
        backup(pc)


@story()
def junk_left_lying(name):
    """The files are back, and the encrypted ones lie beside them: they go on the drives like any file, and a
    restore names them, but the person's next edits are not refused."""
    pc = begun(name)
    good = tree(pc.docs)
    attack(pc, files_of(pc)[:40], "rename")
    put(pc, good)
    ends(pc, "all originals back")
    backup(pc)
    pc.days(9)
    edit(pc, sorted(good)[:3])
    good.update({p: tree(pc.docs)[p] for p in sorted(good)[:3]})
    backup(pc)
    got, said = pc.restored("--before-change")
    same("--before-change leaves the junk out", good, got)
    expect("and says so", re.search(r"new with that change|came with (?:the|that) change", said))
    clear(pc)
    said = pc.run("scan", pc.db)
    expect("clearing it raises nothing: " + said, "WARNING" not in said)
    quiet(pc, "cleared")


# ---- files that an attack left, thrown away

@story("days", "at-once", "new-pc", "accepted")
def junk(name, how):
    """t1-3, q1-2: encrypted files are on the drives; all is put right; the junk goes."""
    pc = begun(name, 120 if how == "days" else 40)
    good = tree(pc.docs)
    hit = files_of(pc)[:80 if how == "days" else 34 if how == "accepted" else 26]
    for i in range(0, len(hit), 20 if how == "days" else 100):
        pc.hit(hit[i:i + (20 if how == "days" else 100)], "rename")
        backup(pc, ok=(0, 5))
        if pc.code == 5:
            pc.run("backup", pc.db, "--plugged", "--accept-changes")
        pc.days(1)
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    if how == "new-pc":
        pc.lose_pc()
        pc.run("recover", pc.at["Red"], pc.db, ok=None)
        os.makedirs(pc.docs, exist_ok=True)
        for p, b in got.items():
            pc.write(p, b)
        pc.run("scan", pc.db, ok=(0, 2))
        said = pc.run("catch-up", pc.db, "--undo-change", ok=None)
        got, said = pc.restored("--before-change")
        return same("--before-change on the new PC", good, got)
    put(pc, good)
    clear(pc)
    n = len(hit)
    said = pc.run("scan", pc.db)
    says("the junk is named by number", re.search(r"^%d files that came with a change of many files at once" % n, said, re.M))
    says("and no question asked of it: " + said, "deleted-forget" not in said)
    expect("no warning: " + said, "WARNING" not in said)
    got, said = pc.restored("--changed")
    same("--changed brings none of it", {}, got)
    got, said = pc.restored("--before-change")
    same("--before-change brings none of it", good, got)
    got, said = pc.restored("--deleted")
    expect("--deleted has it", len(got) == n and all(p.endswith(".locked") for p in got))
    got, said = pc.restored(ok=(0,))
    expect("a restore of everything does not ask about it: " + said, "deleted from their folders before" not in said)
    quiet(pc, "junk cleared")


@story("vault", "gpg", "deleted")
def own_files_still_count(name, how):
    """The person's own encrypted files, and files that go by themselves, count when they go."""
    pc = PC(CLI, WORK, name)
    for i in range(60):
        ext = "bin" if how == "vault" and i < 40 else "txt"
        pc.write("d/f%d.%s" % (i, ext), pc.r.randbytes(1500) if ext == "bin" else contents(pc.r, ext))
    pc.begin()
    backup(pc)
    pc.days(9)
    gone = sorted(tree(pc.docs))[:40]
    if how == "vault":
        gone = [p for p in tree(pc.docs) if p.endswith(".bin")]
    if how == "gpg":
        for p in gone:
            pc.write(p + ".gpg", pc.r.randbytes(1600))
            os.remove(os.path.join(pc.docs, p))
        pc.run("backup", pc.db, "--plugged", "--scan", "--accept-changes")
        pc.days(9)
        gone = [p for p in tree(pc.docs) if p.endswith(".gpg")]
    was = tree(pc.docs)
    for p in gone:
        os.remove(os.path.join(pc.docs, p))
    expect("the scan warns that they are gone", "WARNING" in pc.run("scan", pc.db))
    got, said = pc.restored("--changed")
    same("--changed brings them", {p: was[p] for p in gone}, {p: b for p, b in got.items() if p in gone})


# ---- everything, or a part that says so

@story("inplace", "rename")
def everything(name, way):
    pc = begun(name)
    edit(pc, sorted(tree(pc.docs))[:3])
    backup(pc)
    good = tree(pc.docs)
    pc.days(4)
    hit = files_of(pc)[:40]
    attack(pc, hit, way)
    got, said = pc.restored("--before-change")
    same("--before-change", good, got)
    got, said = pc.restored("--changed")
    same("--changed", {p: good[p] for p in hit}, {p: b for p, b in got.items() if p in hit})
    expect("--changed says how many others there are: " + said, "%d other files that your drives hold are not" % (80 - len(got)) in said)


# ---- forgotten files

@story("plain", "folder", "one", "encrypted", "came-later", "scope")
def forgotten(name, how):
    pc = PC(CLI, WORK, name, **({"red": "enc", "blue": "enc"} if how == "encrypted" else {}))
    for i in range(30):
        pc.write("Tax/2024/f%d.txt" % i if i < 6 else "Other/f%d.txt" % i, contents(pc.r, "txt"))
    pc.begin()
    backup(pc)
    if how == "came-later":
        pc.days(5)
        for i in range(6):
            os.remove(os.path.join(pc.docs, "Tax/2024/f%d.txt" % i))
            pc.write("Tax/2025/g%d.txt" % i, contents(pc.r, "txt"))
        backup(pc)
    was = tree(pc.docs)
    pc.days(10)
    gone = [p for p in was if p.startswith("Tax/")]
    for p in gone[:1] if how == "one" else gone:
        os.remove(os.path.join(pc.docs, p))
    pc.run("scan", pc.db)
    said = pc.run("deleted-forget", pc.db, *(("Docs", "Tax") if how == "folder" else ("--all",)), ok=(1,))
    says("the question says what goes: " + said, "not even as of\nan earlier date" in said or how == "encrypted")
    pc.run("deleted-forget", pc.db, *(("Docs", "Tax") if how == "folder" else ("--all",)), "--yes")
    backup(pc)
    n = 1 if how == "one" else 6
    import time
    day = time.strftime("%Y-%m-%d", time.gmtime(time.time() - (72 if how != "came-later" else 78) * 86400))
    pc.days(40)
    if how == "scope":
        got, said = pc.restored("--before", day, "--root", "Docs", "--path", "Other", ok=(0,))
        return expect("nothing of the folder asked for was forgotten", "forgotten since" not in said and len(got) == 24)
    got, said = pc.restored("--before", day, ok=(2,))
    expect("it says how many were forgotten: " + said, "%d file%s there then, and %s forgotten since" % (n, " was" if n == 1 else "s were", "was" if n == 1 else "were") in said)
    expect("it does not say every file is there", not re.search(r"^every file is", said, re.M))
    if how == "encrypted":
        expect("nothing to find by hand", "by hand\n" not in said.replace("cannot be found by hand", "") and "encrypted copies" in said)
    else:
        under = re.search(r"under (\S+), and copy", said) or re.search(r"under (\S+) and other", said)
        expect("it says where: " + said, under)
        rels = [os.path.join(d, f) for d, _, fs in os.walk(pc.at["Red"]) for f in fs]
        expect("and there they are", any("/%s/" % under.group(1) in p for p in rels))
    said = pc.run("restore-plan", pc.db, "--before", day, ok=(2,))
    expect("the plan says it too", "forgotten since" in said)
    pc.restored("--before", time.strftime("%Y-%m-%d", time.gmtime(time.time() + pc.clock - 86400)), ok=(0,))
    pc.restored(ok=(0,))


def main():
    os.makedirs(WORK, exist_ok=True)
    bad = 0
    for name, (f, v) in STORIES.items():
        if ONLY and not any(o in name for o in ONLY):
            continue
        pcs = []
        init = PC.__init__

        def noted(self, *a, _i=init, **k):
            _i(self, *a, **k)
            pcs.append(self)
        PC.__init__ = noted
        try:
            f(name, *v)
            print("ok   " + name, flush=True)
            wrong = 0
        except Wrong as e:
            wrong = 1
            print("FAIL %s: %s" % (name, e))
            for pc in pcs:
                print("\n".join("     " + x for x in "\n".join(pc.log[-3:]).splitlines()[:60]))
            sys.stdout.flush()
        PC.__init__ = init
        bad += wrong
        if not KEEP and not wrong:
            shutil.rmtree(os.path.join(WORK, name), ignore_errors=True)
    print("%d wrong" % bad)
    return bad != 0


sys.exit(main())
