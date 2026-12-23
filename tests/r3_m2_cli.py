#!/usr/bin/env python3
"""Ransomware as the command line tells it: unplug the backup drives, clean
the PC, and only then plug one in, check it and restore. Every command that
finds it says so in that order, before any command to run.

root    a backup root with other files in the place of its own
mass    many files changed at once
drive   a drive whose copies were replaced

Run as  r3_m2_cli.py <brodalf-cli-hw> <empty work folder>  (POSIX only)
"""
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


def run(code, what, *args, has=(), lacks=()):
    env = ENV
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


def order(what, out, *words):
    """each of the words, one after another"""
    flat, at = " ".join(out.split()).lower(), 0
    for w in words:
        k = flat.find(w.lower(), at)
        if k < 0:
            return bad("%s does not say %r (in that order: %s)\n%s" % (what, w, words, out))
        at = k


def said(what, *args):
    r = subprocess.run([CLI] + list(args), cwd=WORK, env=ENV, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=180)
    return r.stdout + r.stderr


# ---- root
c = db("root")
for i in range(60):
    os.remove(p("Docs", "d%02d.txt" % i))
    put(p("Docs", "d%02d.txt.locked" % i), os.urandom(200))
order("scan", said("scan", "scan", c), "unplug your backup drives now", "only once this PC is clean")
order("need", said("need", "need", c), "unplug your backup drives now", "once this PC is clean", "brodalf-cli restore")
order("status", said("status", "status", c), "ransomware", "unplug")

# ---- mass
c = db("mass")
for i in range(60):
    put(p("Docs", "d%02d.txt" % i), os.urandom(200))
order("scan, many changed", said("scan", "scan", c), "unplug your backup drives now", "only once this PC is clean")
order("need, many changed", said("need", "need", c), "unplug your backup drives now", "once this PC is clean", "--changed")
order("backup, many changed", said("backup", "backup", c, "Red"), "unplug your backup drives now", "only once this PC is clean")

# ---- renamed: half of each root, too few to hold either
c = db("renamed")
for d, n in (("Docs", "d%02d.txt"), ("Pics", "p%02d.jpg")):
    for i in range(30):
        os.remove(p(d, n % i))
        put(p(d, n % i + ".locked"), os.urandom(200))
said("scan", "scan", c)
order("restore, many renamed", said("restore", "restore", c, p("out")), "unplug your backup drives now", "once this PC is clean")

# ---- drive
c = db("drive")
for d, _, names in os.walk(p("red", "BRODALF")):
    for n in names:
        if n.endswith((".txt", ".jpg")) and n[0] in "dp":
            os.remove(os.path.join(d, n))
            put(os.path.join(d, n + ".locked"), os.urandom(300))
out = said("check", "check", c, "Red")
order("check of a drive that was hit", out, "ransomware", "unplug your backup drives now", "once this PC is clean")
if "next backup" in out:
    bad("a check that finds a drive hit speaks of the next backup to it\n" + out)
c = db("drive2")
for d, _, names in os.walk(p("red", "BRODALF")):
    for n in names:
        if n.endswith((".txt", ".jpg")) and n[0] in "dp":
            os.remove(os.path.join(d, n))
            put(os.path.join(d, n + ".locked"), os.urandom(300))
out = said("backup", "backup", c, "Red")
order("backup to a drive that was hit", out, "ransomware", "unplug", "clean")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
