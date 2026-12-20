#!/usr/bin/env python3
"""Group c of the fixes to the 0.25.0 critique (the mass-change guard and
restoring), the command line's side: each block is named by the critique's
finding number it checks (6, 7, 12 to 17).

Run as  cli_fixes_025c.py <brodalf-cli> <empty work folder> [N ...]
(POSIX only). With numbers, only those blocks run.
"""
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FIXTURE = os.path.abspath(OPTS["fixture"]) if "fixture" in OPTS else None
HW = os.path.abspath(OPTS["hw"]) if "hw" in OPTS else None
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])


def run(*args, env=None, cli=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([cli or CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, cli=None, out=None, err=None, no_out=None, no_err=None, any_=None,
           no_any=None):
    rc, o, e = run(*args, env=env, cli=cli)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def read(path):
    with open(path) as f:
        return f.read()


def fill(folder, n, prefix="f", text="contents of %s"):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), text % name)


def change(folder, names_, text="ENCRYPTED %s"):
    for name in names_:
        write(os.path.join(folder, name), text % name)


def names(n, prefix="f"):
    return ["%s%03d.txt" % (prefix, i) for i in range(n)]


def base_of(name):
    b = os.path.join(WORK, name)
    os.makedirs(b)
    return b


def drive(base, db, name, cli=None):
    d = os.path.join(base, name)
    os.makedirs(d)
    expect(0, "%s: drive %s" % (base, name), "drive", db, d, name, cli=cli)
    return d


def files_in(folder):
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            out[os.path.relpath(os.path.join(d, f), folder)] = read(os.path.join(d, f))
    return out


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def when_now():
    """A time just after now, as --before takes it."""
    time.sleep(1.2)
    t = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time()))
    time.sleep(1.2)
    return t


def json_of(o):
    for l in o.splitlines():
        if l.startswith("{"):
            return json.loads(l)
    return {}


# ---- 6: restore --changed leaves out the files of an earlier, smaller burst
if want("6"):
    b = base_of("c6")
    r = os.path.join(b, "R")
    fill(r, 80)
    db = os.path.join(b, "c.brodalf")
    expect(0, "6: new", "new", db, r)
    drive(b, db, "Echo")
    expect(0, "6: back up", "backup", db, "Echo", "--scan")
    # An ordinary edit of one file, backed up: the way back keeps it.
    change(r, ["f070.txt"], "MY EDIT %s")
    expect(0, "6: back up an edit", "backup", db, "Echo", "--scan")
    # Burst 1: 18 of 80 (22.5%), under the warning, backed up without a word.
    change(r, names(18), "LOCKED %s")
    expect(0, "6: burst 1 is backed up", "backup", db, "Echo", "--scan", no_any="WARNING")
    # Burst 2: 22 others (27.5%): the warning.
    change(r, names(40)[18:], "LOCKED %s")
    o, _ = expect(0, "6: scan warns", "scan", db, out=["WARNING", "--changed"])
    if "18" not in o or "earlier" not in o:
        bad("6: the warning does not name the 18 files of the earlier burst\n" + o)
    o, _ = expect(0, "6: changed names the earlier burst's files too", "changed", db, out=["f000.txt", "f039.txt"])
    if "f070.txt" in o:
        bad("6: changed names the ordinary edit\n" + o)
    out = os.path.join(b, "out")
    o, e = expect(None, "6: restore --changed", "restore", db, out, "--changed", any_="40 restored")
    got = files_in(out)
    want_ = {nm: "contents of %s" % nm for nm in names(40)}
    for k, v in sorted(want_.items()):
        if got.get(k) != v:
            bad("6: restore --changed gave %s as %r, not %r\n%s%s" % (k, got.get(k), v, o, e))
    if "f070.txt" in got:
        bad("6: restore --changed brought back the ordinary edit\n" + o + e)
    if any("LOCKED" in t for t in got.values()):
        bad("6: some LOCKED contents came back: %r" % sorted(k for k, t in got.items() if "LOCKED" in t))
    o, _ = expect(0, "6: restore-plan --changed counts them", "restore-plan", db, "--changed", out="40 files")

# ---- 7: a mass change refused for one drive is held -------------------------
if want("7"):
    b = base_of("c7")
    r = os.path.join(b, "R")
    fill(r, 57)
    db = os.path.join(b, "c.brodalf")
    expect(0, "7: new", "new", db, r)
    part = drive(b, db, "PART")
    drive(b, db, "D1")
    drive(b, db, "D2")
    expect(0, "7: back up", "backup", db, "--plugged", "--scan")
    unplug(part)
    fill(r, 8, prefix="n")
    expect(0, "7: back up the new files to D1 and D2", "backup", db, "--plugged", "--scan")
    plug(part)
    change(r, names(16), "LOCKED %s")
    expect(0, "7: scan (24.6% over all, no warning)", "scan", db, no_out="WARNING")
    expect(2, "7: PART refuses, D1 and D2 take it", "backup", db, "--plugged", err='"PART" was not backed up')
    o, _ = expect(0, "7: the scan still warns", "scan", db, out="WARNING")
    o, _ = expect(0, "7: changed lists the 16", "changed", db, out=["f000.txt", "f015.txt"])
    out = os.path.join(b, "out")
    o, e = expect(None, "7: restore --changed", "restore", db, out, "--changed", any_="16 restored")
    got = files_in(out)
    for nm in names(16):
        if got.get(nm) != "contents of %s" % nm:
            bad("7: restore --changed gave %s as %r\n%s%s" % (nm, got.get(nm), o, e))
    expect(5, "7: backup PART still stops", "backup", db, "PART", err="--accept-changes")
    expect(0, "7: D1 alone goes ahead", "backup", db, "D1")
    expect(0, "7: PART takes it once accepted", "backup", db, "PART", "--accept-changes")
    expect(0, "7: no warning after", "scan", db, no_out="WARNING")

# ---- 12: restore --before gives an older version than the one current then -
if want("12"):
    b = base_of("c12")
    r = os.path.join(b, "R")
    write(os.path.join(r, "f1.txt"), "A")
    write(os.path.join(r, "f2.txt"), "keep")
    db = os.path.join(b, "c.brodalf")
    expect(0, "12: new", "new", db, r)
    drive(b, db, "E1")
    expect(0, "12: back up", "backup", db, "E1", "--scan")
    when1 = when_now()
    write(os.path.join(r, "f1.txt"), "BBBBBB")
    expect(0, "12: scan v2", "scan", db)
    when = when_now()
    out = os.path.join(b, "out")
    expect(2, "12: restore --before says it is an older version", "restore", db, out, "--before", when,
           out=["f1.txt: restored the version from", "never backed up", "came back as an older version"])
    o, _ = expect(2, "12: --json counts it", "restore", db, os.path.join(b, "out2"), "--before", when, "--json")
    if json_of(o).get("files_older_version") != 1:
        bad("12: files_older_version is not 1\n" + o)
    # The version current then is restored: no older-version line.
    expect(0, "12: --before v1 was current: as it was", "restore", db, os.path.join(b, "out3"), "--before", when1,
           any_="2 restored", no_any="older version")
    if read(os.path.join(b, "out3", "f1.txt")) != "A":
        bad("12: --before when v1 was current did not give v1")

# ---- 13: restore-version of a version on an unplugged drive -------------------
if want("13"):
    b = base_of("c13")
    r = os.path.join(b, "R")
    write(os.path.join(r, "keep.txt"), "one")
    db = os.path.join(b, "c.brodalf")
    expect(0, "13: new", "new", db, r)
    e1 = drive(b, db, "E1")
    expect(0, "13: back up", "backup", db, "E1", "--scan")
    unplug(e1)
    o, e = expect(None, "13: restore-version with E1 unplugged", "restore-version", db, "R", "keep.txt", "v1",
                  os.path.join(b, "out"), no_any="lost or broken", any_=['"E1"', "1 on drives that are not connected"])

# ---- 14: deleted-ack takes deleted files out of restore --changed and changed
if want("14"):
    b = base_of("c14")
    r = os.path.join(b, "R")
    fill(r, 80)
    db = os.path.join(b, "c.brodalf")
    expect(0, "14: new", "new", db, r)
    drive(b, db, "Echo")
    expect(0, "14: back up", "backup", db, "Echo", "--scan")
    time.sleep(1.2)
    change(r, names(12), "LOCKED %s")
    for nm in names(80)[70:]:
        os.remove(os.path.join(r, nm))
    o, _ = expect(0, "14: scan warns", "scan", db, out="WARNING")
    if "deleted-ack" in o.split("WARNING")[0]:
        bad("14: the scan suggests deleted-ack above the ransomware warning\n" + o)
    expect(0, "14: deleted-ack --all", "deleted-ack", db, "--all")
    expect(0, "14: changed still lists the deleted ones", "changed", db, out=["f000.txt", "f079.txt"])
    out = os.path.join(b, "out")
    o, e = expect(None, "14: restore --changed", "restore", db, out, "--changed", any_="22 restored")
    got = files_in(out)
    for nm in names(12) + names(80)[70:]:
        if got.get(nm) != "contents of %s" % nm:
            bad("14: restore --changed gave %s as %r\n%s%s" % (nm, got.get(nm), o, e))
    expect(5, "14: the backup still stops", "backup", db, "Echo")
    # Once accepted, the deletions they marked as seen are no longer part of a change.
    expect(0, "14: accepted", "backup", db, "Echo", "--accept-changes")
    expect(0, "14: changed after", "changed", db, no_out="f079.txt")

# ---- 15: restore --before puts a renamed file where it was then ---------------
if want("15"):
    b = base_of("c15")
    r = os.path.join(b, "R")
    write(os.path.join(r, "report.txt"), "report")
    write(os.path.join(r, "sub", "moved.txt"), "moved")
    write(os.path.join(r, "keep.txt"), "keep")
    db = os.path.join(b, "c.brodalf")
    expect(0, "15: new", "new", db, r)
    drive(b, db, "E1")
    expect(0, "15: back up", "backup", db, "E1", "--scan")
    when = when_now()
    os.rename(os.path.join(r, "report.txt"), os.path.join(r, "report-final.txt"))
    os.makedirs(os.path.join(r, "other"))
    os.rename(os.path.join(r, "sub", "moved.txt"), os.path.join(r, "other", "moved.txt"))
    expect(0, "15: back up the rename", "backup", db, "E1", "--scan")
    out = os.path.join(b, "out")
    o, e = expect(0, "15: restore --before", "restore", db, out, "--before", when)
    got = files_in(out)
    want_ = {"report.txt": "report", os.path.join("sub", "moved.txt"): "moved", "keep.txt": "keep"}
    if got != want_:
        bad("15: restore --before gave %r, not %r\n%s%s" % (got, want_, o, e))
    # Without --before, the names they have now.
    out = os.path.join(b, "out-now")
    expect(0, "15: restore", "restore", db, out)
    if sorted(files_in(out)) != sorted(["report-final.txt", os.path.join("other", "moved.txt"), "keep.txt"]):
        bad("15: plain restore gave %r" % sorted(files_in(out)))

# ---- 16: running a restore again keeps the older-version warning --------------
if want("16"):
    b = base_of("c16")
    r = os.path.join(b, "R")
    write(os.path.join(r, "keep.txt"), "one")
    write(os.path.join(r, "other.txt"), "other")
    db = os.path.join(b, "c.brodalf")
    expect(0, "16: new", "new", db, r)
    drive(b, db, "E1")
    expect(0, "16: back up", "backup", db, "E1", "--scan")
    time.sleep(1.2)
    write(os.path.join(r, "keep.txt"), "two, never backed up")
    expect(0, "16: scan v2", "scan", db)
    out = os.path.join(b, "out")
    for run_ in ("first", "second"):
        expect(2, "16: restore --path, %s run" % run_, "restore", db, out, "--path", "keep.txt",
               out=["keep.txt: restored the version from", "came back as an older version"])
    o, _ = expect(2, "16: third run --json", "restore", db, out, "--path", "keep.txt", "--json")
    if json_of(o).get("files_older_version") != 1:
        bad("16: files_older_version is not 1 on a run again\n" + o)
    # The whole restore again: the same.
    expect(2, "16: whole restore", "restore", db, os.path.join(b, "all"))
    expect(2, "16: whole restore again", "restore", db, os.path.join(b, "all"), out="came back as an older version")

# ---- 17: restore-version of a version no drive holds --------------------------
if want("17"):
    b = base_of("c17")
    r = os.path.join(b, "R")
    write(os.path.join(r, "keep.txt"), "one")
    db = os.path.join(b, "c.brodalf")
    expect(0, "17: new", "new", db, r)
    drive(b, db, "E1")
    expect(0, "17: back up", "backup", db, "E1", "--scan")
    time.sleep(1.2)
    write(os.path.join(r, "keep.txt"), "two, never backed up")
    expect(0, "17: scan v2", "scan", db)
    out = os.path.join(b, "out")
    expect(0, "17: v1 out", "restore-version", db, "R", "keep.txt", "v1", out)
    o, e = expect(None, "17: v2 into the folder that has v1", "restore-version", db, "R", "keep.txt", "v2", out,
                  any_=["v2 was never backed up", "1 never backed up"], no_any=["--keep-both", "left alone"])
    if read(os.path.join(out, "keep.txt")) != "one":
        bad("17: the file there was changed")


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
