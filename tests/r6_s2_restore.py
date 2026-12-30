#!/usr/bin/env python3
"""A restore after a change of many files at once says first what it brings
back as that change left it, and undoing one leaves later work alone.

waves   files encrypted in place, a few first, backed up without a word, then
        many: a restore of everything, and its plan, say first that the few
        come back as they are now, and how to get them as they were; one of a
        folder the change did not touch says nothing
later   the change was backed up; undoing it (as the window does) leaves out
        and names the files edited, or deleted untouched, after it
weeks   files hit again by a second such change come back too

Run as  r6_s2_restore.py <brodalf-cli-hw> <r6_s2_past> <empty work folder>
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time

CLI, PAST, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
DAY = 86400
failures = []
case = ""
shutil.rmtree(WORK, ignore_errors=True)
BASE = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
for d in ("state", "tmp", "home"):
    os.makedirs(os.path.join(WORK, d))
BASE.update(BRODALF_LOG=os.path.join(WORK, "state", "brodalf.log"), BRODALF_STATE=os.path.join(WORK, "state"),
            TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
clock = 0


def bad(what):
    failures.append(case + ": " + what)
    print("FAIL:", case + ":", what)


def p(*parts):
    return os.path.join(WORK, case, *parts)


def env():
    e = dict(BASE)
    e["BRODALF_TEST_HW"] = ";".join("%s=Disk|SERIAL%d|%d|%d|%d" % (p(d), i, 10 ** 12, i, i) for i, d in enumerate(("pc", "A", "B")))
    e["BRODALF_TEST_VOLUMES"] = p("A") + ";" + p("B")
    if clock:
        e["BRODALF_TEST_CLOCK"] = str(clock)
    return e


def run(*args, code=None, has=(), lacks=()):
    r = subprocess.run([CLI] + list(args), cwd=p(), env=env(), stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    out = r.stdout + r.stderr
    flat = " ".join(out.split())
    if code is not None and r.returncode != code:
        bad("%s: exit %d, expected %d\n%s" % (" ".join(args), r.returncode, code, out))
    for h in has:
        if h not in flat:
            bad("%s lacks %r\n%s" % (" ".join(args), h, out))
    for h in lacks:
        if h in flat:
            bad("%s has %r\n%s" % (" ".join(args), h, out))
    return out


def of_json(*args):
    r = subprocess.run([CLI] + list(args) + ["--json"], cwd=p(), env=env(), stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    return json.loads(r.stdout)


def tree(top):
    held = {}
    for at, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(at, n), "rb") as f:
                held[os.path.relpath(os.path.join(at, n), top)] = hashlib.sha256(f.read()).hexdigest()
    return held


def begin(name):
    global case, clock
    case, clock = name, 0
    os.makedirs(p("pc", "docs", "other"))
    os.makedirs(p("A"))
    os.makedirs(p("B"))
    for i in range(60):
        with open(p("pc", "docs", "f%02d.txt" % i), "w") as f:
            f.write("file %d as it was\n" % i * 50)
    for i in range(5):
        with open(p("pc", "docs", "other", "o%d.txt" % i), "w") as f:
            f.write("other %d\n" % i)
    run("new", "f.brodalf", p("pc", "docs"), code=0)
    run("drive", "f.brodalf", p("A"), "A", "--new", code=0)
    run("drive", "f.brodalf", p("B"), "B", "--new", code=0)
    run("backup", "f.brodalf", p("A"), p("B"), "--scan", code=0)
    time.sleep(1.1)
    return tree(p("pc", "docs"))


def encrypt(numbers, salt=0x5A, new_name=False):
    for i in numbers:
        path = p("pc", "docs", "f%02d.txt" % i)
        with open(path, "rb") as f:
            data = bytes(b ^ salt for b in f.read()) + b"LOCK%d" % salt
        if new_name:
            os.remove(path)
            path += ".locked"
        with open(path, "wb") as f:
            f.write(data)


def past(dest="past"):
    r = subprocess.run([PAST, p("f.brodalf"), p(dest), p("A"), p("B")], env=env(), capture_output=True, text=True, timeout=300)
    if r.returncode:
        bad("r6_s2_past: exit %d\n%s%s" % (r.returncode, r.stdout, r.stderr))
    return r.stdout.splitlines()


# ---- waves -----------------------------------------------------------------
# 14 files are encrypted in place and backed up without a word, then the rest.
clean = begin("waves")
encrypt(range(14))
run("backup", "f.brodalf", p("A"), "--scan", code=0)
run("restore-plan", "f.brodalf", lacks=["of many files at once"])
time.sleep(1.1)
encrypt(range(14, 60))
run("backup", "f.brodalf", p("A"), "--scan", code=5)
say = ["46 files were changed in a change of many files at once", "NOTE: 14 files were rewritten in that change, or in a smaller one", "--changed"]
run("restore-plan", "f.brodalf", code=2, has=say)
out = run("restore", "f.brodalf", p("o1"), code=2, has=say)
if out.find("NOTE: 14 files") > out.find("restore: "):
    bad("said after the restore, not first")
j = of_json("restore-plan", "f.brodalf")
if (j["files_changed_in_change"], j["files_back_as_change_left_them"], j["files_gone_in_change"]) != (46, 14, 0):
    bad("restore-plan --json: %r" % j)
run("restore", "f.brodalf", p("o2"), "--changed", lacks=["of many files at once: that"])
if tree(p("o2")) != {k: v for k, v in clean.items() if not k.startswith("other")}:
    bad("--changed does not give the files as they were")
# What the change did not touch is restored without a word of it.
run("restore", "f.brodalf", p("o3"), "--path", "other", code=0, lacks=["of many files at once", "NOTE:"])
run("restore", "f.brodalf", p("o4"), "--path", "f03.txt", code=2, has=["NOTE: 1 file was rewritten"])

# ---- later -----------------------------------------------------------------
# Backed up all the same; then files are edited, written anew and deleted.
clean = begin("later")
encrypt(range(14))
run("backup", "f.brodalf", p("A"), "--scan", code=0)
time.sleep(1.1)
encrypt(range(14, 50))
run("backup", "f.brodalf", p("A"), "--scan", code=5)
run("backup", "f.brodalf", p("A"), "--accept-changes", code=0)
got = past("before")
if got[0] != "back 50 later 0":
    bad("right after: %r" % got)
time.sleep(1.1)
for n in ("f03.txt", "f30.txt", "f55.txt"):  # of the first wave, the second, neither
    with open(p("pc", "docs", n), "w") as f:
        f.write("my later work\n")
os.remove(p("pc", "docs", "f31.txt"))  # encrypted, so deleted: wanted back
os.remove(p("pc", "docs", "f56.txt"))  # deleted on purpose
run("backup", "f.brodalf", p("A"), "--scan", code=0)
got = past()
# Nothing shows who deleted f56.txt: it is not called their work, but said on its own.
if got != ["back 48 later 3", "later docs/f03.txt", "later docs/f30.txt", "later docs/f55.txt", "gone docs/f56.txt", "restored 48"]:
    bad("after later work: %r" % got)
want = {"f%02d.txt" % i: clean["f%02d.txt" % i] for i in range(50) if i not in (3, 30)}
if tree(p("past")) != want:
    bad("not the files the change hit, each as it was")
j = of_json("restore-plan", "f.brodalf")
if j.get("files_differ_since_change") != 52:
    bad("restore-plan --json: %r" % j)

# ---- weeks -----------------------------------------------------------------
# A later change of many files is no work of the user's: undoing the earlier
# one undoes both.
clean = begin("weeks")
encrypt(range(60), 0x11)
run("scan", "f.brodalf")
run("backup", "f.brodalf", p("A"), p("B"), "--accept-changes", code=0)
clock = 21 * DAY
encrypt(range(60), 0x22)
run("scan", "f.brodalf")
run("backup", "f.brodalf", p("A"), p("B"), "--accept-changes", code=0)
got = past()
if got != ["back 60 later 0", "restored 60"]:
    bad("two changes: %r" % got)

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
