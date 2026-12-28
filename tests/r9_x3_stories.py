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

With --files each story has an attack, with the first and the last few files too
few for a warning and the person's own work in the same scans; and in the end
every file is in its newest good state, or named. With --parts too the attack leaves
the first 5 to 5000 bytes of the files, or every other block, and some of its waves
hit after the scan, so that the backup meets them.

Run as  r9_x3_stories.py <brodalf-cli-hw> <empty work folder> [seed | first-last]... [--files] [--parts] [--keep]
"""
import os
import random
import re
import shutil
import sys
import time

from r9_x3_world import BEFORE, OPAQUE, PC, SAYS, Wrong, expect, same, tree
from r9_x3_world import contents as make

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
PARTS = "--parts" in sys.argv


def ordinary(pc, r):
    """Something a person does; new names and contents only."""
    contents = pc.contents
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
    pc.attack, pc.yes, pc.past, pc.held, pc.contents = seed % 2 == 1, 0, {}, set(), make  # held: what a drive has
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
    out = pc.run("catch-up", pc.db, ok=(0, 2))
    if "Restore it from the drives" in out:  # too much came with the other drive for that folder to be told by its files
        pc.run("restore", pc.db, pc.docs, *(("--before-change",) if "--before-change" in said and pc.attack else ()), ok=(0, 2))
        had = tree(pc.docs)
        out = pc.run("catch-up", pc.db, ok=(0, 2))
    said += out
    if silent:
        expect("nothing is told of a change of many files", not SAYS.search(said) and "changed or gone at once" not in said)
    if "--before-change" in said:
        now = tree(pc.docs)
        expect("no encrypted file came with the catch-up", not [p for p in now if now[p] in bad and had.get(p) != now[p]])
        pc.run("catch-up", pc.db, "--before-change" if pc.attack else "--accept-changes", ok=(0, 2))
    pc.run("scan", pc.db, ok=(0, 2))
    if pc.attack and "--before-change" in pc.run("catch-up", pc.db, ok=(0, 2)):  # what waits still is of a change of the person's own
        pc.run("catch-up", pc.db, "--accept-changes", ok=(0, 2))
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


NOISY = (".bin", ".sav")  # what they were cannot be told from what they are
MAYBE = OPAQUE + (".docx", ".xlsx", ".doc", ".pdf", ".mp3") if PARTS else ()  # nor always of these, where some of them is left


def newest(what, pc, good, got, said, bad):
    """Every file in its newest good state, or named."""
    for p in sorted(good):
        have, named = got.get(p), "Docs/%s" % p in said
        if have == good[p] or (good[p] not in pc.held and have not in bad):
            continue  # what no drive has, its database need not know either
        if (p.endswith(NOISY + MAYBE) and named) or p in pc.alone:
            pc.unsure += 1
            continue
        # Found by the scan that raised the alarm, or that found as many files changed, it is of the change, whatever it looks like: named, and
        # the newer version is one command away (not_sure).
        if "--changed" in what and p in pc.near and named and have in pc.past.get(p, ()):
            continue
        if p in pc.asked_with and named and have in pc.past.get(p, ()):
            pc.unsure += 1
            pc.back_for.add(p)
            continue
        raise Wrong("%s: %s is %s, not in its newest good state%s%s" % (
            what, p, "missing" if have is None else "encrypted" if have in bad else "older" if have in pc.past.get(p, ()) else "something else",
            "" if good[p] in pc.held else " (which no drive has)", "" if named else ", and not named"))
    left = [p for p, b in got.items() if b in bad and "Docs/%s" % p not in said and p.replace(".locked", "") not in pc.alone]
    mine = set(re.findall(r"Docs/([^,\s]+)", " ".join(re.findall("own work.*", said))))
    wrong = [p for p in mine if got.get(p) in bad]
    expect("%s: no encrypted file is called the person's own work: %s" % (what, wrong[:5]), not wrong)
    expect("%s: no encrypted file: %s" % (what, left[:5]), not left)


def not_sure(pc, said):
    """The newer versions of what came older, though nothing tells whether that was the change, by the command that is said."""
    for date in re.findall(r"--before-change --before \"([0-9: -]+)\" --not-sure", said)[-1:]:
        pc.newer.update(pc.restored("--before-change", "--before", date, "--not-sure")[0])


def newer_came(pc, good, said="", undone=""):
    if undone and re.search(r"You said on [0-9: -]+ that\s+this\s+change\s+was\s+yours\. If you did not make that change(?:.*\n){1,4}?.*--before \"%s\"" % re.escape(undone), said):
        return  # the person's own change, taken back by its own date: its files are not in doubt
    # Named with the drive that has it, where it was backed up after what this PC knew.
    there = set(re.findall(r"^  Docs/(\S+): v\d+ is from there, on ", said, re.M))
    missing = [p for p in sorted(pc.back_for - there) if good[p] in pc.held and pc.newer.get(p) != good[p]]
    expect("the newer versions come: %s" % missing[:5], not missing)


WAY = re.compile(r"brodalf-cli restore \S+ <folder to restore to> --before-change(?: --before \"([0-9: -]+)\")?$")
WHEN = re.compile(r"(?:by the scan of|scan of|found (?:it|them) from) (\d{4}-\d\d-\d\d \d\d:\d\d)")


def ways(said, mine):
    """The ways back that the output names, each as the options of restore and the
    date with it, but those of a change that the person made, by its date."""
    out, when = [], ""
    for line in said.splitlines():
        m = WHEN.search(line)
        when = m[1] if m else "" if "in a change of many files at once" in line else when  # the one that waits: no date is given
        m = WAY.search(line.strip())
        if m and (when > mine or not when):
            out.append(["--before-change"] + (["--before", m[1]] if m[1] else []))
    return out


def files_story(seed):
    r = random.Random(seed * 7 + 3)
    kinds = [r.choice(("plain", "plain", "enc", "hide")) for _ in range(2)]
    pc = PC(CLI, WORK, "f%d" % seed, red=kinds[0], blue=kinds[1], seed=seed)
    yield pc
    pc.attack, pc.yes, pc.past, pc.held, pc.unsure, pc.told, pc.bad = True, 0, {}, set(), 0, False, 0
    pc.alone = set()  # alone: hit where the same scan found none that can be told
    # What the person changed shortly before: where many at once, or it cannot be told, --changed gives them as before that, and names each.
    pc.bursts, pc.near, pc.newer = [], set(), {}
    pc.asked_with, pc.back_for = set(), set()  # the person's work that the scan of an alarm found; and of that what came older
    types = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv") + r.choice(((), (), ("bin",), ("bin", "sav")))
    r2 = random.Random(seed * 1000003 + 7)  # for --parts alone: the rest of the story is as without
    keep = every = 0
    if PARTS:
        types += r2.choice(((), ("heic", "mp4"), ("doc", "gz")))
        pc.size = lambda e: r2.choice((1500, 4000, 14000, 14000, 40000)) if e != "bin" else 1500
        if r2.random() < .4:
            every = r2.choice((512, 4096))
        else:
            keep = r2.choice((0, 5, 16, 100, 5000))
    contents = pc.contents = lambda r, e: make(r, e, pc.size(e)) if PARTS else make(r, e)
    pc.fill(r.randint(30, 160), folders=r.randint(2, 8), types=types, make=contents)
    pc.begin()
    pc.run("backup", pc.db, "--plugged", "--scan")

    def know():
        for p, b in tree(pc.docs).items():
            if b not in pc.past.setdefault(p, []):
                pc.past[p].append(b)

    know()
    pc.held |= set(tree(pc.docs).values())
    waits = None  # since when a question about the person's own work waits: the attack is found by scans of the same one
    for _ in range(r.randint(0, 3)):
        pc.days(r.randint(1, 9))
        was, began = tree(pc.docs), time.time() + pc.clock - 3600
        ordinary(pc, r)
        worked = {p for p, b in tree(pc.docs).items() if was.get(p, b) != b}
        if backup(pc, r, ["Red", "Blue"]):
            waits, pc.asked_with = None, set()
        else:
            waits = waits or began
        if waits:
            pc.asked_with |= worked
        else:
            pc.bursts.append((time.time() + pc.clock, worked))
    pc.days(r.choice((1, 6, 20)))
    mine = time.strftime("%Y-%m-%d %H:%M", time.localtime(waits or time.time() + pc.clock - 3600))
    pc.near = {p for at, files in pc.bursts if at > time.time() + pc.clock - 8 * 86400 for p in files}
    good, bad = tree(pc.docs), set()  # good: each file as the person had it last
    order = sorted(good)
    r.shuffle(order)
    way = r.choice(("inplace", "rename"))
    few = r.random() < .15
    head = r.choice(([], [1], [2], [1, 2], [5], [9]))
    body = [r.randint(3, 9)] if few else r.choice(([12], [12, 14], [int(.4 * len(order))], [int(.15 * len(order)) + 10], [len(order)]))
    tail = [] if few else r.choice(([], [1], [2], [1, 1], [2, 1], [4]))
    if few:
        head = []
    first, refused, hits = True, False, 0
    for n in head + body + tail:
        now, order = order[:n], order[n:]
        now = [p for p in now if p in good]
        if not now:
            continue
        meanwhile = PARTS and r2.random() < .3
        if meanwhile:
            pc.run("scan", pc.db, ok=(0, 2))
        pc.hit(now, way, keep, every)
        hits += len([p for p in now if not p.endswith(NOISY + MAYBE)])  # of which that they are encrypted can be told
        pc.alone |= set() if [p for p in now if not p.endswith(NOISY + MAYBE)] else {p for p in now if p.endswith(MAYBE)}
        after = tree(pc.docs)
        fresh = {after[p if way == "inplace" else p + ".locked"] for p in now}
        bad |= fresh
        worked = set()
        if r.random() < .75:  # the person works on, and the same scan finds it
            for p in r.sample(order, min(len(order), r.randint(1, 5))):
                good[p] = contents(r, p.rsplit(".", 1)[-1])
                pc.write(p, good[p])
                worked.add(p)
            for i in range(r.randint(0, 2)):
                e = r.choice(("txt", "jpg", "docx", "bin"))
                p = "%s/own%d-%d.%s" % (os.path.dirname(r.choice(sorted(good))), len(order), i, e)
                good[p] = contents(r, e)
                pc.write(p, good[p])
        know()
        if not meanwhile:
            pc.run("scan", pc.db, ok=(0, 2))
            pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
        to = ["Red", "Blue"] if first else [r.choice(("Red", "Blue"))] if r.random() < .4 else ["Red", "Blue"]
        first = False
        pc.run("backup", pc.db, *(pc.at[d] for d in to), ok=(0, 2, 5))
        if meanwhile:  # what it did not meet, the next scan finds
            asked = pc.code == 5
            pc.run("scan", pc.db, ok=(0, 2))
            pc.run("scan", pc.db, "--gone", "Docs", ok=(0, 2))
            if not asked and r2.random() < .5:
                pc.days(.1)
                pc.near |= worked
                if len(now) + len(worked) >= 10 and 4 * (len(now) + len(worked)) >= len(after):
                    pc.asked_with |= worked
                continue  # nothing of it is on a drive but what the backup met
            pc.run("backup", pc.db, *(pc.at[d] for d in to), ok=(0, 2, 5))
            expect("once a backup met many files that changed, the next asks", pc.code == 5 or not asked)
        if pc.code == 5 or (len(now) + len(worked) >= 10 and 4 * (len(now) + len(worked)) >= len(after)):
            pc.asked_with |= worked
        pc.near |= worked
        if pc.code:
            pc.asked_with |= pc.near  # it asks about all that a drive has not
        if pc.code == 5:
            if r.random() < .5:
                refused = True
                break
            pc.run("backup", pc.db, *(pc.at[d] for d in to), "--accept-changes", ok=(0, 2))
            pc.yes += 1
        pc.held |= set(tree(pc.docs).values())
        pc.days(r.choice((.05, .5, 1, 5)))
    pc.bad = hits
    for p in [p for p in pc.past if p.endswith(".locked")]:
        pc.past.pop(p)

    def seen(files):  # encrypted ones there of which that can be told
        return len([p for p, b in files.items() if b in bad and not p.replace(".locked", "").endswith(NOISY + MAYBE)])

    here = refused and r.random() < .6
    if here:
        got, said = pc.restored("--before-change")
        newest("restore --before-change on the same PC", pc, good, got, said, bad)
        got, said = pc.restored("--changed")
        listed = pc.run("changed", pc.db)
        there = tree(pc.docs)
        # What is as the person had it is there; all else comes with it.
        newest("restore --changed and what is there", pc, good, {**{p: b for p, b in there.items() if b not in bad}, **got}, said + listed, bad)
        over = [p for p in got if p in good and there.get(p) == good[p] and got[p] != good[p] and "Docs/%s" % p not in said]
        # One or two among many that the person edited: nothing tells what that change was.
        expect("restore --changed gives no older version of the person's own work: %s" % over[:5], not over or seen(there) < 3)
        not_sure(pc, "".join(pc.log))
        newer_came(pc, good)
        pc.told = True
        return
    pc.days(1)
    pc.lose_pc()
    one, other = r.sample(("Red", "Blue"), 2)
    alone = r.random() < .5
    if alone:
        pc.away(other)
    said = pc.run("recover", pc.at[one], pc.db)
    behind = not alone and "newer copy of the database" in said
    if behind and r.random() < .5:  # as the output says
        said += pc.run("take-in", pc.db, other)
        behind = False
    pc.told = bool(SAYS.search(said))
    how = r.choice(("change", "change", "date", "plain"))
    offered = ways(said, mine)
    if how == "plain" or not offered:
        out, words = pc.restored()
        expect("a restore that brings encrypted files is no plain success", pc.code == 2 or pc.yes or seen(out) < 3)
        said += words
        pc.told |= "NOTE: " in words
        offered = ways(words, mine)
        expect("it names the way back", offered or seen(out) < 3)
        if not offered:
            how = "none"
    more = offered[0] if offered else []
    date = re.search(r'--before-change\n(?:.*\n){0,8}?or every file as it was at that time.*\n.*--before "([0-9: -]+)"', said)
    if how == "date" and date and date[1] > mine:
        more = ["--before", date[1]]
    words = pc.run("restore", pc.db, pc.docs, *more, ok=(0, 2))
    not_sure(pc, words)
    said += words
    if alone or behind:
        if alone:
            pc.back(other)
        said += pc.run("take-in", pc.db, other)
    said += pc.run("scan", pc.db, ok=(0, 2)) + pc.run("catch-up", pc.db, ok=(0, 2))
    if "catch-up %s --before-change" % pc.db in said:
        said += pc.run("catch-up", pc.db, "--before-change", ok=(0, 2))
    said += pc.run("scan", pc.db, ok=(0, 2)) + pc.run("catch-up", pc.db, ok=(0, 2))
    if seen(tree(pc.docs)) < 3 and not more:  # one or two files: said by nobody
        bad = set()
        good = {p: b for p, b in good.items() if tree(pc.docs).get(p) == b}
    newest("in the end (%s)" % how, pc, good, tree(pc.docs), said, bad)
    not_sure(pc, "".join(pc.log))
    newer_came(pc, good, said, more[-1] if more[:2] == ["--before-change", "--before"] else "")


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
            for pc in (files_story if "--files" in sys.argv else story)(seed):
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
