#!/usr/bin/env python3
"""A restore into a backup root's own folder that ends with files not given
back: the next scan does not take them for deleted, need, at-risk and status
say that they are not here, and the same restore brings them.

away     one drive is elsewhere; two backup roots, each with its own rest
stop     Ctrl+C in the middle
kill     kill -9 in the middle
part     one folder is restored; a file deleted outside it is still found so
older    the newest contents were never backed up, the older ones are away
parent   every root at once, into the folder that they are all in
keep     the person says that they are gone: catch-up --keep
done     nothing is left over: a file deleted after a whole restore is deleted
pass     the passphrase was missing
other    a restore into another folder notes nothing
catch    catch-up brings them as well

Run as  r4_n1_restore.py <brodalf-cli-hw> <empty work folder>  (POSIX only)
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
failures = []
case = ""


def bad(what):
    failures.append(case + ": " + what)
    print("FAIL:", case + ":", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
BASE = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
for d in ("state", "tmp", "home"):
    os.makedirs(os.path.join(WORK, d))
BASE.update(BRODALF_LOG=os.path.join(WORK, "state", "brodalf.log"), BRODALF_STATE=os.path.join(WORK, "state"),
            TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))


def p(*parts):
    return os.path.join(WORK, case, *parts)


def env():
    e = dict(BASE)
    e["BRODALF_TEST_HW"] = ";".join("%s=Disk|SERIAL%d|%d|%d|%d" % (p(d), i, 10 ** 12, i, i) for i, d in enumerate(("pc", "A", "B")))
    e["BRODALF_TEST_VOLUMES"] = p("A") + ";" + p("B")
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


def scan(new=0, changed=0, deleted=0, missing=0):
    out = run("scan", "f.brodalf", code=0, has=["%d new, %d changed, 0 moved or renamed, %d deleted" % (new, changed, deleted)])
    if missing and "not brought up to date yet" not in out:
        bad("the scan does not say that files are not here yet\n" + out)
    if not missing and "not brought up to date yet" in out:
        bad("the scan still says that files are not here yet\n" + out)
    if "ransomware" in out:
        bad("the scan speaks of ransomware\n" + out)


def missing(n):
    out = run("need", "f.brodalf", "--json")
    try:
        have = json.loads(out)["files_missing_here"]
    except (ValueError, KeyError):
        return bad("need --json: " + out[:400])
    if have != n:
        bad("need: %d files not here, expected %d" % (have, n))


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def files(top):
    got = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                got[os.path.relpath(os.path.join(d, n), top)] = f.read()
    return got


def same(want, top="pc"):
    got = files(p(top))
    if got != want:
        bad("%s differs: lacks %s, has %s, differs %s" % (top, sorted(set(want) - set(got))[:5], sorted(set(got) - set(want))[:5],
                                                        sorted(k for k in want if k in got and want[k] != got[k])[:5]))


def begin(name, roots=("Docs",), n=12, size=20):
    """n files a root on both drives, and one more (new.txt, sub/new2.txt) on B alone."""
    global case
    case = name
    for r in roots:
        for i in range(n):
            put(p("pc", r, "f%04d.txt" % i), (b"%s %d " % (r.encode(), i)).ljust(size, b"x") + os.urandom(8))
        for i in range(3):
            put(p("pc", r, "sub", "s%d.txt" % i), os.urandom(30))
    os.makedirs(p("A"))
    os.makedirs(p("B"))
    run("new", "f.brodalf", *["pc/" + r for r in roots], code=0)
    scan(new=len(roots) * (n + 3))
    run("drive", "f.brodalf", "A", "A", code=0)
    run("drive", "f.brodalf", "B", "B", code=0)
    run("backup", "f.brodalf", "--plugged", code=0)
    away("A")
    for r in roots:
        put(p("pc", r, "new.txt"), os.urandom(40))
        put(p("pc", r, "deep", "er", "new2.txt"), os.urandom(40))
    run("backup", "f.brodalf", "B", "--scan", code=0)
    back("A")
    return files(p("pc"))


def away(d):
    os.rename(p(d), p("." + d))


def back(d):
    os.rename(p("." + d), p(d))


def lose(*roots):
    for r in roots:
        shutil.rmtree(p("pc", r))
        os.makedirs(p("pc", r))


# ---- away
want = begin("away", ("Docs", "Pics"))
away("B")
lose("Docs", "Pics")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=2)
run("restore", "f.brodalf", "pc/Pics", "--root", "Pics", code=2)
missing(4)
for _ in range(2):
    scan(missing=4)
missing(4)
run("need", "f.brodalf", code=2, has=["4 of 34 files", "Docs/new.txt: not here", "Pics/deep/er/new2.txt: not here"])
run("at-risk", "f.brodalf", has=["4 of 34 files are short of it", "Docs/new.txt"])
run("status", "f.brodalf", has=["not brought up to date yet"])
run("deleted", "f.brodalf", has=["no deleted files"])
back("B")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=0, has=["2 restored"])
missing(2)
scan(missing=2)
run("restore", "f.brodalf", "pc/Pics", "--root", "Pics", code=0, has=["2 restored"])
missing(0)
same(want)
scan()
os.remove(p("pc", "Docs", "new.txt"))
os.remove(p("pc", "Pics", "f0001.txt"))
scan(deleted=2)

# ---- stop, kill
for name, sig in (("stop", signal.SIGINT), ("kill", signal.SIGKILL)):
    want = begin(name, n=60, size=6 * 1024 * 1024)
    lose("Docs")
    r = subprocess.Popen([CLI, "restore", "f.brodalf", "pc/Docs", "--root", "Docs"], cwd=p(), env=env(), stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    until = time.time() + 120
    while time.time() < until and r.poll() is None and not any(f.endswith(".txt") for f in os.listdir(p("pc", "Docs"))):
        time.sleep(0.002)
    r.send_signal(sig)
    r.wait(120)
    left = len(want) - sum(f.endswith(".txt") for _, _, names in os.walk(p("pc", "Docs")) for f in names)
    print("%s: %d of %d files are not back" % (name, left, len(want)))
    if not left:
        bad("the restore was over before it could be cut")
    if name == "stop":
        missing(left)
    scan(missing=left)
    missing(left)
    run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=0, has=["%d restored" % left])
    missing(0)
    same(want)
    scan()
    shutil.rmtree(p())

# ---- part
want = begin("part")
away("B")
shutil.rmtree(p("pc", "Docs", "deep"))
os.remove(p("pc", "Docs", "f0003.txt"))
os.remove(p("pc", "Docs", "new.txt"))
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", "--path", "deep", code=2)
missing(1)
scan(deleted=2, missing=1)
missing(1)
back("B")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", "--path", "deep", code=0, has=["1 restored"])
missing(0)
scan()
want.pop("Docs/f0003.txt")
want.pop("Docs/new.txt")
same(want)

# ---- older
want = begin("older")
put(p("pc", "Docs", "new.txt"), b"never backed up")
scan(changed=1)
away("B")
lose("Docs")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=2)
scan(missing=2)
run("need", "f.brodalf", has=["no drive has the last version of 1 of these, but the restore brings an older one: run it again"], lacks=["the next scan takes"])
back("B")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", has=["2 restored"])
same(want)
missing(0)
scan(changed=1)

# ---- parent
want = begin("parent", ("Docs", "Pics"))
away("B")
lose("Docs", "Pics")
run("restore", "f.brodalf", "pc", code=2)
missing(4)
scan(missing=4)
back("B")
run("restore", "f.brodalf", "pc", code=0, has=["4 restored"])
same(want)
missing(0)
scan()

# ---- keep
want = begin("keep")
away("B")
lose("Docs")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=2)
scan(missing=2)
run("catch-up", "f.brodalf", "--keep", code=0)
scan(deleted=2)
missing(0)

# ---- catch-up brings them too
want = begin("catch")
away("B")
lose("Docs")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=2)
back("B")
run("catch-up", "f.brodalf", code=0)
same(want)
missing(0)
os.remove(p("pc", "Docs", "new.txt"))
scan(deleted=1)

# ---- pass
begin("pass")
BASE["BRODALF_NEW_PASSPHRASE"] = BASE["BRODALF_PASSPHRASE"] = "a long pass phrase"
run("passphrase", "f.brodalf", code=0)
run("encrypt-folder", "f.brodalf", "Docs", "deep", code=0)
put(p("pc", "Docs", "deep", "s.txt"), b"secret" * 9)
want = files(p("pc"))
run("backup", "f.brodalf", "--plugged", "--scan", code=0)
del BASE["BRODALF_NEW_PASSPHRASE"], BASE["BRODALF_PASSPHRASE"]
lose("Docs")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", has=["17 restored"])
scan(missing=1)
BASE["BRODALF_PASSPHRASE"] = "a long pass phrase"
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=0, has=["1 restored"])
same(want)
scan()
del BASE["BRODALF_PASSPHRASE"]

# ---- done
want = begin("done")
lose("Docs")
run("restore", "f.brodalf", "pc/Docs", "--root", "Docs", code=0)
same(want)
os.remove(p("pc", "Docs", "new.txt"))
scan(deleted=1)

# ---- other
want = begin("other")
away("B")
run("restore", "f.brodalf", "elsewhere", "--root", "Docs", code=2)
missing(0)
os.remove(p("pc", "Docs", "new.txt"))
scan(deleted=1)

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
