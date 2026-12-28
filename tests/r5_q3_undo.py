#!/usr/bin/env python3
"""A change of many files at once that was backed up can still be undone.

burst    15 of 60 files are encrypted and backed up without a word, then the
         rest, backed up with --accept-changes. The date the program gives is
         from before both; changed, restore --changed, a plain restore and its
         plan say it too; the restore to it gives every file as it was.
rename   the files come back encrypted under other names, the old ones gone
weeks    two such changes, three weeks apart: each has its own date
undone   once the files are back as they were and backed up, nothing is said
few      a few edits are no such change

Run as  r5_q3_undo.py <brodalf-cli-hw> <r5_q3_past> <empty work folder>
"""
import hashlib
import json
import os
import re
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
    os.makedirs(p("pc", "docs"))
    os.makedirs(p("A"))
    os.makedirs(p("B"))
    for i in range(60):
        with open(p("pc", "docs", "f%02d.txt" % i), "w") as f:
            f.write("file %d as it was\n" % i * 50)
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


def dates(out):
    return re.findall(r'--before "([^"]+)"', out)


def back(date, want, what):
    dest = p("out-" + re.sub(r"\W", "", what))
    run("restore", "f.brodalf", dest, "--before", date, code=0)
    got = tree(dest)
    if got != want:
        bad("%s: %d of %d files are as they were, %d others" % (what, sum(got.get(k) == v for k, v in want.items()), len(want),
                                                               len(set(got) - set(want))))


def past(dest="past"):
    r = subprocess.run([PAST, p("f.brodalf"), p(dest), p("A"), p("B")], env=env(), capture_output=True, text=True, timeout=300)
    if r.returncode:
        bad("r5_q3_past: exit %d\n%s%s" % (r.returncode, r.stdout, r.stderr))
    return r.stdout.splitlines()


# ---- burst ----------------------------------------------------------------
clean = begin("burst")
encrypt(range(15 - 1))
run("backup", "f.brodalf", p("A"), "--scan", code=0)
time.sleep(1.1)
between = tree(p("pc", "docs"))
encrypt(range(14, 60))
run("backup", "f.brodalf", p("A"), "--scan", code=5)
out = run("backup", "f.brodalf", p("A"), "--accept-changes", code=0, has=["14 files changed or gone:"])
d = list(dict.fromkeys(dates(out)))  # the first is in two commands: an answered change is undone by its date alone
if len(d) != 2:
    bad("the backup gives %r, not two dates" % d)
else:
    back(d[0], clean, "the date before both")
    back(d[1], between, "the date before the later one")
run("backup", "f.brodalf", p("B"), code=0)
say = ["46 files were changed or gone by the scan of", '--before "%s"' % d[0]]
run("changed", "f.brodalf", code=0, has=say)
run("restore", "f.brodalf", p("o1"), "--changed", has=say)
run("restore", "f.brodalf", p("o2"), code=0, has=say)
run("restore-plan", "f.brodalf", code=0, has=say)
run("restore", "f.brodalf", p("o3"), "--before", d[0], code=0, lacks=["more than usual, and"])
j = of_json("restore", "f.brodalf", p("o4"))
if j.get("before_change") != d[0] or j.get("files_differ_since_change") != 60:
    bad("restore --json: %r %r" % (j.get("before_change"), j.get("files_differ_since_change")))
j = of_json("restore", "f.brodalf", p("o5"), "--changed")
if d[0] not in j.get("nothing_to_restore", ""):
    bad("restore --changed --json: %r" % j)
got = past()
if got != ["46 0 14 60", "planned 60", "restored 60"] or tree(p("past")) != clean:
    bad("the files it hit, restored alone: %r" % got)

# ---- undone ----------------------------------------------------------------
case = "burst"
for n in clean:
    shutil.copyfile(p("past", n), p("pc", "docs", n))
run("backup", "f.brodalf", p("A"), p("B"), "--scan", code=0)
quiet = ["more than usual, and"]
run("changed", "f.brodalf", code=0, lacks=quiet)
run("restore", "f.brodalf", p("o6"), code=0, lacks=quiet)
if tree(p("o6")) != clean or past("past2"):
    bad("undone: still offered, or not back")

# ---- rename ----------------------------------------------------------------
clean = begin("rename")
encrypt(range(40, 60), new_name=True)
with open(p("pc", "docs", "f00.txt"), "a") as f:
    f.write("an edit of my own\n")
run("backup", "f.brodalf", p("A"), "--scan", code=5)
d = dates(run("backup", "f.brodalf", p("A"), "--accept-changes", code=0))
run("backup", "f.brodalf", p("B"), code=0)
with open(p("pc", "docs", "new since.txt"), "w") as f:
    f.write("made after it\n")
run("backup", "f.brodalf", p("A"), "--scan", code=0)
back(d[0], clean, "renamed")
got = past()
# My own edit was found by the scan that raised the alarm: whose it is cannot be told, so it goes back with them.
if got != ["21 20 0 21", "planned 21", "restored 21"] or tree(p("past")) != {k: v for k, v in clean.items() if k not in
                                                                          ["f%02d.txt" % i for i in range(1, 40)]}:
    bad("the files it hit, restored alone: %r" % got)

# ---- weeks -----------------------------------------------------------------
clean = begin("weeks")
encrypt(range(60), 0x11)
run("scan", "f.brodalf")
run("backup", "f.brodalf", p("A"), p("B"), "--accept-changes", code=0)
first = tree(p("pc", "docs"))
clock = 21 * DAY
encrypt(range(60), 0x22)
run("scan", "f.brodalf")
run("backup", "f.brodalf", p("A"), p("B"), "--accept-changes", code=0)
d = list(dict.fromkeys(dates(run("changed", "f.brodalf", code=0))))
if len(d) != 2:
    bad("two changes three weeks apart give %r" % d)
else:
    back(d[0], first, "the later")
    back(d[1], clean, "the earlier")

# ---- few -------------------------------------------------------------------
begin("few")
encrypt(range(8))
run("backup", "f.brodalf", p("A"), p("B"), "--scan", code=0)
run("restore", "f.brodalf", p("o1"), code=0, lacks=quiet)
if past():
    bad("8 edits are offered to be undone")

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
