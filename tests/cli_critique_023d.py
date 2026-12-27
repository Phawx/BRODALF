#!/usr/bin/env python3
"""The command line's side of family D of the 0.23.0 full pass: runs cut
short and writes that fail. Runs are killed at a rename by
tests/kill_at_rename.c, and writes are made to fail by tests/fail_io.c
(both LD_PRELOAD).

Run as  cli_critique_023d.py <brodalf-cli> <empty work folder> <kill_at_rename.so> <fail_io.so>
<brodalf-cli-hw> [Uxx ...]  (Linux only). brodalf-cli-hw (tests/hw_hook.c) runs the drive tests, with
BRODALF_TEST_FREE keeping their test data small. With U numbers, only those blocks run.
"""
import glob
import json
import os
import re
import shutil
import signal
import stat
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
KILL = os.path.abspath(sys.argv[3])
FAIL = os.path.abspath(sys.argv[4])
HWCLI = os.path.abspath(sys.argv[5])
ONLY = set(sys.argv[6:])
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}
REPORTS = os.path.join(STATE, "reports")


def run(*args, env=None, timeout=180):
    e = dict(ENV)
    if env:
        e.update(env)
    # Drive tests only with the hook that keeps their test data small: the
    # plain command line fills the disk it tests.
    cli = HWCLI if "BRODALF_TEST_FREE" in e else CLI
    if "drive-test" in args and cli != HWCLI:
        raise SystemExit("a drive test without BRODALF_TEST_FREE")
    p = subprocess.run([cli] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=timeout)
    return p.returncode, p.stdout, p.stderr


def check(what, rc, o, e, code=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for w_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([w_] if isinstance(w_, str) else (w_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))


def expect(code, what, *args, env=None, **kw):
    rc, o, e = run(*args, env=env)
    check(what, rc, o, e, code=code, **kw)
    return o, e


def failing(at, errno_="ENOSPC", skip=0):
    """Environment that makes a write open of a file whose name ends with at
    (or has it in it, with a leading '*') fail with errno_."""
    return {"LD_PRELOAD": FAIL, "FAIL_OPEN": at, "FAIL_ERRNO": errno_, "FAIL_OPEN_SKIP": str(skip)}


def killed(what, at, *args, env=None, when="before", skip=0):
    e = dict(env or {})
    e.update(LD_PRELOAD=KILL, KILL_AT_RENAME=at, KILL_AT_RENAME_WHEN=when, KILL_AT_RENAME_SKIP=str(skip))
    rc, o, er = run(*args, env=e)
    if rc != -9:
        bad("%s: not killed (exit %d)\n%s%s" % (what, rc, o, er))
    return o, er


def killed_at_flush(what, at, skip, *args, env=None):
    """Killed once the file whose name ends with at was flushed skip+1 times:
    what the database had then is what it has."""
    e = dict(env or {})
    e.update(LD_PRELOAD=KILL, KILL_AT_FLUSH=at, KILL_AT_FLUSH_SKIP=str(skip))
    rc, o, er = run(*args, env=e)
    if rc != -9:
        bad("%s: not killed (exit %d)\n%s%s" % (what, rc, o, er))


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def temps_in(d):
    return [os.path.join(r, f) for r, _, fs in os.walk(d) for f in fs if f.endswith(".brodalf-tmp")]


def reports():
    return sorted(glob.glob(os.path.join(REPORTS, "*")))


def files(tag, n=3, size=300):
    d = os.path.join(WORK, "src-" + tag)
    for i in range(n):
        write(os.path.join(d, "docs", "f%d.txt" % i), ("%s %d " % (tag, i)) * size)
    return d


def new_db(tag, drives=(), n=3):
    src = files(tag, n)
    cat = os.path.join(WORK, tag + ".brodalf")
    expect(0, tag + ": new", "new", cat, src)
    expect(0, tag + ": scan", "scan", cat)
    ds = []
    for name in drives:
        d = os.path.join(WORK, tag + "-" + name)
        os.makedirs(d)
        expect(0, tag + ": drive " + name, "drive", cat, d, name)
        expect(None, tag + ": back up " + name, "backup", cat, name)
        ds.append(d)
    return src, cat, ds


def as_json(what, o):
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s" % (what, o))
        return {}


# ---- U37: a save the disk refuses names the cause, with no error report -----------
if want("U37"):
    _, c37, (d37,) = new_db("u37", drives=("Owl",))
    write(os.path.join(WORK, "src-u37", "docs", "new.txt"), "new " * 500)
    before = reports()
    # The database's disk is full from the moment the file goes to the drive
    # (a copy of the database goes there first).
    full37 = {"LD_PRELOAD": FAIL, "FAIL_WRITE": ".brodalf-wal", "FAIL_WRITE_AFTER": "src-u37/docs/new"}
    o, e = expect(1, "U37: backup, the save refused", "backup", c37, "Owl", "--scan", env=full37,
                  err=["is on is full", "back up again"], no_any="error report")
    if reports() != before:
        bad("U37: an error report was saved for a full disk")
    write(os.path.join(WORK, "src-u37", "docs", "newer.txt"), "newer " * 500)
    full37["FAIL_WRITE_AFTER"] = "src-u37/docs/newer"
    o, e = expect(1, "U37: --json", "backup", c37, "Owl", "--scan", "--json", env=full37)
    j = as_json("U37: --json", o)
    if j.get("error", {}).get("kind") != "refused":
        bad("U37: --json kind is not refused\n%s" % o)
    # The copies the first one left are found there, and nothing is copied again.
    expect(0, "U37: the backup after", "backup", c37, "Owl", "--scan", any_="counts as backed up now")

# ---- U38: a database in a folder that cannot be written --------------------------
if want("U38"):
    _, c38, _ = new_db("u38")
    ro = failing(".brodalf.lock", "EROFS")
    before = reports()
    expect(0, "U38: roots, read-only", "roots", c38, env=ro)
    expect(0, "U38: status, read-only", "status", c38, env=ro)
    expect(1, "U38: star, read-only", "star", c38, os.path.join(WORK, "src-u38"), "docs", env=ro,
           err=["nothing was changed", "read-only"], no_any="error report")
    expect(1, "U38: scan, read-only", "scan", c38, env=ro, err=["nothing was started", "read-only"],
           no_any="error report")
    if reports() != before:
        bad("U38: an error report was saved for a read-only folder")

# ---- U209: one-step changes say nothing is done when the database cannot be written --
if want("U209"):
    src209, c209, _ = new_db("u209", drives=("Lark",))
    full = failing(".brodalf-wal")
    docs = os.path.join(src209, "docs")
    for what, args in (("star", ("star", c209, src209, "docs")),
                       ("skip", ("skip", c209, "--add", "*.tmp")),
                       ("drive-rename", ("drive-rename", c209, "Lark", "Wren")),
                       ("option", ("option", c209, "check_days", "40")),
                       ("add", ("add", c209, os.path.join(WORK, "src-u37")))):
        o, e = expect(1, "U209: " + what, *args, env=full, err="nothing was changed",
                      no_out=["Starred", "Renamed", "Added", "now"], no_any="error report")
        o, e = expect(1, "U209: %s --json" % what, *(args + ("--json",)), env=full)
        if '"output"' in o:
            bad("U209: %s --json has output for a change not made\n%s" % (what, o))
    expect(0, "U209: drive kept its name", "drives", c209, out="Lark")

# ---- U36: a database copy to a drive cut short is named the next time -------------
if want("U36"):
    _, c36, (d36,) = new_db("u36", drives=("Moth",))
    write(os.path.join(WORK, "src-u36", "docs", "new.txt"), "new " * 500)
    killed("U36: killed in the database copy", "*/catalog-r", "backup", c36, "Moth", "--scan")
    expect(None, "U36: status after", "status", c36, any_=["Putting a copy of the database on", "Moth",
                                                            "Back up to it again"])

# ---- U39: a backup cut short before it recorded any copy -----------------------------
if want("U39"):
    _, c39, (d39,) = new_db("u39", drives=("Gnat",))
    write(os.path.join(WORK, "src-u39", "docs", "new.txt"), "new " * 500)
    killed("U39: killed before the first copy is recorded", "*new.txt", "backup", c39, "Gnat", "--scan", when="after")
    # Nothing is recorded, so first the backup, which finds the copies; and then
    # the read back, as the drive can have lost what it was sent last.
    o, e = expect(None, "U39: status after", "status", c39, any_=["finds the copies already there", "after that, read it back with"])

# ---- U155: encrypt-database on, cut off after its save, run again -----------------
if want("U155"):
    _, c155, (d155,) = new_db("u155", drives=("Bee",))
    expect(0, "U155: passphrase", "passphrase", c155, env={"BRODALF_NEW_PASSPHRASE": PASS})
    killed("U155: killed after the save", os.path.basename(c155), "encrypt-database", c155, "on", env=P,
           when="after")
    expect(0, "U155: run again", "encrypt-database", c155, "on", env=P, any_="Earlier copies of the database")

# ---- U160, U62: a drive that refuses writes, kept with the drive -----------------
# The files must be on another disk than the drive for need to count it:
# /dev/shm where it is its own file system.
SHM = None
if (want("U160") or want("U62")) and os.path.isdir("/dev/shm") and os.stat("/dev/shm").st_dev != os.stat(WORK).st_dev:
    import atexit
    import tempfile
    SHM = tempfile.mkdtemp(prefix="brodalf-023d-", dir="/dev/shm")
    atexit.register(shutil.rmtree, SHM, True)
if (want("U160") or want("U62")) and not SHM:
    print("U160, U62: skipped, /dev/shm is not a file system of its own here")
elif want("U160") or want("U62"):
    for i in range(3):
        write(os.path.join(SHM, "docs", "f%d.txt" % i), ("shm %d " % i) * 300)
    c160 = os.path.join(WORK, "u160.brodalf")
    d160 = os.path.join(WORK, "u160-Kite")
    os.makedirs(d160)
    expect(0, "U160: new", "new", c160, SHM)
    expect(0, "U160: scan", "scan", c160)
    expect(0, "U160: drive", "drive", c160, d160, "Kite")
    ro = failing("*/u160-Kite/", "EROFS")
    before = reports()
    expect(2, "U160: backup to a read-only drive", "backup", c160, "Kite", env=ro,
           out=["nothing could be written to the drive: it is read-only", "Make it writable"], no_any="error report")
    o, e = expect(2, "U160: need", "need", c160, out="read-only at its last backup", no_out="room for all of it")
    expect(0, "U160: status", "status", c160, "Kite", out="read-only at its last backup")
    expect(0, "U160: drives", "drives", c160, out="read-only at its last backup")
    o, _ = expect(2, "U160: need --json", "need", c160, "--json")
    # A write that works clears it.
    expect(0, "U160: backup, writable again", "backup", c160, "Kite")
    expect(0, "U160: status after", "status", c160, "Kite", no_out="read-only")
    # U62: the database copy fails for want of room on the drive.
    write(os.path.join(SHM, "docs", "new.txt"), "new " * 300)
    expect(2, "U62: backup, drive full for the database", "backup", c160, "Kite", "--scan",
           env=failing("*/catalog-r", "ENOSPC"), out=["Kite", "it is full", "The database on this PC is fine",
                                                         "free some space on it"], no_any="error report")
    expect(0, "U62: status", "status", c160, "Kite", out=["full at its last backup", "Free some space on it"])
    if reports() != before:
        bad("U160, U62: an error report was saved for a drive's refusal")
    shutil.rmtree(SHM, ignore_errors=True)

# ---- U206: a list of newest copies not written stays said until one is -----------
if want("U206"):
    src206, c206, (d206,) = new_db("u206", drives=("Wasp",))
    write(os.path.join(src206, "docs", "new.txt"), "new " * 300)
    expect(2, "U206: backup, the list refused", "backup", c206, "Wasp", "--scan", env=failing("*newest-copies", "EIO"),
           out="list of where each file's newest copy is")
    expect(0, "U206: status names the list", "status", c206, "Wasp", out="list of where each file's newest copy is")
    expect(0, "U206: drives names the list", "drives", c206, out="list of newest copies misses")
    expect(0, "U206: the next backup", "backup", c206, "Wasp")
    expect(0, "U206: status after", "status", c206, "Wasp", no_out="list of where each file's newest copy is")

# ---- U210: recover where the new database cannot be written -----------------------
if want("U210"):
    src210, c210, (d210,) = new_db("u210", drives=("Ant",))
    write(os.path.join(src210, "docs", "new.txt"), "new " * 300)
    expect(0, "U210: a second backup", "backup", c210, "Ant", "--scan")
    r210 = os.path.join(WORK, "u210-rec.brodalf")
    before = reports()
    expect(1, "U210: recover onto a full disk", "recover", d210, r210, env=failing("*u210-rec.brodalf"),
           err=["u210-rec.brodalf", "the disk is full", "not damaged"],
           no_any=["may all be damaged", "trying an older copy", "error report"])
    if reports() != before:
        bad("U210: an error report was saved for a full disk")
    if os.path.exists(r210):
        bad("U210: something was left at the destination")

# ---- U221: Ctrl+C during recover's scan keeps and names the database --------------
if want("U221"):
    src221, c221, (d221,) = new_db("u221", drives=("Fly",), n=30)
    # Files changed since the backup are read by the recover's scan.
    for i in range(30):
        write(os.path.join(src221, "docs", "f%d.txt" % i), "changed %d " % i * 300)
    r221 = os.path.join(WORK, "u221-rec.brodalf")
    o, e = expect(3, "U221: recover stopped in its scan", "recover", d221, r221,
                  env={"LD_PRELOAD": FAIL, "INT_AT_OPEN": "src-u221/docs/f1.txt"},
                  any_=["recovered the database to " + r221, "brodalf-cli scan"])
    expect(0, "U221: the recovered database opens", "status", r221)
    expect(1, "U221: recover to it again", "recover", d221, r221, err=["already there", "same database ID", "scan"],
           no_err="give a new name")

# ---- U222: a drive test cut short, and a new database cut short ----------------------
if want("U222"):
    src222, c222, (d222,) = new_db("u222", drives=("Lark",))
    small = {"BRODALF_TEST_FREE": "1048576"}
    log222 = os.path.basename(c222) + "-wal"
    killed_at_flush("U222: drive-test write killed", log222, 7, "drive-test", c222, "Lark", "write", "--yes", "--anyway",
                    env=small)
    expect(None, "U222: status names the cut test", "status", c222, any_="cut short")
    expect(None, "U222: drive-test read", "drive-test", c222, "Lark", "read", env=small)
    expect(None, "U222: status after the read", "status", c222, no_any="cut short")
    # Killed with its test data written: read back finds it gone.
    killed_at_flush("U222: drive-test write killed again", log222, 8, "drive-test", c222, "Lark", "write", "--yes",
                    "--anyway", env=small)
    for t in glob.glob(os.path.join(d222, "BRODALF", "*-drive-test")):
        shutil.rmtree(t)
    expect(None, "U222: status names the cut test again", "status", c222, any_="cut short")
    expect(2, "U222: drive-test read, data gone", "drive-test", c222, "Lark", "read", env=small, out="forgotten")
    expect(None, "U222: status after that read", "status", c222, no_any="cut short")
    # new, killed before its folders are in it: an empty database the rerun names.
    n222 = os.path.join(WORK, "u222-new.brodalf")
    killed_at_flush("U222: new killed", os.path.basename(n222) + "-wal", 1, "new", n222, src222)
    if os.path.exists(n222):
        expect(1, "U222: new again", "new", n222, src222, err=["no folder to back up", "brodalf-cli add"],
               no_err="already exists")
    else:
        bad("U222: the killed new left no database (the kill came too early)")

# ---- U70: a file changed while it is copied is said in the summary ---------------
if want("U70"):
    src70, c70, (d70,) = new_db("u70", drives=("Elk",))
    write(os.path.join(src70, "docs", "new.txt"), "new " * 300)
    expect(0, "U70: scan", "scan", c70)
    o, e = expect(2, "U70: backup, the file changed as it is copied", "backup", c70, "Elk",
                  env={"LD_PRELOAD": FAIL, "CHANGE_AT_OPEN": "src-u70/docs/new.txt"},
                  out=["changed while it was copied", "scan again"])
    src70j, c70j, (d70j,) = new_db("u70j", drives=("Yak",))
    write(os.path.join(src70j, "docs", "new.txt"), "new " * 300)
    expect(0, "U70: scan", "scan", c70j)
    o, e = expect(2, "U70: --json", "backup", c70j, "Yak", "--json",
                  env={"LD_PRELOAD": FAIL, "CHANGE_AT_OPEN": "src-u70j/docs/new.txt"})
    if '"files_changed_while_copied":1' not in o.replace(" ", ""):
        bad("U70: --json lacks files_changed_while_copied\n%s" % o)

# ---- U77: a scan stopped says how many files it kept, as the next scan finds -----
if want("U77"):
    src77 = os.path.join(WORK, "src-u77")
    for i in range(60):
        write(os.path.join(src77, "f%02d.txt" % i), "file %d " % i * 40)
    for k in range(4):
        c77 = os.path.join(WORK, "u77-%d.brodalf" % k)
        expect(0, "U77: new", "new", c77, src77)
        o, e = expect(3, "U77: scan stopped", "scan", c77, env={"LD_PRELOAD": FAIL, "INT_AT_OPEN": "src-u77/f01.txt"})
        m = re.search(r"the (\d+) files it read", o + e)
        o2, _ = expect(0, "U77: the next scan", "scan", c77)
        m2 = re.search(r"(\d+) new", o2)
        if not m or not m2:
            bad("U77: counts not found\n%s%s%s" % (o, e, o2))
        elif int(m.group(1)) + int(m2.group(1)) != 60:
            bad("U77: the stopped scan kept %s files, but the next scan found %s new of 60" % (m.group(1), m2.group(1)))

# ---- U79: a drive that fills during a backup is said full once -------------------------
if want("U79"):
    src79, c79, (d79,) = new_db("u79", drives=("Owl",), n=30)
    for i in range(30):
        write(os.path.join(src79, "docs", "f%d.txt" % i), "changed %d " % i * 300)
    expect(0, "U79: scan", "scan", c79)
    o, e = expect(2, "U79: backup, the drive fills", "backup", c79, "Owl", env=failing("*brodalf-tmp", skip=3),
                  any_="did not fit", no_any="error report")
    n = (o + e).count("cannot copy")
    if n > 3:
        bad("U79: %d lines of cannot copy for a full drive\n%s%s" % (n, o, e))

# ---- U121: a backup root's disk gone during a backup is said once ---------------------
if want("U121"):
    src121, c121, (d121,) = new_db("u121", drives=("Elk",), n=25)
    for i in range(25):
        write(os.path.join(src121, "docs", "f%d.txt" % i), "changed %d " % i * 30)
    expect(0, "U121: scan", "scan", c121)
    o, e = expect(2, "U121: backup with the root's folder gone", "backup", c121, "Elk",
                  env={"LD_PRELOAD": FAIL, "GONE_AT_OPEN": os.path.join(src121, "docs", "f"), "GONE_DIR": src121},
                  any_="plug its disk in", no_any="error report")
    if (o + e).count("source file missing") or "cannot read" in o + e or (o + e).count("plug its disk in") != 1:
        bad("U121: want one line naming the root, not one per file\n%s%s" % (o, e))
    os.rename(src121 + "-away", src121)

# ---- U78: a drive that goes away during a job is said gone once ------------------------
def u78(tag, parallel, b_has_files):
    src, c, (da, db_) = new_db(tag, drives=("A", "B"), n=12)
    for i in range(12):
        write(os.path.join(src, "docs", "f%d.txt" % i), "changed %s %d " % (tag, i) * 40)
    expect(0, tag + ": scan", "scan", c)
    if not b_has_files:
        expect(None, tag + ": back up B alone", "backup", c, "B")
    at = (tag + "-B/BRODALF&brodalf-tmp") if b_has_files else (tag + "-B/BRODALF&catalog-r&brodalf-tmp")
    args = ["backup", c, "A", "B"] + (["--parallel"] if parallel else [])
    o, e = expect(2, tag + ": backup, B goes away", *args, env={"LD_PRELOAD": FAIL, "GONE_AT_OPEN": at, "GONE_DIR": db_},
                  no_any="error report")
    out = o + e
    # "went on" is true only of a drive that went in a backup to several at once with files still to copy
    went_on_ok = parallel and b_has_files
    if out.count("went away") != 1 or '"B" went away' not in out or ("went on" in out) != went_on_ok or \
            "could not be copied" in out or "cannot copy" in out:
        bad("%s: want one went-away line naming B, with no went on\n%s" % (tag, out))
    if not os.path.isdir(db_ + "-away"):
        bad("%s: B was not taken away" % tag)
        return c, db_
    os.rename(db_ + "-away", db_)
    o, e = expect(0, tag + ": status of B", "status", c, "B")
    if "went away" not in o:
        bad("%s: status does not say B went away\n%s" % (tag, o))
    return c, db_


if want("U78"):
    u78("u78a", False, True)
    u78("u78b", False, False)
    u78("u78c", True, True)
    c78, d78 = u78("u78d", True, False)
    o, e = expect(4, "U78: verify, the drive goes away", "verify", c78, "B",
                  env={"LD_PRELOAD": FAIL, "GONE_AT_OPEN": "u78d-B/BRODALF&src-u78d", "GONE_DIR": d78})
    if (o + e).count("unplugged") != 1 or "brodalf-cli verify" not in o + e or "run the read-back" in o + e:
        bad("U78: verify cut by an unplug: want one line naming brodalf-cli verify\n%s%s" % (o, e))
    if os.path.isdir(d78 + "-away"):
        os.rename(d78 + "-away", d78)

# ---- U83: a backup stopped with Ctrl+C says how far it got -------------------------------
if want("U83"):
    src83, c83, (d83,) = new_db("u83", drives=("Owl",), n=20)
    for i in range(20):
        write(os.path.join(src83, "docs", "f%d.txt" % i), "changed %d " % i * 30)
    expect(0, "U83: scan", "scan", c83)
    o, e = expect(3, "U83: backup stopped", "backup", c83, "Owl", env={"LD_PRELOAD": FAIL, "INT_AT_OPEN": os.path.join(src83, "docs", "f5.txt")},
                  any_="stopped")
    m = re.search(r"(\d+) of 20 files copied before the stop, (\d+) not copied yet", o + e)
    if not m or int(m.group(1)) + int(m.group(2)) != 20:
        bad("U83: no counts, or counts that do not add up, after the stop\n%s%s" % (o, e))

# ---- U156: a restore cut short leaves no half-written files to be backed up ------------
if want("U156"):
    src156, c156, (d156,) = new_db("u156", drives=("Owl",), n=40)
    dest156 = os.path.join(src156, "restored")
    killed("U156: restore killed part way", "*/restored/", "restore", c156, dest156, skip=5)
    left = temps_in(dest156)
    if not left:
        bad("U156: the kill left no half-written file to look for")
    o, e = expect(0, "U156: scan after it", "scan", c156, any_="half-written")
    if temps_in(dest156):
        bad("U156: half-written files are still there: %s" % temps_in(dest156))
    o, e = run("search", c156, "brodalf-tmp")[1:]
    if "brodalf-tmp" in o:
        bad("U156: the scan took in a half-written file\n%s" % o)
    # Exit 2: the files restored into the root before the kill were scanned in and are not backed up yet.
    expect(None, "U156: the restore again", "restore", c156, dest156 + "-2")
    if temps_in(dest156 + "-2"):
        bad("U156: the second restore left half-written files")

# ---- U08: a half-written copy left by a kill is found, and makes room -----------------
if want("U08"):
    src08, c08, (d08,) = new_db("u08", drives=("Owl",), n=3)
    with open(os.path.join(src08, "docs", "big.bin"), "wb") as f:
        f.write(os.urandom(3 << 20))
    expect(0, "U08: scan", "scan", c08)
    killed("U08: backup killed as big.bin takes its name", "docs/big.bin", "backup", c08, "Owl")
    if not temps_in(d08):
        bad("U08: the kill left no half-written file")
    # Cut short: a whole one is a copy, and gets its name (r7_u2_cut.py).
    for t in temps_in(d08):
        os.truncate(t if os.path.isabs(t) else os.path.join(d08, t), 2 << 20)
    o, e = expect(0, "U08: leftovers finds the young one", "leftovers", c08, "Owl", any_="1 half-written file")
    # As if the half-written file took the room: 1 MB free, and big.bin is 3 MB.
    o, e = expect(0, "U08: back up again", "backup", c08, "Owl", env={"BRODALF_TEST_FREE": str(1 << 20)},
                  any_="half-written", no_any="did not fit")
    if temps_in(d08):
        bad("U08: a half-written file is still on the drive: %s" % temps_in(d08))
    if not any(f.endswith("big.bin") for _, _, fs in os.walk(d08) for f in fs):
        bad("U08: big.bin was not copied\n%s%s" % (o, e))

# ---- end ---------------------------------------------------------------------------
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
