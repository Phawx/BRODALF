#!/usr/bin/env python3
"""The state of drives, scans and backup roots as the command line says it.

ransom  a root whose files are gone with as many unknown ones in their place:
        called possible ransomware, with the restore first; roots, need, scan
        and JSON say so; changed and restore --changed name it as not
        included, before and after, and the restore ends with 2.
moved   a root whose files are gone with nothing in their place is not called
        that.
old     need and at-risk say when the scan they count from is old.
went    a drive that was emptied is said to be set up again with --wiped, not to
        be plugged in again; the others are backed up.

Run as  r1_e5_cli.py <brodalf-cli-hw> <empty work folder> <r1_e5_clock library>  (POSIX only)
"""
import json
import os
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
ENV = dict(os.environ)
for k in list(ENV):
    if k.startswith("BRODALF_") or k == "LD_PRELOAD":
        ENV.pop(k)
for d in ("state", "tmp", "home"):
    os.makedirs(os.path.join(WORK, d))
ENV.update(BRODALF_LOG=os.path.join(WORK, "state", "brodalf.log"), BRODALF_STATE=os.path.join(WORK, "state"),
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"),
           BRODALF_TEST_HW=";".join("%s=Disk|SERIAL%d|%d|%d|%d" % (os.path.join(WORK, d), i, 10 ** 12, i, i)
                                    for i, d in enumerate(("Docs", "Pics", "red", "blue"))))


def p(*parts):
    return os.path.join(WORK, *parts)


def run(code, what, *args, has=(), lacks=(), ahead=0):
    env = dict(ENV, LD_PRELOAD=os.path.abspath(sys.argv[3]), BRODALF_TEST_AHEAD=str(ahead)) if ahead else ENV
    r = subprocess.run([CLI] + list(args), cwd=WORK, env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=180)
    out = r.stdout + r.stderr
    if code is not None and r.returncode != code:
        bad("%s: exit %d, expected %d\n%s" % (what, r.returncode, code, out))
    flat = " ".join(out.split())
    for h in has:
        if h not in flat:
            bad("%s lacks %r\n%s" % (what, h, out))
    for h in lacks:
        if h in flat:
            bad("%s has %r\n%s" % (what, h, out))
    return r.stdout


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def db(name):
    for d in ("Docs", "Pics", "red", "blue"):
        shutil.rmtree(p(d), ignore_errors=True)
    for i in range(60):
        put(p("Docs", "d%02d.txt" % i), b"document %d " % i * 20)
        put(p("Pics", "p%02d.jpg" % i), b"picture %d " % i * 20)
    os.makedirs(p("red"))
    os.makedirs(p("blue"))
    c = p(name + ".brodalf")
    run(0, "new", "new", c, p("Docs"), p("Pics"))
    run(0, "scan", "scan", c)
    run(0, "drive", "drive", c, p("red"), "Red")
    run(0, "drive", "drive", c, p("blue"), "Blue")
    run(0, "backup", "backup", c, "Red", "Blue")
    return c


# ---- ransom
c = db("ransom")
for i in range(60):
    os.remove(p("Docs", "d%02d.txt" % i))
    put(p("Docs", "d%02d.txt.locked" % i), os.urandom(200))
    put(p("Pics", "p%02d.jpg" % i), os.urandom(200))
run(None, "scan of an encrypted root", "scan", c, has=["60 files the database does not know are in", "ransomware encrypted the files"])
run(None, "roots", "roots", c, has=["with others in their place: ransomware?"])
o = run(2, "need", "need", c, has=["That can mean ransomware encrypted your files and renamed them", "unplug your backup drives now", "restore this backup root into another folder"])
if o.find(" restore ") < 0 or o.find(" restore ") > o.find("--gone"):
    bad("need does not put the restore before --gone\n" + o)
j = json.loads(run(None, "roots --json", "roots", c, "--json"))
if [r["name"] for r in j if r.get("may_be_ransomware")] != ["Docs"]:
    bad("roots --json does not mark Docs: %s" % j)
note = "restore --changed brings none of its 60 files back"
run(None, "status", "status", c, has=["ransomware that renames files leaves it"])
run(None, "changed", "changed", c, "Red", has=["That can mean ransomware encrypted your files", "--root Docs"])
out = p("undo")
run(2, "restore --changed", "restore", c, out, "--changed", has=[note])
got = sum(len(f) for _, _, f in os.walk(out))
if got != 60:
    bad("restore --changed put back %d files, expected the 60 of Pics" % got)
run(0, "restore --root", "restore", c, p("docs-back"), "--root", "Docs")
if sum(len(f) for _, _, f in os.walk(p("docs-back"))) != 60:
    bad("restore --root Docs did not bring its 60 files back")

# ---- moved
c = db("moved")
for i in range(60):
    os.remove(p("Docs", "d%02d.txt" % i))
run(None, "scan of an emptied root", "scan", c, lacks=["ransomware"])
run(2, "need, emptied root", "need", c, has=["did not find 60 of its files"], lacks=["ransomware"])

# ---- old
c = db("old")
run(0, "need, new scan", "need", c, lacks=["hours ago"])
LATER = 6 * 3600 + 60
run(0, "need, old scan", "need", c, ahead=LATER, has=["6 hours ago: files changed since are not counted (scan first)"])
run(0, "at-risk, old scan", "at-risk", c, ahead=LATER, has=["6 hours ago: files changed since are not counted (scan first)"])
if json.loads(run(0, "need --json, old scan", "need", c, "--json")).get("oldest_scan_ms", 0) <= 0:
    bad("need --json has no oldest_scan_ms")

# ---- went
c = db("went")
put(p("Docs", "new.txt"), b"new")
run(0, "scan", "scan", c)
shutil.rmtree(p("red", "BRODALF"))
run(None, "backup with a drive emptied", "backup", c, "Red", "Blue", has=["wiped or reformatted, set it up again", "--wiped"], lacks=["plug it in again", "Plug it in again"])
run(None, "backup of the other", "backup", c, "Blue", has=["Blue"])
if not any("new.txt" in f for _, _, f in os.walk(p("blue"))):
    bad("the other drive did not get the new file")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all good")
