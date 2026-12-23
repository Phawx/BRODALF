#!/usr/bin/env python3
"""Helper l4 of the fixes for the 0.25.0 critique, the engine's side of the
window app's findings: each block names the finding it checks (W12).

Run as  cli_fixes_025l4.py <brodalf-cli> <empty work folder> [W12 ...]
(POSIX only). The program must be named brodalf-cli: BRODALF copies itself
to a drive only from its own name.
"""
import glob
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = sys.argv[3:]
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW", "BRODALF_TEST_SPACE",
          "BRODALF_TEST_FREE"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])


def run(*args):
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=ENV, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, any_=None):
    rc, o, e = run(*args)
    if code is not None and rc not in (code if isinstance(code, tuple) else (code,)):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for w in ([any_] if isinstance(any_, str) else (any_ or [])):
        if w not in o + e:
            bad("%s: %r not in the output\n%s%s" % (what, w, o, e))
    return o + e


def want(name):
    return not ONLY or name in ONLY


def programs_on(drive):
    """BRODALF's own program copies in a drive's BRODALF folder."""
    return [os.path.basename(p) for p in glob.glob(os.path.join(drive, "BRODALF", "brodalf*")) if os.path.isfile(p)]


def db_copies_on(drive):
    return glob.glob(os.path.join(drive, "BRODALF", "*", "catalog-r*.brodalf"))


# W12: a drive where nothing fits (it has less free than the space kept free
# on every drive for the database's copies) gets the database's copy, which
# that space is kept for (answers 41, 99), but not BRODALF's own program:
# that would only take the room kept for the database. Setting the drive up
# and a backup that copies nothing both leave the program out; a drive with
# room still gets it.
if want("W12"):
    src = os.path.join(WORK, "w12src")
    os.makedirs(src)
    for i in range(3):
        with open(os.path.join(src, "f%d.txt" % i), "w") as f:
            f.write("file %d\n" % i)
    db = os.path.join(WORK, "w12.brodalf")
    expect(0, "W12: new", "new", db, src)
    expect(0, "W12: scan", "scan", db)
    roomy = os.path.join(WORK, "w12roomy")
    os.makedirs(roomy)
    expect(0, "W12: set up Roomy", "drive", db, roomy, "Roomy")
    if not programs_on(roomy):
        bad("W12: a drive with room did not get BRODALF's own program at setup (control)")
    # Keep far more free than any disk here has: nothing fits on a new drive.
    expect(0, "W12: keep 1 TB free", "option", db, "reserve_mb", "1048576")
    tiny = os.path.join(WORK, "w12tiny")
    os.makedirs(tiny)
    expect(0, "W12: set up Tiny", "drive", db, tiny, "Tiny", any_="nothing will fit")
    if programs_on(tiny):
        bad("W12: setting up a drive where nothing fits wrote BRODALF's own program there: %s" % programs_on(tiny))
    if not db_copies_on(tiny):
        bad("W12: the drive where nothing fits did not get the database's copy at setup")
    n_db = len(db_copies_on(tiny))
    # A copy is put there when something changed since the last one.
    expect(0, "W12: a change", "option", db, "check_days", "40")
    expect((0, 2), "W12: backup to Tiny copies nothing", "backup", db, "Tiny", any_="nothing fits")
    if programs_on(tiny):
        bad("W12: a backup that copies nothing wrote BRODALF's own program to the drive: %s" % programs_on(tiny))
    if len(db_copies_on(tiny)) <= n_db:
        bad("W12: the backup did not put the newest database copy on the drive where nothing fits (answer 41)")
    for f in glob.glob(os.path.join(tiny, "BRODALF", "*", "*")):
        if os.path.basename(f).startswith("f") and f.endswith(".txt"):
            bad("W12: a file was copied to the drive where nothing fits: %s" % f)
    # Room again: the next backup puts the program there too.
    expect(0, "W12: keep 1 MB free", "option", db, "reserve_mb", "1")
    expect(0, "W12: backup to Tiny with room", "backup", db, "Tiny")
    if not programs_on(tiny):
        bad("W12: once there is room, a backup did not put BRODALF's own program on the drive")

shutil.rmtree(WORK, ignore_errors=True)
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all l4 checks passed")
