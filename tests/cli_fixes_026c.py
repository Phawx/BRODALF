#!/usr/bin/env python3
"""Helper c of the 0.26.0 critique's fixes, command line: the drive test (3,
28, 30, 31, 46), which disk a drive is (35, 36, 39, 44, 53), a drive's name
and set-up (40, 41), hints and wording (43, 45, 47, 77), free space after a
backup (79), and what was left of the 0.25.0 critique's 26 (F26) and 31
(F31). Each block fails on 0.26.0.

Run as  cli_fixes_026c.py <brodalf-cli-hw> <empty work folder> [N ...]
(POSIX only). With names, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own, BRODALF_TEST_SPACE makes a folder a small disk, BRODALF_TEST_FREE
makes the drive test small, with 64 KB test files.
"""
import glob
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FAIL = os.path.abspath(OPTS["fail"]) if "fail" in OPTS else None
KILL = os.path.abspath(OPTS["kill"]) if "kill" in OPTS else None
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW",
          "BRODALF_TEST_SPACE", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}     # folder -> "model|serial|bytes|volume serial|disk now": a disk of its own
SPACE = {}  # folder -> size in bytes: a small disk


def run(*args, env=None):
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    if SPACE:
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % kv for kv in SPACE.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and (rc not in code if isinstance(code, tuple) else rc != code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def fill(folder, n, prefix="f", size=None):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), ("contents of %s " % name) * (size // 20 + 1) if size else "contents of %s" % name)


def disk(folder, tag):
    """folder becomes a disk of its own (its own serial)."""
    HW[folder] = "Disk|S-%s|1000000000|V-%s|%s" % (tag, tag, tag)


def setup(tag, drives=(), n=6, size=None):
    """A database over a root of n files, with drives (folders, each a
    disk of its own) set up; returns (base, root, db, {name: folder})."""
    b = os.path.join(WORK, tag)
    r = os.path.join(b, "R")
    os.makedirs(r)
    disk(r, tag + "R")
    fill(r, n, size=size)
    db = os.path.join(b, "c.brodalf")
    expect(0, "%s: new" % tag, "new", db, r)
    ds = {}
    for name in drives:
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, tag + name)
        expect(0, "%s: drive %s" % (tag, name), "drive", db, d, name)
        ds[name] = d
    return b, r, db, ds


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def hint_after(text, start):
    """The command printed after start (up to the end of its line, or a ')'
    that closes the bracket it is in), as the words a shell gives it."""
    i = text.find(start)
    if i < 0:
        return None
    line = text[i:].split("\n", 1)[0]
    words = shlex.split(line.split(" says why")[0].split(" reads them back")[0])
    return words


def run_hint(what, words, code=0):
    """Runs a printed command as printed (brodalf-cli itself is this build)."""
    if words and words[0] == "brodalf-cli":
        words = words[1:]
    rc, o, e = run(*words)
    if rc != code:
        bad("%s: the hint %r exits %d, not %d\n%s%s" % (what, " ".join(words), rc, code, o, e))
    return o, e


def json_of(o):
    try:
        return json.loads(o)
    except ValueError:
        for l in o.splitlines():
            if l.startswith("{") or l.startswith("["):
                try:
                    return json.loads(l)
                except ValueError:
                    pass
    return None



MB = 1 << 20


def test_files(d):
    return sorted(glob.glob(os.path.join(d, "BRODALF", "*-drive-test", "test-*.bin")))


def cut_write(db, name, d, free, how, at=40):
    """drive-test NAME write that is cut off once at test files are there:
    how "unplug" (the drive goes) or "kill"."""
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    e["BRODALF_TEST_FREE"] = str(free)
    p = subprocess.Popen([CLI, "drive-test", db, name, "write", "--yes"], cwd=WORK, env=e, stdin=subprocess.DEVNULL,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    end = time.time() + 60
    while time.time() < end and p.poll() is None and len(test_files(d)) < at:
        pass
    if how == "kill":
        p.kill()
    else:
        unplug(d)
    out = p.communicate(timeout=60)[0]
    return p.returncode, out


def sets_done(db):
    j = json_of(run("sets", db, "--json")[1])
    return j[0]["files_done"] if j else None


def goal1(db):
    expect(0, "goal", "target", db, "1", "1")


# ---- 3: a drive test cut off partway is no pass, and clears no FAILED ----
if want("3"):
    b, r, db, ds = setup("c3", ("One",))
    goal1(db)
    one = ds["One"]
    env = {"BRODALF_TEST_FREE": str(60 * MB)}
    expect(0, "3: backup", "backup", db, "One", "--scan")
    expect(0, "3: write", "drive-test", db, "One", "write", "--yes", env=env)
    with open(test_files(one)[900], "r+b") as f:
        f.write(b"x" * 512)
    expect(2, "3: the first test fails", "drive-test", db, "One", "read", env=env, out="FAILED")
    if sets_done(db) != 0:
        bad("3: a failed drive's copies count")
    rc, out = cut_write(db, "One", one, 60 * MB, "unplug")
    plug(one)
    if rc != 4:
        bad("3: the cut write exits %d\n%s" % (rc, out))
    expect(2, "3: what waits says it was cut short", "drive-test", db, "One", env=env, out="was cut short")
    j = json_of(run("drive-test", db, "One", "--json", env=env)[1]) or {}
    if not j.get("bytes_meant", 0) > j.get("bytes_written", 0) > 0:
        bad("3: --json does not say how much was meant: %r" % j)
    expect(2, "3: read back", "drive-test", db, "One", "read", env=env, out=["Not a full test", "stays FAILED", "write"],
           no_any=["passed the drive test", "holds what it says"])
    if test_files(one):
        bad("3: the test files are still there")
    expect(None, "3: status", "status", db, no_out="holds what it says", out="it failed the drive test")
    if sets_done(db) != 0:
        bad("3: its copies count again after a test cut short")
    # The rest (a database 0.26.0 wrote, a drive full too soon): test_fixes_026c.c.

# ---- 28: a drive that only waits for its test to be read back ----
if want("28"):
    b, r, db, ds = setup("c28", ("One",))
    goal1(db)
    expect(None, "28: scan", "scan", db)
    env = {"BRODALF_TEST_FREE": str(3 * MB)}
    expect(0, "28: write", "drive-test", db, "One", "write", "--yes", env=env)
    for cmd in ("need", "at-risk"):
        o, e = expect(2, "28: %s" % cmd, cmd, db, no_any=["set up another drive", "set up 1 drive"], out='"One" would help 6 files')
        h = hint_after(o, "brodalf-cli drive-test")
        if not h or h[-1] != "read":
            bad("28: %s gives no read command\n%s" % (cmd, o))
        j = json_of(run(cmd, db, "--json")[1]) or {}
        if [x.get("needs") for x in j.get("drives_held", [])] != ["drive_test_read"]:
            bad("28: %s --json: %r" % (cmd, j.get("drives_held")))
    expect(0, "28: drives says so", "drives", db, out="drive-test %s \"One\" read" % db)
    unplug(ds["One"])
    expect(2, "28: unplugged", "need", db, no_any="set up another drive", out='"One" would help 6 files')
    plug(ds["One"])
    o, e = run_hint("28", h, 0)
    expect(2, "28: after the read back", "need", db, out='backup %s "One"' % db)

# ---- 30: free space after a drive test ----
if want("30"):
    b, r, db, ds = setup("c30", ("One",))
    SPACE[ds["One"]] = 700 * MB
    goal1(db)
    expect(None, "30: scan", "scan", db)
    for step in ("read", "remove"):
        expect(0, "30: write", "drive-test", db, "One", "write", "--yes")
        full = json_of(run("drives", db, "--json")[1])[0]["free_bytes"]
        expect(0, "30: %s" % step, "drive-test", db, "One", step)
        unplug(ds["One"])
        free = json_of(run("drives", db, "--json")[1])[0]["free_bytes"]
        if free < 690 * MB or full > 560 * MB:
            bad("30: after %s, unplugged: %d MB free recorded (%d MB with the test data)" % (step, free / MB, full / MB))
        expect(2, "30: need", "need", db, out="room for all of it", no_any="no files fit")
        plug(ds["One"])
    SPACE.clear()

# ---- 31: test files a killed test left are removed when the drive is plugged in ----
if want("31"):
    b, r, db, ds = setup("c31", ("One",), size=200000)
    goal1(db)
    expect(None, "31: scan", "scan", db)
    rc, out = cut_write(db, "One", ds["One"], 60 * MB, "kill")
    if not test_files(ds["One"]):
        bad("31: no test files left by the killed test")
    # What was written past the last file recorded goes with the next command
    # that finds the drive plugged in (one that changes things: one that only
    # reads leaves the drive as it is), and it says so. The files recorded
    # wait to be read back, as after Ctrl+C, and fill no backup.
    expect(0, "31: status leaves them", "status", db)
    if not test_files(ds["One"]):
        bad("31: a command that only reads removed the test files")
    expect(0, "31: the next command that changes things", "check", db, "One", no_out="test files:")
    expect(2, "31: nothing is backed up to it until then", "backup", db, "One", any_="waits to be read back")
    expect(2, "31: read back what was written", "drive-test", db, "One", "read", out="Not a full test")
    if test_files(ds["One"]):
        bad("31: the test files are still there")
    expect(0, "31: 1 MB kept free", "option", db, "reserve_mb", "1")
    used = sum(os.lstat(os.path.join(p, f)).st_blocks * 512 for p, _, fs in os.walk(ds["One"]) for f in fs + ["."])
    SPACE[ds["One"]] = used + MB + 500000
    expect(2, "31: the backup says what did not fit", "backup", db, "One", out="did not fit", no_out="left from a drive test")
    SPACE.clear()

# ---- 46: read back without unplugging ----
if want("46"):
    b, r, db, ds = setup("c46", ("One",))
    env = {"BRODALF_TEST_FREE": str(2 * MB), "BRODALF_TEST_PLUGGED": "boot/7"}
    expect(0, "46: write", "drive-test", db, "One", "write", "--yes", env=env)
    expect(0, "46: read at once", "drive-test", db, "One", "read", env=env, out="was not unplugged since")
    expect(0, "46: write", "drive-test", db, "One", "write", "--yes", env=env)
    env["BRODALF_TEST_PLUGGED"] = "boot/8"
    expect(0, "46: read after a replug", "drive-test", db, "One", "read", env=env, no_any="was not unplugged since")

# ---- 35: an unmounted drive's empty folder is not the drive wiped ----
if want("35"):
    b, r, db, ds = setup("c35", ("Two",), n=30)
    goal1(db)
    HW[ds["Two"]] = "||||blk:7:0@7:0"  # a disk that says nothing of itself
    HW[r] = "Disk|S-files|1000000000|V-files|blk:8:0@8:1"
    expect(0, "35: backup", "backup", db, "Two", "--scan")
    unplug(ds["Two"])
    os.makedirs(ds["Two"])  # its mount folder, on the files' disk
    was = HW[ds["Two"]]
    HW[ds["Two"]] = HW[r]
    expect((1, 4), "35: backup says plug it in", "backup", db, "Two", any_="lug \"Two\" in", no_any="--wiped")
    expect(1, "35: --wiped refused", "drive", db, ds["Two"], "--wiped", "Two", "--yes", err="on the same disk as your files")
    j = json_of(run("status", db, "--json")[1])
    if j[0]["copies_bad"] or j[0]["files_current"] != 30:
        bad("35: copies were marked missing: %r" % j[0])
    os.rmdir(ds["Two"])
    plug(ds["Two"])
    HW[ds["Two"]] = was
    expect(0, "35: the real drive is taken", "backup", db, "Two")
    # Another disk of quite another size there.
    SPACE[ds["Two"]] = 2 * 1024 * MB
    expect(0, "35: seen small", "backup", db, "Two")
    unplug(ds["Two"])
    os.makedirs(ds["Two"])
    HW[ds["Two"]] = "||||blk:9:0@9:0"
    SPACE[ds["Two"]] = 250 * 1024 * MB
    expect(1, "35: another size refused", "drive", db, ds["Two"], "--wiped", "Two", "--yes", err="not mounted")
    # Really wiped, about the same size: taken, plugged in asked first.
    SPACE[ds["Two"]] = 2 * 1024 * MB
    o, e = expect((1, 4), "35: backup", "backup", db, "Two", any_="--wiped")
    if (o + e).find("plugged in") > (o + e).find("--wiped"):
        bad("35: --wiped comes before asking whether it is plugged in\n" + o + e)
    expect(0, "35: wiped", "drive", db, ds["Two"], "--wiped", "Two", "--yes")
    SPACE.clear()

# ---- 36: an older clone of a drive ----
if want("36"):
    b, r, db, ds = setup("c36", n=8)
    goal1(db)
    card = os.path.join(b, "Card")
    os.makedirs(card)
    HW[card] = "||1000000000|V-card|c"
    expect(0, "36: drive", "drive", db, card, "Card")
    expect(0, "36: backup", "backup", db, "Card", "--scan")
    time.sleep(1.1)
    subprocess.check_call(["cp", "-a", card, card + "-clone"])
    write(os.path.join(r, "new.txt"), "a new file")
    unplug(card)
    os.rename(card + "-clone", card)
    expect(0, "36: backup to the clone", "backup", db, "Card", "--scan")
    expect(0, "36: need", "need", db, out="0 of 9 files")
    os.rename(card, card + "-clone")
    plug(card)  # the original, without new.txt
    o, e = expect(2, "36: need with the original", "need", db, any_="older copy of the drive", no_any="0 of 9 files")
    expect(None, "36: status", "status", db, any_="older copy of")
    if sets_done(db) != 0:
        bad("36: its copies count: %r" % sets_done(db))
    expect(2, "36: check", "check", db, "Card", any_="count again")
    expect(2, "36: after the check", "need", db, out="1 of 9 files", no_any="older copy of the drive")
    expect(0, "36: backup", "backup", db, "Card")
    expect(0, "36: all there", "need", db, out="0 of 9 files", no_any="older copy of the drive")

# ---- 39: a disk that says nothing at all gets the note too ----
if want("39"):
    b, r, db, ds = setup("c39")
    os.makedirs(os.path.join(b, "P1"))
    expect(0, "39: drive", "drive", db, os.path.join(b, "P1"), "P1")
    expect(0, "39: drives", "drives", db, out="cannot be told apart")

# ---- 40: a drive's name is something to see ----
if want("40"):
    b, r, db, ds = setup("c40", ("One",))
    for name in ("  ", "a\nb", "a\tb", "\u00a0", "a\u2028b"):
        d = os.path.join(b, "new")
        os.makedirs(d, exist_ok=True)
        disk(d, "new")
        expect(1, "40: drive %r" % name, "drive", db, d, name, err="name cannot")
        expect(1, "40: rename %r" % name, "drive-rename", db, "One", name, err="name cannot")
    if [m["drive"] if "drive" in m else m.get("label") for m in json_of(run("drives", db, "--json")[1])] != ["One"]:
        bad("40: something changed\n" + run("drives", db)[1])

# ---- 41: a damaged ID file: no --new where it is refused ----
if want("41"):
    b, r, db, ds = setup("c41", ("One", "Two"))
    expect(0, "41: backup", "backup", db, "One", "--scan")
    for d, offered in ((ds["One"], False), (ds["Two"], True)):
        idf = glob.glob(os.path.join(d, "BRODALF", "*", "BRODALF.media"))[0]
        with open(idf, "w") as f:
            f.write("junk")
        if offered:
            for p in glob.glob(os.path.join(d, "BRODALF", "*", "catalog-r*")):
                os.remove(p)
        o, e = expect(1, "41: drive", "drive", db, d, "Name", err=["--same", "--wiped"])
        if ("--new" in e) != offered:
            bad("41: --new %s\n%s" % ("not offered" if offered else "offered", e))

# ---- 43: the read-back hint of a plugged-in drive the command was not given ----
if want("43"):
    b, r, db, ds = setup("c43", ("One", "Tiny"))
    expect(0, "43: back up to One", "backup", db, "One", "--scan", no_any="once it is plugged in")
    o, e = expect(0, "43: back up to One again", "backup", db, "One")
    cloud = os.path.join(b, "cloud")
    os.makedirs(cloud)
    expect(0, "43: star", "star", db, "R", "f000.txt")
    expect(0, "43: place", "place", db, cloud, "Cloud folder on the laptop")
    expect(0, "43: back up to the place alone", "backup", db, "Cloud folder on the laptop", out='"One" --unread', no_any="once it is plugged in")
    unplug(ds["One"])
    expect(0, "43: with One away", "backup", db, "Cloud folder on the laptop", out="once it is plugged in")

# ---- 44: an older drive ID file is explained once, with no error report ----
if want("44"):
    b, r, db, ds = setup("c44", ("Two",))
    HW[ds["Two"]] = "||||n"
    expect(0, "44: backup", "backup", db, "Two", "--scan")
    unplug(ds["Two"])
    os.makedirs(ds["Two"])
    expect(0, "44: set up again as wiped", "drive", db, ds["Two"], "--wiped", "Two", "--yes")
    shutil.rmtree(ds["Two"])
    plug(ds["Two"])  # the disk with the older ID file
    for args in (("backup", db, "Two"), ("check", db, "Two"), ("verify", db, ds["Two"]), ("leftovers", db, ds["Two"]),
                 ("status", db, ds["Two"]), ("backup", db, ds["Two"])):
        _, o, e = run(*args)
        t = o + e
        if t.count("older drive ID file") != 1 or t.count("nothing was done") != 1:
            bad("44: %s does not say it once\n%s" % (args[0], t))
        if "report" in t.lower() or "is not a backup drive" in t:
            bad("44: %s\n%s" % (args[0], t))

# ---- 45: backup --plugged weighs what is short at the end ----
if want("45"):
    b, r, db, ds = setup("c45", ("Aa", "Bb"), n=30, size=100000)
    goal1(db)
    expect(0, "45: 1 MB kept free", "option", db, "reserve_mb", "1")
    expect(None, "45: scan", "scan", db)
    SPACE[ds["Aa"]] = 2 * MB  # some fit
    o, e = expect(0, "45: --plugged", "backup", db, "--plugged", out="may take them", no_any="wait for another drive (")
    expect(0, "45: need", "need", db, out="0 of 30")
    if "did not fit" not in o:
        bad("45: Aa took everything, so nothing was tested\n" + o)
    # Left out whole as nothing fits, the other takes them all.
    for i in range(3):
        write(os.path.join(r, "more%d.bin" % i), "x" * 300000 + str(i))
    expect(None, "45: scan", "scan", db)
    SPACE[ds["Aa"]] = 1200000
    expect(0, "45: one left out", "backup", db, "--plugged", any_="is left out")
    # With files short at the end it still exits 2.
    unplug(ds["Bb"])
    write(os.path.join(r, "big.bin"), "y" * 900000)
    expect(None, "45: scan", "scan", db)
    expect(2, "45: still short", "backup", db, "--plugged")
    SPACE.clear()

# ---- 47: small wordings ----
if want("47"):
    b, r, db, ds = setup("c47")
    expect(0, "47b: drives with none", "drives", db, out="no drives yet")
    one = os.path.join(b, "One")
    os.makedirs(one)
    disk(one, "c47One")
    # 512 MB is the setting drives and status show, at set-up and in the backup.
    SPACE[one] = 300 * MB
    expect(0, "47e: drive", "drive", db, one, "One", any_="keeps 512 MB free")
    expect(2, "47e: backup", "backup", db, "One", "--scan", any_="keeps 512 MB free", no_any=["513 MB", "514 MB", "516 MB"])
    SPACE.clear()
    expect(0, "47: backup", "backup", db, "One")
    expect(0, "47c: skip", "skip", db, "--add", "*.tmp2")
    o, e = expect(0, "47c: skip twice", "skip", db, "--add", "*.tmp2", any_="in the list already")
    if o.split("\n").count("*.tmp2") != 1:
        bad("47c: the line is listed %d times\n%s" % (o.count("*.tmp2"), o))
    old = run("skip", db)[1]
    expect(0, "47d: skip a file", "skip", db, "--add", "f000.txt")
    expect(0, "47d: scan", "scan", db)
    with open(os.path.join(b, "skip.txt"), "w") as f:
        f.write("*.tmp2\n")
    expect(0, "47d: take it in again", "skip", db, "--set", os.path.join(b, "skip.txt"))
    expect(0, "47d: scan", "scan", db, out="1 file is no longer left out by a skip rule", no_any="deleted file is back")
    expect(0, "47a: drive-lost", "drive-lost", db, "One", "lost", "--yes", out="need says", no_out="sets shows")

# ---- 53: status says two unplugged drives share a disk ----
if want("53"):
    b, r, db, ds = setup("c53", ("P1", "P2"))
    HW[ds["P2"]] = HW[ds["P1"]]
    # P2 is on another disk than it was, so what it has does not count yet.
    expect(2, "53: backup", "backup", db, "P1", "P2", "--scan")
    unplug(ds["P1"])
    unplug(ds["P2"])
    o, e = expect(0, "53: status", "status", db, out='on the same disk as the drive "P1"')
    j = json_of(run("status", db, "--json")[1])
    if sorted(x.get("same_disk_as") for x in j) != ["P1", "P2"]:
        bad("53: status --json: %r" % [x.get("same_disk_as") for x in j])

# ---- 77: what a wipe took for good ----
if want("77"):
    b, r, db, ds = setup("c77", ("One",))
    HW[ds["One"]] = "||||n"
    expect(0, "77: backup", "backup", db, "One", "--scan")
    write(os.path.join(r, "f000.txt"), "changed since, and longer")
    os.remove(os.path.join(r, "f001.txt"))
    expect(0, "77: backup", "backup", db, "One", "--scan")
    unplug(ds["One"])
    os.makedirs(ds["One"])
    expect(0, "77: wiped", "drive", db, ds["One"], "--wiped", "One", "--yes")
    expect(None, "77: before the backup", "status", db, out=["next backup copies their files", "2 copies of older versions or deleted files"])
    expect(0, "77: backup", "backup", db, "One")
    expect(0, "77: after it", "status", db, no_out="next backup copies", out="no backup copies them again")
    j = json_of(run("status", db, "--json")[1])[0]
    if j.get("copies_wiped") != 2 or j.get("copies_wiped_old") != 2:
        bad("77: --json %r of %r" % (j.get("copies_wiped_old"), j.get("copies_wiped")))

# ---- 79: free space after a first backup counts BRODALF's own files ----
if want("79"):
    # Named as BRODALF's own program, it goes to the drive.
    bindir = os.path.join(WORK, "bin")
    os.makedirs(bindir)
    shutil.copy(CLI, os.path.join(bindir, "brodalf-cli"))
    keep, CLI = CLI, os.path.join(bindir, "brodalf-cli")
    b, r, db, ds = setup("c79")
    one = os.path.join(b, "One")
    os.makedirs(one)
    disk(one, "c79One")
    SPACE[one] = 900 * MB
    expect(0, "79: drive", "drive", db, one, "One")
    ds["One"] = one
    if not glob.glob(os.path.join(ds["One"], "BRODALF", "brodalf-cli-*")):
        bad("79: the program is not on the drive, so nothing was tested")
    used = 0
    for p, _, fs in os.walk(ds["One"]):
        used += os.lstat(p).st_blocks * 512 + sum(os.lstat(os.path.join(p, f)).st_blocks * 512 for f in fs)
    unplug(ds["One"])
    free = json_of(run("drives", db, "--json")[1])[0]["free_bytes"]
    if abs(free - (900 * MB - used)) > 200000:
        bad("79: %d KB free recorded, really %d KB" % (free / 1024, (900 * MB - used) / 1024))
    plug(ds["One"])
    CLI = keep
    SPACE.clear()

# ---- F26: the preview counts the folders a backup makes ----
if want("F26"):
    b, r, db, ds = setup("f26", ("One",), n=0)
    goal1(db)
    expect(0, "F26: 1 MB kept free", "option", db, "reserve_mb", "1")
    for i in range(700):
        write(os.path.join(r, "d%02d" % (i % 20), "e%04d" % i, "f.txt"), "file %d" % i)
    expect(0, "F26: scan", "scan", db)
    ENV["BRODALF_TEST_FOLDER_ROOM"] = "1"
    for size in (2 * MB, 3 * MB + 300000):
        SPACE[ds["One"]] = size + 2 * MB
        j = json_of(run("preview", db, "One", "--json")[1])
        _, o, e = run("backup", db, "One", "--json")
        k = json_of(o)
        k = k[0] if isinstance(k, list) else k
        a, c = j.get("files_wont_fit"), k.get("files_no_room")
        if not c or abs(a - c) > 3:
            bad("F26: the preview says %r files do not fit, the backup %r" % (a, c))
    SPACE.clear()

# ---- F31: one copy; an empty folder where nothing fits ----
if want("F31"):
    b, r, db, ds = setup("f31", ("One",))
    goal1(db)
    os.makedirs(os.path.join(r, "empty"))
    SPACE[ds["One"]] = 300 * MB
    expect(2, "F31: nothing fits", "backup", db, "One", "--scan", no_any="empty folder")
    SPACE.clear()
    expect(0, "F31: backup", "backup", db, "One", out="1 empty folder made")
    write(os.path.join(r, "f000.txt"), "changed since, and longer")
    expect(0, "F31: backup", "backup", db, "One", "--scan")
    expect(0, "F31: drive-lost", "drive-lost", db, "One", "lost", "--yes", out="short of the 1 copy you want", no_any="1 copies")

# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
