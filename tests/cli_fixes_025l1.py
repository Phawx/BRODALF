#!/usr/bin/env python3
"""Helper l1 of the low findings of the 0.25.0 critique: command-line hints,
exit codes and messages. Each block is named by the critique's finding
number it checks (22, 23, 24, 35, 36, 37, 43, 44, 50, 51, 52, 53, 55, 59,
62). Every hint a block reads is run as printed where it is a command.

Run as  cli_fixes_025l1.py <brodalf-cli-hw> <empty work folder>
        [--fail=<fail_io.so>] [--kill=<kill_at_rename.so>] [N ...]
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
FIXTURE = os.path.abspath(OPTS["fixture"]) if "fixture" in OPTS else None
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


# ---- 22: the verify --unread hint names a drive that is plugged in --------------------
if want("22"):
    b, r, db, ds = setup("l22", ("A", "H"))
    expect(0, "22: back up to both", "backup", db, "A", "H", "--scan")
    unplug(ds["A"])
    write(os.path.join(r, "new.txt"), "new")
    o, e = expect(0, "22: back up to H", "backup", db, "H", "--scan")
    words = hint_after(o, "verify ")
    o2, e2 = expect(0, "22: sets", "sets", db)
    if '"H"' not in o2.split("verify ", 1)[-1].split("\n")[0]:
        bad("22: sets' read-back hint does not name the plugged-in H\n" + o2)
    if not words or '"H"' not in o.split("verify ", 1)[1].split("\n")[0]:
        bad("22: the read-back hint after a backup to H does not name H\n" + o)
    else:
        # Run as printed, it reads H back.
        run_hint("22: backup's hint", words)
    # Only an unplugged drive has copies not read back: said so.
    o, e = expect(0, "22: sets, A away", "sets", db, out=['"A"', "once it is plugged in"])
    plug(ds["A"])

# ---- 23: while a mass change is held, pending and at-risk say the backup stops -------
if want("23"):
    b, r, db, ds = setup("l23", ("D1", "D2"), n=60)
    expect(0, "23: back up D1", "backup", db, "D1", "--scan")
    for i in range(20):
        write(os.path.join(r, "f%03d.txt" % i), "LOCKED %d" % i)
    expect(5, "23: the backup stops", "backup", db, "D1", "--scan")
    o, e = expect(None, "23: pending D1", "pending", db, "D1", out=["--accept-changes", "stops"])
    words = hint_after(o, "brodalf-cli changed")
    if words:
        run_hint("23: pending's changed hint", words)
    o, e = expect(None, "23: pending D1 --json", "pending", db, "D1", "--json")
    j = json_of(o)
    if not j or not j.get("mass_change"):
        bad("23: pending --json does not say the backup stops for a mass change\n" + o)
    expect(None, "23: at-risk", "at-risk", db, out="--accept-changes")
    # need says it too (it did already): the three agree.
    expect(None, "23: need", "need", db, out="--accept-changes")

# ---- 24: pending's "preview says why" names the drive -------------------------------
if want("24"):
    b, r, db, ds = setup("l24", ("A",), n=10, size=100000)
    tiny = os.path.join(b, "Tiny")
    os.makedirs(tiny)
    disk(tiny, "l24T")
    SPACE[tiny] = 600000
    expect(0, "24: reserve 1 MB", "option", db, "reserve_mb", "1")
    expect(0, "24: drive Tiny", "drive", db, tiny, "Tiny")
    expect(0, "24: scan", "scan", db)
    o, e = expect(None, "24: pending Tiny", "pending", db, "Tiny", out="copies nothing")
    words = hint_after(o, "brodalf-cli preview")
    if not words or "Tiny" not in words:
        bad("24: pending's hint does not name Tiny after preview\n" + o)
    else:
        run_hint("24: pending's preview hint", words)
    del SPACE[tiny]

# ---- 35: no exit 2 when every file has its copies; --plugged leaves out a full drive --
if want("35"):
    b, r, db, ds = setup("l35", ("A", "B"), n=10, size=100000)
    expect(0, "35: reserve 1 MB", "option", db, "reserve_mb", "1")
    half = os.path.join(b, "Half")
    tiny = os.path.join(b, "Tiny")
    for d, t in ((half, "l35H"), (tiny, "l35T")):
        os.makedirs(d)
        disk(d, t)
    SPACE[half] = 1700000
    SPACE[tiny] = 600000
    expect(0, "35: drive Half", "drive", db, half, "Half")
    expect(0, "35: drive Tiny", "drive", db, tiny, "Tiny")
    expect(0, "35: back up A and B", "backup", db, "A", "B", "--scan")
    expect(0, "35: every file has its copies", "need", db)
    o, e = expect(0, "35: back up Half (some do not fit, nothing waits)", "backup", db, "Half",
                  out="nothing waits for another drive")
    o, e = expect(0, "35: --plugged", "backup", db, "--plugged", no_out=["Tiny: 0 copied", "Half: 0 copied"],
                  any_="Tiny")
    # A file short of its copies that does not fit is still a problem.
    expect(0, "35: goal 3 copies", "target", db, "3")
    write(os.path.join(r, "big.txt"), "x" * 900000)
    expect(2, "35: a file short of copies did not fit", "backup", db, "Half", "--scan")
    expect(0, "35: goal back", "target", db, "2")
    del SPACE[half], SPACE[tiny]

# ---- 36: new on a database that is there says so ------------------------------------
if want("36"):
    b, r, db, ds = setup("l36")
    o, e = expect(1, "36: new again", "new", db, r, err="already there", no_err="cannot create database: \n")
    if e.rstrip().endswith(":"):
        bad("36: the reason is empty\n" + e)
    words = hint_after(e, "brodalf-cli add")
    if not words:
        bad("36: no add hint\n" + e)

# ---- 37: after --wiped, status shows no backup from before the wipe -----------------
if want("37"):
    b, r, db, ds = setup("l37", ("W",))
    expect(0, "37: back up", "backup", db, "W", "--scan")
    unplug(ds["W"])
    shutil.rmtree(ds["W"] + "-away")
    os.makedirs(ds["W"])
    expect(0, "37: --wiped", "drive", db, ds["W"], "--wiped", "W", "--yes")
    o, e = expect(0, "37: status W", "status", db, "W", out="set up again as wiped")
    m = re.search(r"last backup:\s+(.*)", o)
    if not m or "copied" in m.group(1):
        bad("37: status still shows the backup from before the wipe\n" + o)
    o, e = expect(0, "37: status --json", "status", db, "W", "--json")
    j = json_of(o)
    d = j[0] if isinstance(j, list) and j else j
    if not d or d.get("last_backup_ms", 0) and d["last_backup_ms"] < d.get("wiped_ms", 0):
        bad("37: status --json gives a last backup before the wipe\n" + o)
    # A backup after it is shown again.
    expect(0, "37: back up again", "backup", db, "W")
    o, e = expect(0, "37: status after", "status", db, "W")
    if not re.search(r"last backup:\s+\d.*copied", o):
        bad("37: a backup after the wipe is not shown\n" + o)

# ---- 43: a restore that brings back nothing says why --------------------------------
if want("43"):
    b, r, db, ds = setup("l43", ("A",))
    expect(0, "43: back up", "backup", db, "A", "--scan")
    out = os.path.join(b, "out")
    o, e = expect(2, "43: --before a day before any file", "restore", db, out, "--before", "2020-01-01",
                  out=["0 restored", "nothing to restore", "2020-01-01"])
    o, e = expect(0, "43: --deleted with none deleted", "restore", db, out, "--deleted",
                  out=["0 restored", "nothing to restore", "deleted"])

# ---- 44: --changed and --before in the main help; place-limit's --id is a place ------
if want("44"):
    rc, o, e = run("help")
    lines = [l for l in (o + e).splitlines() if l.startswith("  restore ") or l.startswith("  restore-plan ")]
    for l in lines:
        if "--changed" not in l or "--before" not in l:
            bad("44: the help's line lacks --changed or --before: %r" % l)
    if len(lines) != 2:
        bad("44: the help's restore lines are not found\n" + o + e)
    rc, o, e = run("place-limit", "--help")
    if "which drive" in o + e or "which place" not in o + e:
        bad("44: place-limit --help calls a place a drive\n" + o + e)

# ---- 50: after a kill mid-backup, the hint promises only what the next backup does ----
if want("50") and KILL:
    b, r, db, ds = setup("l50", ("K",), n=8)
    expect(0, "50: scan", "scan", db)
    rc, o, e = run("backup", db, "K", env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*f003.txt"})
    if rc != -9 and rc != 137:
        bad("50: the backup was not killed (exit %d)\n%s%s" % (rc, o, e))
    o, e = expect(None, "50: the next command", "status", db, "K",
                  no_any="and records them without copying them again:")
    if "brodalf-tmp" not in o + e or "again" not in o + e:
        bad("50: the cut backup's hint does not say half-written copies are copied again\n" + o + e)
    words = hint_after(o + e, "brodalf-cli backup")
    if words:
        run_hint("50: the hint", words)

# ---- 51: a check cut by an unplug names the command to run again ---------------------
if want("51") and FAIL:
    b, r, db, ds = setup("l51", ("G",))
    expect(0, "51: back up", "backup", db, "G", "--scan")
    for cmd in ("check", "verify"):
        more = ["--days", "0"] if cmd == "verify" else []
        o, e = expect(4, "51: %s, the drive goes away" % cmd, cmd, db, "G", *more,
                      env={"LD_PRELOAD": FAIL, "GONE_AT_OPEN": "l51/G/BRODALF&f00", "GONE_DIR": ds["G"]})
        if os.path.isdir(ds["G"] + "-away"):
            plug(ds["G"])
        words = hint_after(o + e, "brodalf-cli %s" % cmd)
        if not words or words[-1] in ("again",) or "G" not in words:
            bad("51: %s's drive-gone line does not name the command with the drive\n%s%s" % (cmd, o, e))
        else:
            run_hint("51: %s's hint" % cmd, words)

# ---- 52: passphrase and recovery-key --drive with the drive away: exit 4 ------------
if want("52"):
    b, r, db, ds = setup("l52", ("P",))
    expect(0, "52: back up", "backup", db, "P", "--scan")
    unplug(ds["P"])
    expect(4, "52: passphrase --drive away", "passphrase", db, "--drive", "P",
           env={"BRODALF_NEW_PASSPHRASE": "correct horse 52"}, err="not plugged in")
    expect(0, "52: set the passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": "correct horse 52"})
    expect(4, "52: recovery-key --drive away", "recovery-key", db, "--drive", "P",
           env={"BRODALF_PASSPHRASE": "correct horse 52"}, err="not plugged in")
    expect(4, "52: tree --drive away", "tree", db, "--drive", "P")
    plug(ds["P"])

# ---- 53: other jobs cut short with it are each named, with their step --------------
if want("53") and KILL and FIXTURE:
    b, r, db, ds = setup("l53", ("J",))
    expect(0, "53: scan", "scan", db)
    # Killed as the copy of the database takes its name on the drive, the one
    # from the end (one goes there before the first file too): the backup and
    # the copy of the database are both cut.
    rc, o, e = run("backup", db, "J", env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*/catalog-r", "KILL_AT_RENAME_SKIP": "1"})
    if rc != -9 and rc != 137:
        bad("53: the backup was not killed at the database's save (exit %d)\n%s%s" % (rc, o, e))
    # (A backup and a copy of the database run one after the other here, side
    # by side in the window: the backup's own mark is put back.)
    subprocess.run([FIXTURE, "sql", db, "INSERT INTO jobs_open(job_id, kind, media_id, detail, started_ms, cut) "
                    "SELECT id, 'backup', media_id, 'copy', started_ms, 0 FROM jobs WHERE kind='backup' ORDER BY id DESC LIMIT 1"], check=True)
    o, e = expect(None, "53: the next command", "status", db, "J")
    t = o + e
    if "other job" not in t:
        bad("53: want two jobs cut short\n" + t)
    if "Putting a copy of the database" not in t:
        bad("53: the other job cut short is not named\n" + t)
    if "brodalf-cli backup" not in t or "--unread" not in t:
        bad("53: the steps of both jobs are not printed\n" + t)
    for start in ("brodalf-cli verify", "brodalf-cli backup"):
        words = hint_after(t, start)
        if words:
            run_hint("53: the hint %s" % start, words)

# ---- 55: with only BRODALF_RECOVERY_KEY set, the passphrase message names --recovery-key
if want("55"):
    b, r, db, ds = setup("l55", ("E",))
    expect(0, "55: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": "correct horse 55"})
    o, e = expect(None, "55: recovery key", "recovery-key", db, env={"BRODALF_PASSPHRASE": "correct horse 55"})
    m = re.search(r"\b([A-Z0-9]{4,}(?:-[A-Z0-9]{4,}){3,})\b", o + e)
    key = m.group(1) if m else "WRONG-KEY0-0000-0000"
    o, e = expect(1, "55: change it with only the recovery key set", "passphrase", db,
                  env={"BRODALF_RECOVERY_KEY": key, "BRODALF_NEW_PASSPHRASE": "new 55"}, err="--recovery-key")

# ---- 59: accepting a deletes-only mass change prints the way back --------------------
if want("59"):
    b, r, db, ds = setup("l59", ("D",), n=60)
    expect(0, "59: back up", "backup", db, "D", "--scan")
    time.sleep(1.2)  # --before is to the second: the files were there a second before
    for i in range(30):
        os.remove(os.path.join(r, "f%03d.txt" % i))
    expect(5, "59: the backup stops", "backup", db, "D", "--scan")
    o, e = expect(0, "59: --accept-changes", "backup", db, "D", "--accept-changes", any_="--before")
    words = hint_after(o + e, "brodalf-cli restore")
    if words:
        # "<folder to restore to>" is three words: put a folder in their place.
        line = (o + e)[(o + e).find("brodalf-cli restore"):].split("\n")[0]
        line = line.replace("<folder to restore to>", shlex.quote(os.path.join(b, "back")))
        o2, e2 = run_hint("59: the --before hint", shlex.split(line))
        got = sorted(os.listdir(os.path.join(b, "back"))) if os.path.isdir(os.path.join(b, "back")) else []
        if len(got) != 60:
            bad("59: the printed restore --before brought back %d files, not 60\n%s%s" % (len(got), o2, e2))

# ---- 62: a backup with a root left out does not say it holds every file -------------
if want("62"):
    b, r, db, ds = setup("l62", ("D",))
    r2 = os.path.join(b, "R2")
    fill(r2, 3, prefix="g")
    expect(0, "62: add R2", "add", db, r2)
    expect(0, "62: back up", "backup", db, "D", "--scan")
    os.rename(r2, r2 + "-moved")
    o, e = expect(2, "62: back up with R2 gone", "backup", db, "D", "--scan",
                  no_any="a copy of every file is on record there")
    if "nothing new" not in o or "left out" not in o.split("nothing new", 1)[1].split("\n")[0]:
        bad("62: the nothing-new line does not say roots were left out\n" + o + e)
    os.rename(r2 + "-moved", r2)


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
