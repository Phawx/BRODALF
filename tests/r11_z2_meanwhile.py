#!/usr/bin/env python3
"""Many files change while a backup runs.

The backup reads the files again that changed since the scan. When they are as many,
and look so, that a scan would have asked, it stops copying them and asks as a scan
does; the next scan, need, at-risk, status and the next backup go by that, none names
a drive to plug in, and what it took until then is undone with the rest by
--before-change. What a person does while a backup runs is backed up, unless a scan
would have asked too. The change is made between a scan and a backup without one, or
while the backup copies.

Run as  r11_z2_meanwhile.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time

from r9_x3_world import PC, Wrong, contents, expect, tree

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
TYPES = ("jpg", "png", "pdf", "docx", "mp3", "txt", "csv")
PLUG = re.compile(r"plug (?:in|it in)|connect (?:it|the drive|\")", re.I)


def make(r, ext, size=6000):
    return contents(r, ext, size)


def begun(name, n, first=True):
    pc = PC(CLI, WORK, name)
    pc.fill(n, types=TYPES, make=make)
    pc.begin()
    if first:
        pc.run("backup", pc.db, pc.at["Red"], "--scan")
        pc.days(2)
        for i in range(5):
            pc.write("d0/new%d.txt" % i, make(pc.r, "txt"))
    pc.run("scan", pc.db)
    return pc


def on_drives(pc, bad):
    n = 0
    for d in ("Red", "Blue"):
        n = max(n, len({b for b in tree(pc.at[d]).values() if b in bad}))
    return n


def open_question(pc, good, bad, most, first):
    """What everything says after the backup stopped, and the way back."""
    if pc.kinds == {"Red": "plain", "Blue": "plain"}:
        n = on_drives(pc, bad)
        expect("%d encrypted files on a drive, %d at most" % (n, most), n <= most)
    for a in ("scan", "need", "at-risk", "status"):
        said = pc.run(a, pc.db, ok=(0, 1, 2, 3, 5))
        expect("%s tells of it" % a, "ransomware" in said)
        named = [l for l in said.splitlines() if PLUG.search(l) and "unplug" not in l.lower() and "only once" not in l.lower()]
        expect("%s names no drive to plug in: %s" % (a, named[:2]), not named)
    pc.run("backup", pc.db, "--plugged", ok=(5,))
    pc.run("backup", pc.db, "--plugged", "--scan", ok=(5,))
    for a in ((["--before-change"],) if first else (["--before-change"], ["--changed"])):
        got, said = pc.restored(*a)
        lost = [p for p in good if got.get(p) != good[p] and (a[0] == "--before-change" or p in got) and good[p] in pc.held]
        expect("%s: every file a drive has is as it was: %s" % (a[0], lost[:5]), not lost)
        left = [p for p in got if got[p] in bad]
        expect("%s: nothing encrypted comes: %s" % (a[0], left[:5]), not left)


def hit_all(pc, way, keep):
    good = tree(pc.docs)
    left = 20 if way == "rename" else 0  # of a folder none of whose files is there another question is asked
    pc.hit(sorted(good)[left:], way, keep)
    return good, set(tree(pc.docs).values()) - set(good.values())


def second(way, keep, n):
    """One drive has the files; the backup to both finds all of them changed."""
    pc = begun("second-%s-%d-%d" % (way, keep, n), n)
    pc.held = set(tree(pc.docs).values()) - {b for p, b in tree(pc.docs).items() if "/new" in p}
    good, bad = hit_all(pc, way, keep)
    said = pc.run("backup", pc.db, "--plugged", ok=(5,) if way == "inplace" else (0, 2, 5))
    if way == "inplace":
        expect("the backup says why it stops", "ransomware" in said and "while" in said.lower())
    open_question(pc, good, bad, n + 5 if n < 50 else n // 4 + 2, False)
    return pc


def first_drive():
    """No drive has any of them yet, only a few others."""
    pc = begun("first", 80, first=False)
    pc.held = set()
    good, bad = hit_all(pc, "inplace", 0)
    for p in sorted(good)[:20]:  # copied before it began
        pc.write(p, good[p])
    said = pc.run("backup", pc.db, pc.at["Red"], ok=(5,))
    expect("the backup says why it stops", "ransomware" in said)
    n = on_drives(pc, bad)
    expect("%d encrypted files on the drive" % n, n <= 25)
    said = pc.run("need", pc.db, ok=(0, 1, 2, 3, 5)) + pc.run("status", pc.db, ok=(0, 1, 2, 3, 5))
    expect("need and status tell of it", said.count("ransomware") >= 2)
    expect("and that no drive has them as they were", said.count("no drive has them as they were") == 2 and "--changed" not in said)
    return pc


def while_it_copies():
    """The attack begins while a backup of all files to a second drive runs."""
    pc = PC(CLI, WORK, "copies")
    for i in range(240):
        pc.write("d%d/f%d.jpg" % (i % 6, i), contents(pc.r, "jpg", 400000))
    pc.begin()
    pc.run("backup", pc.db, pc.at["Red"], "--scan")
    pc.held = set(tree(pc.docs).values())
    good = tree(pc.docs)
    env = dict(pc.env, BRODALF_TEST_CLOCK=str(int(pc.clock)))
    p = subprocess.Popen([CLI, "backup", pc.db, pc.at["Blue"]], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    end = time.time() + 60
    while p.poll() is None and time.time() < end and sum(len(f) for _, _, f in os.walk(pc.at["Blue"])) < 12:
        time.sleep(.001)
    for rel in sorted(good, reverse=True):  # from the end: what it did not reach
        path = os.path.join(pc.docs, rel)
        with open(path, "wb") as f:
            f.write(pc.r.randbytes(5000))
    said = p.communicate()[0].decode("utf-8", "replace")
    pc.log.append("$ backup while the files change\n%s[exit %d]" % (said, p.returncode))
    pc.clock += 60
    bad = set(tree(pc.docs).values()) - set(good.values())
    met = on_drives(pc, bad)
    if p.returncode != 5:  # this PC was too fast: then the scan finds it
        expect("few encrypted files went through: %d" % met, met < 65)
        pc.run("scan", pc.db, ok=(0, 2))
        pc.run("backup", pc.db, "--plugged", ok=(5,))
    open_question(pc, good, bad, 65, False)
    return pc


def told_as_json():
    pc = begun("json", 80)
    hit_all(pc, "inplace", 100)
    said = pc.run("backup", pc.db, "--plugged", "--json", ok=(5,))
    all_of = [json.loads(l) for l in said.splitlines() if l.startswith("{")] or [json.loads(said)]
    text = json.dumps(all_of)
    expect("it says so: %s" % text[:300], re.search(r'"mass_change": (true|[1-9])', text))
    return pc


def yes_then():
    """The person says yes: it goes on as after any such question."""
    pc = begun("yes", 80)
    hit_all(pc, "inplace", 0)
    pc.run("backup", pc.db, "--plugged", ok=(5,))
    pc.run("backup", pc.db, "--plugged", "--scan", "--accept-changes")
    pc.run("backup", pc.db, "--plugged", "--scan")
    got, _ = pc.restored()
    expect("the newest are there", got == tree(pc.docs))
    said = pc.run("need", pc.db, ok=(0, 1, 2, 3, 5))
    expect("nothing is told of it any more", "ransom" not in said)
    return pc


def own(what):
    """What a person or a program does meanwhile: as a scan would take it."""
    pc = begun("own-" + what, 100)
    files = sorted(p for p in tree(pc.docs) if "/new" not in p)
    if what == "export":
        for i in range(150):
            pc.write("export/p%d.jpg" % i, make(pc.r, "jpg"))
    elif what == "tagged":  # a fifth of all
        for p in files[::5]:
            pc.write(p, make(pc.r, p.rsplit(".", 1)[-1]))
    elif what == "build":
        for i in range(300):
            pc.write("build/o%d.o" % i, make(pc.r, "o"))
        for p in files[:15]:
            pc.write(p, make(pc.r, p.rsplit(".", 1)[-1]))
    elif what == "saved-twice":
        for p in files[:8] * 3:
            pc.write(p, make(pc.r, p.rsplit(".", 1)[-1]))
    said = pc.run("backup", pc.db, "--plugged")
    said += pc.run("backup", pc.db, "--plugged", "--scan") + pc.run("need", pc.db, ok=(0, 1, 2, 3)) + pc.run("status", pc.db, ok=(0, 1, 2, 3))
    expect("it is not taken for an attack", "ransom" not in said)
    got, _ = pc.restored()
    expect("all is there in its newest version", got == tree(pc.docs) and pc.code == 0)
    return pc


def main():
    stories = {"second-%s-%d-%d" % a: (second, a) for a in (("inplace", 0, 80), ("inplace", 16, 80), ("inplace", 100, 200), ("inplace", 0, 20), ("rename", 0, 80))}
    stories.update({"first": (first_drive, ()), "copies": (while_it_copies, ()), "json": (told_as_json, ()), "yes": (yes_then, ())})
    stories.update({"own-" + w: (own, (w,)) for w in ("export", "tagged", "build", "saved-twice")})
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
