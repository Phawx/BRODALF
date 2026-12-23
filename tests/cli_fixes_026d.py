#!/usr/bin/env python3
"""Helper d of the fixes to the 0.26.0 critique: long names, restores by a
date, the mass-change guard and restoring. Each block is named by the
critique's finding number it checks; "25-27" and so on are findings of the
0.25.0 critique.

Run as  cli_fixes_026d.py <brodalf-cli-hw> <empty work folder>
        [--fail=<fail_io.so>] [--kill=<kill_at_rename.so>]
        [--fixture=<cli_fixture>] [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own, so the copies count, and BRODALF_TEST_SPACE makes a folder a
small disk.
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FAIL = os.path.abspath(OPTS["fail"]) if "fail" in OPTS else None
KILL = os.path.abspath(OPTS["kill"]) if "kill" in OPTS else None
FIXTURE = os.path.abspath(OPTS["fixture"]) if "fixture" in OPTS else None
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



def tree_of(folder):
    """{path below folder: contents} of every file there."""
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            p = os.path.join(d, f)
            with open(p, "rb") as h:
                out[os.path.relpath(p, folder)] = h.read()
    return out


def temps(folder):
    return sorted(p for p in tree_of(folder) if p.endswith(".brodalf-tmp"))


# ---- 5: names of 230 to 255 characters go to every drive, and come back -----------------
if want("5"):
    b, r, db, ds = setup("n5", ("Plain",), n=1)
    PW = {"BRODALF_PASSPHRASE": "long names 5", "BRODALF_NEW_PASSPHRASE": "long names 5"}
    names = ["n%03d-" % n + "x" * (n - 9) + ".txt" for n in (237, 238, 243, 244, 249, 250, 255)]
    names += ["c" * 255, "\u65e5" * 83 + "ab.txt", "\u00e9" * 125 + ".jpg"]
    for n in names:
        write(os.path.join(r, n), "one " + n)
    for name, opts in (("Sealed", ["--encrypt"]), ("Hidden", ["--encrypt", "--hide-names"])):
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, "n5" + name)
        expect(0, "5: drive %s" % name, "drive", db, d, name, *opts, env=PW if name == "Sealed" else {"BRODALF_PASSPHRASE": "long names 5"})
        ds[name] = d
    want_tree = tree_of(r)
    for name in ds:
        expect(0, "5: back up to %s" % name, "backup", db, name, "--scan", env=PW, no_any="too long")
    first = tree_of(r)
    # New contents of each: the older copy stays, the new one goes beside it (.vN).
    for n in names:
        write(os.path.join(r, n), "two, longer " + n)
    want_tree = tree_of(r)
    for name in ds:
        expect(0, "5: back up the edits to %s" % name, "backup", db, name, "--scan", "--accept-changes", env=PW,
               no_any=["too long", "cannot"])
        expect(0, "5: check %s" % name, "verify", db, name, env=PW)
    o, e = expect(0, "5: need", "need", db, env=PW)
    for name in ds:
        others = [x for x in ds if x != name]
        for x in others:
            unplug(ds[x])
        out = os.path.join(b, "out-" + name)
        expect(0, "5: restore from %s" % name, "restore", db, out, env=PW)
        if tree_of(os.path.join(out)) != want_tree:
            bad("5: what came back from %s is not what was backed up: %s" % (
                name, sorted(set(want_tree) ^ set(tree_of(out)))[:3]))
        for x in others:
            plug(ds[x])
    # A copy found damaged is moved aside (.damaged) and written again.
    top = os.path.join(ds["Plain"], "BRODALF")
    hit = [p for p in tree_of(top) if ".versions" in p and os.path.basename(p)[:5] == "n255-"]
    if len(hit) != 1:
        bad("5: the new version of the 255-character name is not under .versions: %r" % hit)
    else:
        p = os.path.join(top, hit[0])
        with open(p, "r+b") as f:
            f.write(b"XXX")
        expect(2, "5: check finds it", "check", db, "Plain")
        expect(0, "5: written again", "backup", db, "Plain")
    # Beside a file already there: "name (restored <day>).ext".
    out = os.path.join(b, "beside")
    for n in names:
        write(os.path.join(out, n), "mine")
    expect(0, "5: keep both", "restore", db, out, "--keep-both", no_any="too long")
    got = tree_of(out)
    if sorted(v for k, v in got.items() if v != b"mine") != sorted(want_tree.values()):
        bad("5: not every long name came back beside the file there")

    # What a kill leaves is BRODALF's own, under the short name and the old one.
    if KILL:
        out = os.path.join(b, "killed")
        k = {"LD_PRELOAD": KILL, "KILL_AT_RENAME": names[6]}
        run("restore", db, out, "--yes", env=k)
        left = [p for p in temps(out) if p.startswith("~")]
        if not left:
            bad("5: a killed restore left no short temp name: %r" % temps(out))
        write(os.path.join(out, names[2] + ".brodalf-tmp"), "old style")
        write(os.path.join(out, "~0123456789abcdef01234567.brodalf-tmp"), "someone's own")
        expect(0, "5: restore again", "restore", db, out, "--yes")
        if temps(out) != ["~0123456789abcdef01234567.brodalf-tmp"]:
            bad("5: half-written files of the restore still there: %r" % temps(out))
        # On the drive: a killed backup's, cleared by the next one.
        n = "k" * 250 + ".txt"
        write(os.path.join(r, n), "three")
        run("backup", db, "Plain", "--scan", env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": n})
        left = temps(top)
        if len(left) != 1 or not os.path.basename(left[0]).startswith("~"):
            bad("5: a killed backup left %r" % left)
        expect(0, "5: back up after the kill", "backup", db, "Plain", "--scan")
        if temps(top):
            bad("5: the killed backup's temp file is still on the drive: %r" % temps(top))


def tick():
    """A time to restore to: after what was done, before what comes next."""
    time.sleep(1.1)
    t = time.strftime("%Y-%m-%d %H:%M:%S")
    time.sleep(1.1)
    return t


def before(tag, db, b, when, want_tree, sure, code=None):
    """restore, restore-plan and --json to when: the files, and the ones
    named as not known for sure."""
    out = os.path.join(b, "out-" + tag)
    code = code if code is not None else 2 if sure else 0
    o, e = expect(code, "2 %s: restore" % tag, "restore", db, out, "--before", when)
    got = {k: v.decode() for k, v in tree_of(out).items()}
    if got != want_tree:
        bad("2 %s: restored %r, not %r\n%s%s" % (tag, got, want_tree, o, e))
    named = sorted(l.split(" (")[0].strip() for l in o.splitlines() if l.startswith("  R/"))
    if named != sorted(sure):
        bad("2 %s: named as not sure: %r, not %r\n%s" % (tag, named, sorted(sure), o))
    if ("R/back.txt" in sure) and "restore-version" not in o:
        bad("2 %s: no way to another version is given\n%s" % (tag, o))
    o, e = expect(code, "2 %s: plan" % tag, "restore-plan", db, "--before", when)
    if (("not known for sure" in o) != bool(sure)):
        bad("2 %s: restore-plan does not say it\n%s" % (tag, o))
    for args in (("restore-plan", db), ("restore", db, out)):
        j = json_of(expect(code, "2 %s: %s --json" % (tag, args[0]), *(args + ("--before", when, "--json")))[0]) or {}
        if sorted("%s/%s" % (x["root"], x["path"]) for x in j.get("not_sure", [])) != sorted(sure) or \
                j.get("files_not_sure") != len(sure):
            bad("2 %s: %s --json says %r" % (tag, args[0], j))


# ---- 2: a restore to a date, for files that went back to something since ----------------
if want("2"):
    b, r, db, ds = setup("t2", ("Usb",), n=0)
    names = {"back.txt": "one", "dated.txt": "one", "plain.txt": "A", "seen.txt": "one", "gone.txt": "g", "zettel.txt": "a file with a name of its own",
             "again.txt": "a1"}
    for n, x in names.items():
        write(os.path.join(r, n), x)
    bk = ("backup", db, "Usb", "--scan")
    expect(0, "2: day 1", *bk)
    d1 = tick()
    # Day 2: edits, a rename, a file deleted.
    os.utime(os.path.join(r, "dated.txt"), (1700000000, 1700000000))
    for n in ("back.txt", "plain.txt", "seen.txt", "dated.txt"):
        write(os.path.join(r, n), "two two")
    os.rename(os.path.join(r, "zettel.txt"), os.path.join(r, "notiz.txt"))
    os.unlink(os.path.join(r, "gone.txt"))
    expect(0, "2: day 2", *bk)
    d2 = tick()
    # Day 3: the old copy of one is put back, the rename undone, the deleted one made again.
    for n in ("back.txt", "dated.txt"):
        write(os.path.join(r, n), "one")
    os.utime(os.path.join(r, "dated.txt"), (1700000000, 1700000000))
    os.rename(os.path.join(r, "notiz.txt"), os.path.join(r, "zettel.txt"))
    write(os.path.join(r, "gone.txt"), "g")
    expect(0, "2: day 3", *bk)
    d3 = tick()
    # Day 4: seen.txt goes back, but its second contents are copied to another drive first.
    d = os.path.join(b, "Two")
    os.makedirs(d)
    disk(d, "t2Two")
    expect(0, "2: second drive", "drive", db, d, "Two")
    expect(0, "2: back up to it", "backup", db, "Two")
    d4 = tick()
    write(os.path.join(r, "seen.txt"), "one")
    write(os.path.join(r, "plain.txt"), "three three")
    expect(0, "2: day 5", *bk)
    d5 = tick()
    text = names["zettel.txt"]
    day = {
        "d1": dict(names),
        "d2": {"back.txt": "two two", "dated.txt": "two two", "plain.txt": "two two", "seen.txt": "two two", "notiz.txt": text, "again.txt": "a1"},
        "d3": {"back.txt": "one", "dated.txt": "one", "plain.txt": "two two", "seen.txt": "two two", "zettel.txt": text, "gone.txt": "g", "again.txt": "a1"},
        "d5": {"back.txt": "one", "dated.txt": "one", "plain.txt": "three three", "seen.txt": "one", "zettel.txt": text, "gone.txt": "g", "again.txt": "a1"},
    }
    # Day 1: only the name is not known (it was moved away and back since).
    before("d1", db, b, d1, day["d1"], ["R/zettel.txt"])
    # Day 2: back.txt had its second contents, or was already back to the first.
    before("d2", db, b, d2, day["d2"], ["R/back.txt", "R/dated.txt"])
    # Day 3: both had gone back; only the modified time of back.txt speaks for it. The copy written to
    # Two afterwards shows that they had by then, and that seen.txt had not.
    before("d3", db, b, d3, dict(day["d3"], **{"dated.txt": "two two"}), ["R/back.txt", "R/dated.txt"])
    before("d4", db, b, d4, day["d3"], ["R/seen.txt"])
    before("d5", db, b, d5, day["d5"], [])
    # Edits after it went back leave their own dates known.
    write(os.path.join(r, "back.txt"), "four 4444")
    expect(0, "2: day 6", *bk)
    d6 = tick()
    write(os.path.join(r, "back.txt"), "five 55555")
    expect(0, "2: day 7", *bk)
    before("d6", db, b, d6, dict(day["d5"], **{"back.txt": "four 4444"}), ["R/seen.txt"])
    before("d1b", db, b, d1, day["d1"], ["R/zettel.txt"])
    # What it says to run gives the other version.
    o, e = run("restore", db, os.path.join(b, "out-hint"), "--before", d2)[1:]
    line = [l for l in o.splitlines() if "restore-version" in l][0].replace("<version>", "1").replace("<folder>", "hint2")
    words = shlex.split(line.split(" restores one")[0])
    expect(0, "2: the restore-version it names", *words[1:])
    if open(os.path.join(WORK, "hint2", "back.txt")).read() != "one":
        bad("2: the hint's restore-version gave another version")


# ---- 10: files a skip rule leaves out are not part of a large change --------------------
if want("10"):
    b, r, db, ds = setup("s10", ("Usb",), n=96)
    for i in range(34):
        write(os.path.join(r, "photo%02d.cr2" % i), "raw %d" % i)
    expect(0, "10: back up", "backup", db, "Usb", "--scan")
    expect(0, "10: leave them out", "skip", db, "--root", "R", "--add", "*.cr2")
    write(os.path.join(r, "new.txt"), "new")
    expect(0, "10: scan", "scan", db, no_any=["WARNING", "ransomware"])
    expect(0, "10: changed lists none", "changed", db, no_any=".cr2")
    expect(0, "10: changed of the drive lists none", "changed", db, "Usb", no_any=".cr2")
    expect(0, "10: the backup goes ahead", "backup", db, "Usb")
    lists = [p for p in tree_of(ds["Usb"]) if "newest-copies" in p]
    last = tree_of(ds["Usb"])[sorted(lists)[-1]].decode("utf-8-sig")
    if "Left out by a skip rule" not in last or "\nDeleted from the PC" in last:
        bad("10: the list on the drive calls left-out files deleted\n" + last)
    # Really deleted besides: those count, the left-out ones do not.
    for i in range(20):
        os.unlink(os.path.join(r, "f%03d.txt" % i))
    expect(0, "10: 20 of 97 deleted", "scan", db, no_any="WARNING")
    for i in range(20, 25):
        os.unlink(os.path.join(r, "f%03d.txt" % i))
    expect(0, "10: 25 of 97 deleted", "scan", db, out="WARNING: 25 of the 97 files")


# ---- 11: ordinary deletions do not add up; an attack over several scans does ------------
if want("11"):
    b, r, db, ds = setup("s11", ("Blue", "Red"), n=200)
    expect(0, "11: back up", "backup", db, "Blue", "Red", "--scan")
    for week in range(12):
        for i in range(7):
            os.unlink(os.path.join(r, "f%03d.txt" % (week * 7 + i)))
        write(os.path.join(r, "week%d.txt" % week), "new %d" % week)
        expect(0, "11: week %d" % week, "backup", db, "Blue", "--scan", no_any=["ransomware", "WARNING"])
    # Red was away: over what it holds, it has not seen them go, and says since when.
    o, e = expect(5, "11: Red, away for 12 weeks", "backup", db, "Red")
    if "at once" in o + e or "since their last backup" not in o + e:
        bad("11: the words for Red\n" + o + e)
    expect(0, "11: accepted", "backup", db, "Red", "--accept-changes")
    os.unlink(os.path.join(r, "f150.txt"))
    expect(0, "11: the week after", "backup", db, "Red", "--scan", no_any=["ransomware", "WARNING"])
    expect(0, "11: and Blue", "backup", db, "Blue", no_any=["ransomware", "WARNING"])
    if (json_of(run("scan", db, "--json")[1]) or {}).get("mass_change"):
        bad("11: the scan still says a large change")

    # Encrypt and delete, over several scans, each backup between refused once it is large.
    left = sorted(f for f in os.listdir(r) if f.startswith("f"))
    n = len(os.listdir(r))
    gone = 0
    refused = 0
    for step in range(4):
        for f in left[step * 12:step * 12 + 12]:
            os.rename(os.path.join(r, f), os.path.join(r, f + ".tmp"))
            write(os.path.join(r, f + ".locked"), "x" + f[::-1] * 3)
            os.unlink(os.path.join(r, f + ".tmp"))
        expect(0, "11: scan %d of the attack" % step, "scan", db)
        if step == 0:
            continue  # 12 of %d: too few to tell
        rc = run("backup", db, "Blue")[0] if (step + 1) * 12 * 4 >= n else None
        if rc is not None:
            refused += rc == 5
            if rc != 5:
                bad("11: attack step %d: the backup went ahead (exit %d)" % (step, rc))
    if not refused:
        bad("11: the attack never tripped the guard (%d files)" % n)
    j = json_of(run("changed", db, "--json")[1])
    # The files the attack took come back, and f150 deleted before it, but
    # nothing of the weeks before, which the user accepted.
    out = os.path.join(b, "undo")
    expect(0, "11: undo", "restore", db, out, "--changed")
    if sorted(os.listdir(out)) != sorted(left[:48] + ["f150.txt"]):
        bad("11: restore --changed gave %r" % sorted(os.listdir(out))[:60])
    # A fast one in one scan, on a drive that is not refused, does not hide it.
    d = os.path.join(b, "New")
    os.makedirs(d)
    disk(d, "s11New")
    expect(0, "11: a new drive", "drive", db, d, "New")
    expect(5, "11: refused there too", "backup", db, "New")
    expect(5, "11: and on Blue", "backup", db, "Blue")


# ---- 12: the undo line brings everything back, however many scans saw the change --------
if want("12"):
    for case in ("edits last", "deletions", "locked"):
        tag = "u12" + case[:2]
        b, r, db, ds = setup(tag, ("Usb",), n=80)
        expect(0, "12 %s: back up" % case, "backup", db, "Usb", "--scan")
        was = tree_of(r)
        time.sleep(1.1)
        names = sorted(was)
        if case == "edits last":
            for f in names[:25]:
                os.unlink(os.path.join(r, f))
            run("scan", db)
            time.sleep(1.1)
            for f in names[30:33]:
                write(os.path.join(r, f), "edited, longer " + f)
        elif case == "deletions":
            for k in range(3):
                for f in names[k * 10:k * 10 + 10]:
                    os.unlink(os.path.join(r, f))
                run("scan", db)
                time.sleep(1.1)
        else:
            for k in range(2):
                for f in names[k * 20:k * 20 + 20]:
                    os.unlink(os.path.join(r, f))
                    write(os.path.join(r, f + ".locked"), "enc " + f[::-1])
                run("scan", db)
                time.sleep(1.1)
        run("scan", db)
        o, e = expect(0, "12 %s: accept" % case, "backup", db, "Usb", "--accept-changes")
        out = os.path.join(b, "back")
        words = hint_after((o + e).replace("<folder to restore to>", out), "brodalf-cli restore ") or [""]
        expect(0, "12 %s: the printed line" % case, *words[1:])
        if tree_of(out) != was:
            got = tree_of(out)
            bad("12 %s: %d of 80 back, %d more" % (case, sum(got.get(k) == v for k, v in was.items()), len(set(got) - set(was))))


# ---- 14: silent damage on the PC is called that, not a file in use ----------------------
if want("14") and FIXTURE:
    b, r, db, ds = setup("d14", ("One", "Two"), n=5, size=4000)
    expect(0, "14: back up", "backup", db, "One", "--scan")

    def rot(name):
        """The contents change, the size and dates (as the last scan has them) do not."""
        p = os.path.join(r, name)
        st = os.stat(p)
        with open(p, "r+b") as f:
            f.seek(100)
            f.write(b"rot")
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
        q = subprocess.run([FIXTURE, "sql", db, "UPDATE file_change_times SET ctime_ns=%d WHERE node_id=(SELECT id FROM nodes"
                            " WHERE rel_path='%s')" % (os.stat(p).st_ctime_ns, name)], env=ENV, capture_output=True, text=True)
        if q.returncode:
            bad("14: fixture: " + q.stdout + q.stderr)

    rot("f001.txt")
    for turn in (1, 2):
        o, e = expect(2, "14: back up to the second drive, %d" % turn, "backup", db, "Two",
                      no_any=["another program", "changed while"], any_=["probably damaged on this PC", "--path f001.txt"])
    j = json_of(run("backup", db, "Two", "--json")[1]) or {}
    if j.get("files_damaged_on_pc") != 1:
        bad("14: --json: %r" % j)
    # Its copy on One damaged too: "repaired" is not said before a good copy is there.
    c = [os.path.join(d, f) for d, _, fs in os.walk(ds["One"]) for f in fs if f == "f001.txt"][0]
    with open(c, "r+b") as f:
        f.write(b"ZZZ")
    expect(2, "14: check", "check", db, "One")
    o, e = expect(2, "14: back up to One", "backup", db, "One", no_any=["repaired:", "goes back to its place", "copies repaired"])
    # A real edit that keeps its size and date is still an edit.
    p = os.path.join(r, "f002.txt")
    st = os.stat(p)
    with open(p, "r+b") as f:
        f.write(b"EDIT")
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
    expect(None, "14: an edit", "backup", db, "Two", "--scan")
    if "f002" in run("backup", db, "Two")[1]:
        bad("14: an edit is called damage")


# ---- 18: contents that are on a drive under another name are not "never backed up" ------
if want("18"):
    b, r, db, ds = setup("c18", ("One", "Two"), n=1)
    write(os.path.join(r, "report.txt"), "a draft")
    write(os.path.join(r, "film.mp4"), "a film")
    expect(0, "18: back up to both", "backup", db, "One", "Two", "--scan")
    write(os.path.join(r, "final.txt"), "the final text")
    expect(0, "18: back up to Two", "backup", db, "Two", "--scan")
    write(os.path.join(r, "report.txt"), "the final text")
    write(os.path.join(r, "new.txt"), "the final text")
    expect(0, "18: scan", "scan", db)
    want_tree = tree_of(r)
    expect(0, "18: plan", "restore-plan", db, no_any="older version", out="0 with no copy anywhere")
    out = os.path.join(b, "o1")
    expect(0, "18: restore", "restore", db, out, no_any="never backed up to")
    if tree_of(out) != want_tree:
        bad("18: restored %r" % tree_of(out))
    expect(0, "18: search", "search", db, "report", out=["R/final.txt, on Two"], no_out="no copies")
    expect(0, "18: tree", "tree", db, out="the same contents are on Two, as R/final.txt")
    expect(0, "18: versions", "versions", db, "R", "new.txt", out="are on Two, as R/final.txt")
    j = json_of(run("search", db, "new", "--json")[1]) or []
    if not j or j[0].get("same_contents_as") != "R/final.txt" or j[0].get("same_contents_on") != "Two":
        bad("18: search --json: %r" % j)
    unplug(ds["Two"])
    o, e = expect(2, "18: restore without Two", "restore", db, os.path.join(b, "o2"),
                  out="3 on drives that are not connected, 0 never backed up")
    o, e = run("restore-plan", db)[1:]
    if "Two: 3 files" not in o:
        bad("18: the plan does not count them on Two\n" + o)
    rc, o, e = run("restore-version", db, "R", "report.txt", "2", os.path.join(b, "o3"))
    if "\"Two\"" not in o + e:
        bad("18: restore-version does not name Two\n" + o + e)
    plug(ds["Two"])


# ---- 32: a sparse file comes back with its holes, and one too big does not stop the rest -
if want("32"):
    b, r, db, ds = setup("p32", ("Usb",), n=3)
    disk_file = os.path.join(r, "a disk.vhd")
    with open(disk_file, "wb") as f:
        f.write(b"start of the disk")
        f.truncate(300 << 20)
        f.seek(200 << 20)
        f.write(b"data in the middle" * 1000)
    expect(0, "32: back up", "backup", db, "Usb", "--scan")
    if os.stat(disk_file).st_blocks * 512 < 20 << 20:  # the file system here keeps holes
        out = os.path.join(b, "out")
        SPACE[out] = 40 << 20
        os.makedirs(out)
        expect(0, "32: restore", "restore", db, out, no_any="only 4")
        SPACE.clear()
        got = os.path.join(out, "a disk.vhd")
        if os.stat(got).st_blocks * 512 > 20 << 20:
            bad("32: the restored file takes %d bytes on the disk" % (os.stat(got).st_blocks * 512))
        if subprocess.run(["cmp", got, disk_file]).returncode:
            bad("32: the restored file differs")
        j = json_of(run("restore-plan", db, "--dest", os.path.join(b, "elsewhere"), "--json")[1]) or {}
        if not 0 < j.get("bytes_needed", 0) < 20 << 20:
            bad("32: restore-plan needs %r bytes" % j.get("bytes_needed"))
        os.makedirs(os.path.join(b, "one"))
        expect(0, "32: one version", "restore-version", db, "R", "a disk.vhd", "1", os.path.join(b, "one"))
        if os.stat(os.path.join(b, "one", "a disk.vhd")).st_blocks * 512 > 20 << 20:
            bad("32: restore-version fills the holes")
    if FAIL:
        b, r, db, ds = setup("p33", ("Usb",), n=0)
        write(os.path.join(r, "00 big.bin"), "x" * 900000)
        for i in range(4):
            write(os.path.join(r, "small%d.txt" % i), "small %d" % i)
        write(os.path.join(r, "zz big.bin"), "y" * 900000)
        expect(0, "32: back up", "backup", db, "Usb", "--scan")
        out = os.path.join(b, "full")
        o, e = expect(1, "32: a disk with no room for the big ones", "restore", db, out,
                      env={"LD_PRELOAD": FAIL, "FULL_DIR": out, "FULL_BYTES": "100000"},
                      any_="has no room for 2 of the files. The others were restored")
        if sorted(tree_of(out)) != ["small%d.txt" % i for i in range(4)]:
            bad("32: what did fit: %r" % sorted(tree_of(out)))


# ---- 33: a read-back with nothing due is no check, and known damage still counts --------
if want("33"):
    b, r, db, ds = setup("v33", ("Usb",), n=4)
    expect(0, "33: back up", "backup", db, "Usb", "--scan")
    expect(0, "33: check", "check", db, "Usb")
    c = [os.path.join(d, f) for d, _, fs in os.walk(ds["Usb"]) for f in fs if f == "f001.txt"][0]
    with open(c, "r+b") as f:
        f.write(b"ZZZ")
    expect(2, "33: check finds it", "check", db, "Usb")
    before_ = [l for l in run("status", db)[1].splitlines() if "last check" in l]
    o, e = expect(2, "33: verify", "verify", db, "Usb", out=["nothing was read", "1 copy found damaged or missing before"])
    if [l for l in run("status", db)[1].splitlines() if "last check" in l] != before_:
        bad("33: status shows the read-back that read nothing as a check")
    j = json_of(run("verify", db, "Usb", "--json")[1]) or {}
    if j.get("damaged_or_missing_before") != 1:
        bad("33: --json %r" % j)
    expect(0, "33: written again", "backup", db, "Usb")
    expect(0, "33: read back", "verify", db, "Usb", "--unread")
    expect(0, "33: nothing due, nothing damaged", "verify", db, "Usb")


# ---- 58: a deleted file whose name a folder has now, in tree --------
if want("58"):
    b, r, db, ds = setup("t58", ("Usb",), n=0)
    write(os.path.join(r, "projekt"), "was a file")
    write(os.path.join(r, "keep.txt"), "k")
    expect(0, "58: back up", "backup", db, "Usb", "--scan")
    os.remove(os.path.join(r, "projekt"))
    write(os.path.join(r, "projekt", "sub", "new.txt"), "in the folder")
    expect(0, "58: back up again", "backup", db, "Usb", "--scan")
    o, e = expect(0, "58: tree", "tree", db, out=["projekt/", "new.txt"])
    j = expect(0, "58: tree --json", "tree", db, "--json")[0]
    if "new.txt" not in j:
        bad("58: tree --json leaves the folder out:\n%s" % j)


# ---- 64: a restore's folder that cannot be one is refused --------
if want("64"):
    b, r, db, ds = setup("e64", ("Usb",), n=2)
    expect(0, "64: back up", "backup", db, "Usb", "--scan")
    here = os.path.join(b, "file")
    write(here, "a file")
    for dest, why in (("", "is empty"), (here, "is a file"), (os.path.join(here, "sub"), "cannot be a folder")):
        before_ = sorted(tree_of(WORK))
        expect(1, "64: restore to %r" % dest, "restore", db, dest, any_=why)
        expect(1, "64: restore-plan --dest %r" % dest, "restore-plan", db, "--dest", dest, any_=why)
        if sorted(tree_of(WORK)) != before_:
            bad("64: restore to %r wrote something" % dest)
    if open(here).read() != "a file":
        bad("64: the file in the way was changed")


# ---- 65: a full disk under the database does not stop a restore --------
if want("65"):
    b, r, db, ds = setup("f65", ("Usb",), n=3)
    expect(0, "65: back up", "backup", db, "Usb", "--scan")
    out = os.path.join(WORK, "out65")
    SPACE[b] = 1000
    held = open(db, "rb").read()
    o, e = expect(0, "65: restore", "restore", db, out, any_=["3 restored"])
    if sorted(tree_of(out)) != sorted(tree_of(r)):
        bad("65: restored %r" % sorted(tree_of(out)))
    for f in sorted(tree_of(out))[:1]:
        os.remove(os.path.join(out, f))
    expect(0, "65: restore --json", "restore", db, out, "--json")
    # What changes the database is refused still.
    expect(1, "65: backup", "backup", db, "Usb", "--scan", any_="full")
    if open(db, "rb").read() != held:
        bad("65: the database was written")
    # A damaged copy found on the way cannot be noted, and that is said.
    c = [os.path.join(d, f) for d, _, fs in os.walk(ds["Usb"]) for f in fs if f == "f001.txt"][0]
    with open(c, "r+b") as f:
        f.write(b"ZZZ")
    expect(2, "65: a damaged copy", "restore", db, out + "b", any_=["2 restored", "was not saved in the database"])
    SPACE.pop(b)


# ---- 66: a day that does not exist is not a time --------
if want("66"):
    b, r, db, ds = setup("w66", ("Usb",), n=2)
    expect(0, "66: back up", "backup", db, "Usb", "--scan")
    for t in ("2027-02-31", "2027-02-29", "2027-04-31", "2100-02-29", "2027-06-01 -5:30", "2027-06-01 05:-3", "2027-+6-01"):
        expect(1, "66: %s" % t, "restore-plan", db, "--before", t, any_="is not a time")
        expect(1, "66: %s" % t, "restore", db, os.path.join(WORK, "out66"), "--before", t, any_="is not a time")
    for t in ("2028-02-29", "2027-12-31", "2027-06-01T05:30", "2027-06-01 5:03:59"):
        expect((0, 2), "66: %s" % t, "restore-plan", db, "--before", t, no_any="is not a time")


# ---- 69: four wordings --------
if want("69"):
    b, r, db, ds = setup("x69", ("Usb", "Two"), n=3)
    expect(0, "69: back up", "backup", db, "Usb", "--scan")
    write(os.path.join(r, "f001.txt"), "changed and longer")
    expect((0, 2), "69: back up again", "backup", db, "Usb", "Two", "--scan")
    expect(0, "69: target", "target", db, "3")
    expect(2, "69: at-risk", "at-risk", db, any_="1 older version is kept on drives, with fewer than", no_any="1 of it")
    # A drive whose ID file is damaged, in a restore.
    idf = [os.path.join(d, f) for d, _, fs in os.walk(ds["Two"]) for f in fs if f.endswith("BRODALF.media")]
    if not idf:
        bad("69: no ID file")
    with open(idf[0], "w") as f:
        f.write("garbage")
    expect(0, "69: restore", "restore", db, os.path.join(WORK, "out69"), any_="left out:",
           no_any=["not backed up", "nothing was done"])
    expect(None, "69: backup", "backup", db, "--plugged", any_="not backed up:")
    if FAIL:
        out = os.path.join(WORK, "out69b")
        expect(3, "69: stopped", "restore", db, out, env={"LD_PRELOAD": FAIL, "INT_AT_OPEN": "out69b&f002.txt"},
               any_="restore stopped; what it finished is kept: run the same restore again to carry on")
    # recover from two drives: the unlock is said once.
    b, r, db, ds = setup("r69", n=2)
    o, e = expect(0, "69: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": "abc def ghi"})
    o, e = expect(0, "69: recovery-key", "recovery-key", db, env={"BRODALF_PASSPHRASE": "abc def ghi"})
    key = re.search(r"\b[A-Z0-9]{4,}(?:-[A-Z0-9]{4,}){3,}\b", o + e)
    if not key:
        bad("69: no recovery key in\n" + o + e)
    else:
        pw = {"BRODALF_PASSPHRASE": "abc def ghi"}
        for n in ("A", "B"):
            ds[n] = os.path.join(b, n)
            os.makedirs(ds[n])
            disk(ds[n], "r69" + n)
            expect(0, "69: drive " + n, "drive", db, ds[n], n, *(["--encrypt"] if n == "A" else []), env=pw)
            expect(0, "69: back up", "backup", db, n, "--scan", env=pw)
        o, e = expect(0, "69: recover", "recover", ds["A"], ds["B"], os.path.join(WORK, "rec69.brodalf"), "--recovery-key",
                      env={"BRODALF_RECOVERY_KEY": key.group(0)})
        if (o + e).count("unlocked with the recovery key") != 1:
            bad("69: recover says the unlock %d times:\n%s%s" % ((o + e).count("unlocked with the recovery key"), o, e))


# ---- 6: older versions because the newest is on a drive marked lost: not "damaged" --------
if want("6"):
    b, r, db, ds = setup("l6", ("Red", "Blue"), n=3)
    expect(0, "6: back up both", "backup", db, "Red", "Blue", "--scan")
    write(os.path.join(r, "f001.txt"), "newest, only on Red")
    write(os.path.join(r, "only.txt"), "only on Red")
    expect((0, 2), "6: back up to Red", "backup", db, "Red", "--scan")
    unplug(ds["Red"])
    expect(None, "6: Red is lost", "drive-lost", db, "Red", "lost", "--yes")
    expect(2, "6: restore", "restore", db, os.path.join(b, "out"),
           out=["1 only on drives marked lost or broken", "newest contents are only on drives marked lost or broken"],
           no_any="damaged or missing")
    j = json_of(run("restore", db, os.path.join(b, "out2"), "--json")[1]) or {}
    if (j.get("files_older_version"), j.get("files_older_retired"), j.get("files_older_damaged")) != (1, 1, 0):
        bad("6: --json %r" % j)
    expect(None, "6: restore-plan", "restore-plan", db, out="or are only on drives marked lost or broken")


# ---- 0.25.0 #27: no advice to leave out a file whose older versions take next to nothing --------
if want("27"):
    b, r, db, ds = setup("s27", ("Usb",), n=2)
    expect(0, "27: back up", "backup", db, "Usb", "--scan")
    write(os.path.join(r, "f001.txt"), "ab")
    expect(0, "27: back up the change", "backup", db, "Usb", "--scan")
    expect(0, "27: small", "old-versions", db, out=["f001.txt", "nothing to gain"], no_any="To stop backing one up")
    write(os.path.join(r, "big.bin"), "x" * 2000000)
    expect(0, "27: back up a big one", "backup", db, "Usb", "--scan")
    write(os.path.join(r, "big.bin"), "y")
    expect(0, "27: back up its change", "backup", db, "Usb", "--scan")
    expect(0, "27: big", "old-versions", db, out="--add /big.bin", no_any="nothing to gain")


# ---- 0.25.0 #43: why a restore has nothing to do, everywhere --------
if want("43"):
    b, r, db, ds = setup("n43", ("Usb",), n=3)
    write(os.path.join(r, "gone.txt"), "gone")
    expect(0, "43: back up", "backup", db, "Usb", "--scan")
    empty = os.path.join(b, "Empty")
    os.makedirs(empty)
    expect(None, "43: an empty root", "add", db, empty)
    expect(None, "43: scan", "scan", db)
    out = os.path.join(b, "out")
    for cmd in (["restore", db, out], ["restore-plan", db]):
        expect(None, "43: %s: empty root" % cmd[0], *cmd, "--root", "Empty", out="nothing to restore: the scans found no file to restore",
               no_any="backed up yet")
        expect(None, "43: %s: --before" % cmd[0], *cmd, "--before", "2020-01-01",
               out="nothing to restore: no file was in the database yet before 2020-01-01: the first was found on")
        expect(1, "43: %s: --before with --path" % cmd[0], *cmd, "--before", "2020-01-01", "--path", "f001.txt",
               err="no file there was in the database yet before 2020-01-01", no_any="at that --path")
        expect(1, "43: %s: a path nowhere" % cmd[0], *cmd, "--before", "2020-01-01", "--path", "nope.txt", err="at that --path")
        j = json_of(run(*cmd, "--root", "Empty", "--json")[1]) or {}
        if "the scans found no file" not in (j.get("nothing_to_restore") or ""):
            bad("43: %s --json has no reason: %r" % (cmd[0], j))
        j = json_of(run(*cmd, "--json")[1]) or {}
        if "nothing_to_restore" in j:
            bad("43: %s --json gives a reason though files matched: %r" % (cmd[0], j))
    write(os.path.join(r, "keep", "x"), "x")
    expect(0, "43: back up a folder", "backup", db, "Usb", "--scan")
    os.remove(os.path.join(r, "keep", "x"))
    expect(None, "43: scan the deletion", "scan", db)
    expect(None, "43: all deleted there", "restore-plan", db, "--root", "Empty", no_out="was deleted")
    expect(1, "43: a deleted file", "restore-plan", db, "--path", "keep/x", err="--deleted")


# ---- 0.25.0 #48: deleted-forget promises no copy that is not there --------
if want("48"):
    b, r, db, ds = setup("f48", ("Usb",), n=20)
    expect(0, "48: back up", "backup", db, "Usb", "--scan")
    write(os.path.join(r, "never.txt"), "never backed up")
    expect(None, "48: scan", "scan", db)
    os.remove(os.path.join(r, "never.txt"))
    os.remove(os.path.join(r, "f001.txt"))
    expect(None, "48: scan the deletions", "scan", db)
    expect(1, "48: never backed up", "deleted-forget", db, "R", "never.txt", any_="No drive holds a good copy of it", no_any=["by hand", "copies stay"])
    expect(1, "48: backed up", "deleted-forget", db, "R", "f001.txt", any_="copy it back by hand")
    expect(1, "48: both", "deleted-forget", db, "--all", any_=["Of 1 no drive holds a good copy", "The copies of the others stay"])
    unplug(ds["Usb"])
    expect(None, "48: lost", "drive-lost", db, "Usb", "lost", "--yes")
    expect(1, "48: only on a lost drive", "deleted-forget", db, "R", "f001.txt", any_="only on drives marked lost or broken", no_any="copies stay")
    expect(0, "48: forget it", "deleted-forget", db, "R", "f001.txt", "--yes", out="the only copies are on drives marked lost or broken")
    expect(0, "48: forget the rest", "deleted-forget", db, "--all", "--yes", out="never backed up", no_out="stay on the drives")


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
